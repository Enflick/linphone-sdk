/*
 * Copyright (c) 2010-2026 Belledonne Communications SARL.
 *
 * This file is part of mediastreamer2
 * (see https://gitlab.linphone.org/BC/public/mediastreamer2).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * iOS only: races between the MSAURead/MSAUWrite teardown (core thread) and -[AudioUnitHolder onAudioRouteChange:]
 * (main queue). The tester thread plays the core thread, the route change is posted on the main queue like the
 * system does. The pause points are the holder's interacted_with_bluetooth_since_last_devices_reload getter (called
 * by the handler before it notifies) and a synchronous notify callback on the read filter.
 * Each case is meant to run in its own process: before the fix, cases A and B crash.
 */

#include "TargetConditionals.h"
#if TARGET_OS_IPHONE

#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>

#include <atomic>

#include <bctoolbox/defs.h>

#include "mediastreamer2/mseventqueue.h"
#include "mediastreamer2/msfilter.h"
#include "mediastreamer2/msinterfaces.h"
#include "mediastreamer2/mssndcard.h"
#include "mediastreamer2/msticker.h"
#include "mediastreamer2_tester.h"
#include "mediastreamer2_tester_private.h"

#define RC_LOG "[IOUnit route change test] "

static const int64_t hook_teardown_wait_ms = 3000;
static const int64_t callback_teardown_wait_ms = 1500;
static const int64_t teardown_request_wait_ms = 5000;
static const int64_t main_done_wait_ms = 10000;
static const int MSAudioUnitStartedState = 3; /* MSAudioUnitStarted in msiounit.mm */

static MSFactory *_factory = NULL;
static MSEventQueue *_evq = NULL;

typedef struct _RouteChangeTestCtx {
	MSSndCard *card;
	MSFilter *read;
	MSFilter *write;
	MSTicker *ticker;
	bool_t audio_unit_started;
	dispatch_semaphore_t teardown_request;
	dispatch_semaphore_t teardown_done;
	dispatch_semaphore_t main_done;
	std::atomic<bool> teardown_finished;
	std::atomic<bool> read_destroyed;
	std::atomic<bool> pause_armed;
	std::atomic<bool> pause_fired;
	std::atomic<bool> teardown_finished_during_pause;
	std::atomic<int> sync_notifications;
	std::atomic<int> sync_notifications_after_destroy;
	std::atomic<int> async_notifications;
	std::atomic<int> foreign_route_changes;
	bool_t async_need_update_device_list;
} RouteChangeTestCtx;

static RouteChangeTestCtx *_ctx = NULL;

static bool wait_ms(dispatch_semaphore_t sem, int64_t ms) {
	return dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, ms * (int64_t)NSEC_PER_MSEC)) == 0;
}

static int route_change_before_all(void) {
	_factory = ms_tester_factory_new();
	/* Like liblinphone (linphone_core_init), so ms_filter_notify() only runs synchronous callbacks inline. */
	_evq = ms_factory_create_event_queue(_factory);
	return 0;
}

static int route_change_after_all(void) {
	ms_factory_destroy(_factory);
	_factory = NULL;
	_evq = NULL;
	return 0;
}

static id audio_unit_holder(void) {
	Class cls = NSClassFromString(@"AudioUnitHolder");
	if (!cls) return nil;
	return ((id(*)(id, SEL))objc_msgSend)(cls, sel_registerName("sharedInstance"));
}

static int audio_unit_state(void) {
	id holder = audio_unit_holder();
	if (!holder) return -1;
	return (int)((int (*)(id, SEL))objc_msgSend)(holder, sel_registerName("audio_unit_state"));
}

static MSSndCard *find_default_au_card(void) {
	MSSndCardManager *manager = ms_factory_get_snd_card_manager(_factory);
	for (const bctbx_list_t *it = ms_snd_card_manager_get_list(manager); it != NULL; it = it->next) {
		MSSndCard *card = (MSSndCard *)it->data;
		if (strcmp(ms_snd_card_get_driver_type(card), "AU") == 0 &&
		    (ms_snd_card_get_capabilities(card) & MS_SND_CARD_CAP_FOLLOWS_SYSTEM_POLICY)) {
			return card;
		}
	}
	return NULL;
}

/* The tester thread plays the core thread. */
static bool_t setup_graph(RouteChangeTestCtx *ctx) {
	ctx->teardown_request = dispatch_semaphore_create(0);
	ctx->teardown_done = dispatch_semaphore_create(0);
	ctx->main_done = dispatch_semaphore_create(0);

	ctx->card = find_default_au_card();
	BC_ASSERT_PTR_NOT_NULL(ctx->card);
	if (!ctx->card) return FALSE;
	ms_message(RC_LOG "using card [%s]", ms_snd_card_get_string_id(ctx->card));
	/* Not in CallKit mode: the application owns the audio session, so the audio unit can start. */
	ms_snd_card_app_notifies_activation(ctx->card, FALSE);

	ctx->read = ms_snd_card_create_reader(ctx->card);
	ctx->write = ms_snd_card_create_writer(ctx->card);
	BC_ASSERT_PTR_NOT_NULL(ctx->read);
	BC_ASSERT_PTR_NOT_NULL(ctx->write);
	if (!ctx->read || !ctx->write) return FALSE;

	int rate = 0;
	int nchannels = 1;
	ms_filter_call_method(ctx->read, MS_FILTER_GET_SAMPLE_RATE, &rate);
	ms_filter_call_method(ctx->read, MS_FILTER_SET_SAMPLE_RATE, &rate);
	ms_filter_call_method(ctx->write, MS_FILTER_SET_SAMPLE_RATE, &rate);
	ms_filter_call_method(ctx->read, MS_FILTER_SET_NCHANNELS, &nchannels);
	ms_filter_call_method(ctx->write, MS_FILTER_SET_NCHANNELS, &nchannels);
	ms_message(RC_LOG "MSAURead/MSAUWrite at %i Hz, %i channel(s)", rate, nchannels);
	/* Same rate and channel count on both sides (the audio unit is shared), so no resampler is needed. */
	ms_filter_link(ctx->read, 0, ctx->write, 0);

	MSTickerParams params;
	params.name = "IOUnit route change MSTicker";
	params.prio = MS_TICKER_PRIO_NORMAL;
	ctx->ticker = ms_ticker_new_with_params(&params);
	ms_ticker_attach(ctx->ticker, ctx->read);

	/* preprocess runs check_audio_unit_is_up() on the ticker thread. */
	for (int i = 0; i < 60 && audio_unit_state() != MSAudioUnitStartedState; i++) {
		ms_usleep(50000);
	}
	ctx->audio_unit_started = audio_unit_state() == MSAudioUnitStartedState;
	ms_message(RC_LOG "audio unit state after setup: %i (%s)", audio_unit_state(),
	           ctx->audio_unit_started ? "started" : "NOT started");
	return TRUE;
}

/* What audio_stream_free() does to the sound filters, on the tester ("core") thread. */
static void teardown_graph(RouteChangeTestCtx *ctx) {
	if (ctx->ticker) {
		ms_ticker_detach(ctx->ticker, ctx->read);
		ms_filter_unlink(ctx->read, 0, ctx->write, 0);
	}
	ms_message(RC_LOG "teardown: destroying MSAURead %p", ctx->read);
	ms_filter_destroy(ctx->read);
	ctx->read_destroyed = true;
	ms_message(RC_LOG "teardown: destroying MSAUWrite %p", ctx->write);
	ms_filter_destroy(ctx->write);
	if (ctx->ticker) ms_ticker_destroy(ctx->ticker);
	ctx->ticker = NULL;
	ctx->teardown_finished = true;
	ms_message(RC_LOG "teardown: done");
}

static void release_ctx(RouteChangeTestCtx *ctx) {
	if (ctx->teardown_request) dispatch_release(ctx->teardown_request);
	if (ctx->teardown_done) dispatch_release(ctx->teardown_done);
	if (ctx->main_done) dispatch_release(ctx->main_done);
}

/* Posts the notification on the main queue, the way AVAudioSession delivers it. */
static void post_route_change_on_main(RouteChangeTestCtx *ctx, bool arm_pause) {
	dispatch_async(dispatch_get_main_queue(), ^{
	  @autoreleasepool {
		  NSDictionary *userInfo = @{
			  AVAudioSessionRouteChangeReasonKey : @(AVAudioSessionRouteChangeReasonCategoryChange),
			  @"CALL738Synthetic" : @YES
		  };
		  /* Armed on the main queue right before posting, so no other route change can consume it. */
		  if (arm_pause) ctx->pause_armed = true;
		  ms_message(RC_LOG "main: posting AVAudioSessionRouteChangeNotification (CategoryChange)");
		  [NSNotificationCenter.defaultCenter postNotificationName:AVAudioSessionRouteChangeNotification
		                                                    object:nil
		                                                  userInfo:userInfo];
		  ctx->pause_armed = false;
		  ms_message(RC_LOG "main: route change handler returned");
	  }
	  dispatch_semaphore_signal(ctx->main_done);
	});
}

static id observe_foreign_route_changes(RouteChangeTestCtx *ctx) {
	return [NSNotificationCenter.defaultCenter addObserverForName:AVAudioSessionRouteChangeNotification
	                                                       object:nil
	                                                        queue:nil
	                                                   usingBlock:^(NSNotification *note) {
		                                                     if (![note.userInfo objectForKey:@"CALL738Synthetic"]) {
			                                                     ctx->foreign_route_changes++;
			                                                     ms_message(RC_LOG "system route change seen");
		                                                     }
	                                                   }];
}

/* Pause point A: the handler calls this getter after its "is the audio unit initialized" check and before it
 * notifies the read filter. */
static Method _pause_method = NULL;
static IMP _pause_original_imp = NULL;
static IMP _pause_block_imp = NULL;

static void install_pause_hook(RouteChangeTestCtx *ctx) {
	Class cls = NSClassFromString(@"AudioUnitHolder");
	BC_ASSERT_PTR_NOT_NULL(cls);
	if (!cls) return;
	SEL sel = sel_registerName("interacted_with_bluetooth_since_last_devices_reload");
	_pause_method = class_getInstanceMethod(cls, sel);
	BC_ASSERT_PTR_NOT_NULL(_pause_method);
	if (!_pause_method) return;
	_pause_original_imp = method_getImplementation(_pause_method);
	IMP original = _pause_original_imp;
	_pause_block_imp = imp_implementationWithBlock(^bool_t(id self_) {
	  bool expected = true;
	  if ([NSThread isMainThread] && ctx->pause_armed.compare_exchange_strong(expected, false)) {
		  ctx->pause_fired = true;
		  ms_message(RC_LOG "main: paused inside the route change handler, asking the core thread to tear down");
		  dispatch_semaphore_signal(ctx->teardown_request);
		  bool finished = wait_ms(ctx->teardown_done, hook_teardown_wait_ms);
		  ctx->teardown_finished_during_pause = finished;
		  ms_message(RC_LOG "main: resuming the handler, teardown %s during the pause",
		             finished ? "finished" : "did NOT finish");
	  }
	  return ((bool_t(*)(id, SEL))original)(self_, sel);
	});
	method_setImplementation(_pause_method, _pause_block_imp);
}

static void remove_pause_hook(void) {
	if (_pause_method && _pause_original_imp) method_setImplementation(_pause_method, _pause_original_imp);
	if (_pause_block_imp) imp_removeBlock(_pause_block_imp);
	_pause_method = NULL;
	_pause_original_imp = NULL;
	_pause_block_imp = NULL;
}

static void on_async_notify(void *ud, BCTBX_UNUSED(MSFilter *f), unsigned int id, void *arg) {
	RouteChangeTestCtx *ctx = (RouteChangeTestCtx *)ud;
	if (id != MS_AUDIO_ROUTE_CHANGED) return;
	MSAudioRouteChangedEvent *ev = (MSAudioRouteChangedEvent *)arg;
	ctx->async_notifications++;
	ctx->async_need_update_device_list = ev->need_update_device_list;
	ms_message(RC_LOG "async MS_AUDIO_ROUTE_CHANGED: need_update_device_list=%i new_input=[%s] new_output=[%s]",
	           (int)ev->need_update_device_list, ev->has_new_input ? ev->new_input : "",
	           ev->has_new_output ? ev->new_output : "");
}

static void on_sync_notify_count(void *ud, BCTBX_UNUSED(MSFilter *f), unsigned int id, BCTBX_UNUSED(void *arg)) {
	RouteChangeTestCtx *ctx = (RouteChangeTestCtx *)ud;
	if (id != MS_AUDIO_ROUTE_CHANGED) return;
	ctx->sync_notifications++;
	if (ctx->read_destroyed) ctx->sync_notifications_after_destroy++;
}

/* Pause point B: runs on the main queue inside ms_filter_notify(). */
static void on_sync_notify_teardown(void *ud, MSFilter *f, unsigned int id, void *arg) {
	RouteChangeTestCtx *ctx = (RouteChangeTestCtx *)ud;
	on_sync_notify_count(ud, f, id, arg);
	if (id != MS_AUDIO_ROUTE_CHANGED) return;
	bool expected = true;
	if (!ctx->pause_armed.compare_exchange_strong(expected, false)) return;
	ctx->pause_fired = true;
	ms_message(RC_LOG "main: inside ms_filter_notify(%p), asking the core thread to tear down", f);
	dispatch_semaphore_signal(ctx->teardown_request);
	bool finished = wait_ms(ctx->teardown_done, callback_teardown_wait_ms);
	ctx->teardown_finished_during_pause = finished;
	ms_message(RC_LOG "main: leaving the notify callback, teardown %s while it ran",
	           finished ? "finished" : "did NOT finish");
}

/* Serves the teardown request from the main queue, then waits for the handler to return. */
static void serve_teardown_request(RouteChangeTestCtx *ctx) {
	bool requested = wait_ms(ctx->teardown_request, teardown_request_wait_ms);
	BC_ASSERT_TRUE(requested);
	if (!requested) ms_error(RC_LOG "the pause point was never reached, tearing down anyway");
	teardown_graph(ctx);
	dispatch_semaphore_signal(ctx->teardown_done);
	BC_ASSERT_TRUE(wait_ms(ctx->main_done, main_done_wait_ms));
}

static void route_change_during_teardown_null_filter(void) {
	RouteChangeTestCtx *ctx = new RouteChangeTestCtx();
	_ctx = ctx;
	if (!setup_graph(ctx)) goto end;
	ms_filter_add_notify_callback(ctx->read, on_sync_notify_count, ctx, TRUE);
	ms_filter_add_notify_callback(ctx->read, on_async_notify, ctx, FALSE);
	ms_event_queue_pump(_evq);
	ctx->async_notifications = 0;

	install_pause_hook(ctx);
	post_route_change_on_main(ctx, true);
	serve_teardown_request(ctx);
	remove_pause_hook();

	ms_event_queue_pump(_evq); /* a stale event for the destroyed filter would be a use-after-free here */
	BC_ASSERT_TRUE(ctx->pause_fired);
	BC_ASSERT_TRUE(ctx->teardown_finished);
	BC_ASSERT_EQUAL(ctx->sync_notifications_after_destroy.load(), 0, int, "%d");
	BC_ASSERT_EQUAL(ctx->async_notifications.load(), 0, int, "%d");
	ms_message(RC_LOG "case A result: audio unit %s, pause fired=%i, interleaving: %s, notifications to the live "
	                  "filter=%i, after destroy=%i",
	           ctx->audio_unit_started ? "started" : "NOT started", (int)ctx->pause_fired.load(),
	           ctx->teardown_finished_during_pause ? "teardown completed during the pause, handler then saw NULL"
	                                               : "teardown held by the holder mutex until the handler was done",
	           ctx->sync_notifications.load(), ctx->sync_notifications_after_destroy.load());
	if (ctx->teardown_finished_during_pause) {
		BC_ASSERT_EQUAL(ctx->sync_notifications.load(), 0, int, "%d");
	}

	/* On a device, AURemoteIO::Stop posts a route change of its own, delivered after the teardown: the handler must
	 * then find no filter. The simulator does not post one, so post it. */
	post_route_change_on_main(ctx, false);
	BC_ASSERT_TRUE(wait_ms(ctx->main_done, main_done_wait_ms));
	ms_event_queue_pump(_evq);
	BC_ASSERT_EQUAL(ctx->sync_notifications_after_destroy.load(), 0, int, "%d");
	BC_ASSERT_EQUAL(ctx->async_notifications.load(), 0, int, "%d");
	ms_message(RC_LOG "case A: route change posted after the teardown was handled");
end:
	remove_pause_hook();
	release_ctx(ctx);
	_ctx = NULL;
	delete ctx;
}

static void teardown_while_notification_delivered(void) {
	RouteChangeTestCtx *ctx = new RouteChangeTestCtx();
	_ctx = ctx;
	if (!setup_graph(ctx)) goto end;
	/* Synchronous first: on the base code, the callback list is freed under the running ms_filter_notify(). */
	ms_filter_add_notify_callback(ctx->read, on_sync_notify_teardown, ctx, TRUE);
	ms_filter_add_notify_callback(ctx->read, on_async_notify, ctx, FALSE);
	ms_event_queue_pump(_evq);
	ctx->async_notifications = 0;

	post_route_change_on_main(ctx, true);
	serve_teardown_request(ctx);

	ms_event_queue_pump(_evq); /* nothing may be delivered for the destroyed filter */
	BC_ASSERT_TRUE(ctx->pause_fired);
	BC_ASSERT_TRUE(ctx->teardown_finished);
	BC_ASSERT_FALSE(ctx->teardown_finished_during_pause);
	BC_ASSERT_EQUAL(ctx->sync_notifications_after_destroy.load(), 0, int, "%d");
	BC_ASSERT_EQUAL(ctx->async_notifications.load(), 0, int, "%d");
	ms_message(RC_LOG "case B result: audio unit %s, callback fired=%i, teardown %s while the callback ran, async "
	                  "deliveries after teardown=%i",
	           ctx->audio_unit_started ? "started" : "NOT started", (int)ctx->pause_fired.load(),
	           ctx->teardown_finished_during_pause ? "FINISHED" : "could not finish", ctx->async_notifications.load());
end:
	release_ctx(ctx);
	_ctx = NULL;
	delete ctx;
}

static void route_change_on_live_call_delivered(void) {
	RouteChangeTestCtx *ctx = new RouteChangeTestCtx();
	id observer = nil;
	_ctx = ctx;
	if (!setup_graph(ctx)) goto end;
	ms_filter_add_notify_callback(ctx->read, on_sync_notify_count, ctx, TRUE);
	ms_filter_add_notify_callback(ctx->read, on_async_notify, ctx, FALSE);
	/* Let route changes caused by the audio session setup go through, then start counting. */
	ms_usleep(1000000);
	ms_event_queue_pump(_evq);
	ctx->async_notifications = 0;
	ctx->sync_notifications = 0;
	observer = observe_foreign_route_changes(ctx);

	post_route_change_on_main(ctx, false);
	BC_ASSERT_TRUE(wait_ms(ctx->main_done, main_done_wait_ms));
	ms_event_queue_pump(_evq);

	[NSNotificationCenter.defaultCenter removeObserver:observer];
	ms_message(RC_LOG "case C result: audio unit %s, sync=%i async=%i need_update_device_list=%i, system route "
	                  "changes during the window=%i",
	           ctx->audio_unit_started ? "started" : "NOT started", ctx->sync_notifications.load(),
	           ctx->async_notifications.load(), (int)ctx->async_need_update_device_list,
	           ctx->foreign_route_changes.load());
	if (ctx->foreign_route_changes == 0) {
		BC_ASSERT_EQUAL(ctx->async_notifications.load(), 1, int, "%d");
	} else {
		BC_ASSERT_GREATER(ctx->async_notifications.load(), 1, int, "%d");
	}
	BC_ASSERT_TRUE(ctx->async_need_update_device_list);

	teardown_graph(ctx);
	ms_event_queue_pump(_evq);
end:
	release_ctx(ctx);
	_ctx = NULL;
	delete ctx;
}

static test_t iounit_route_change_tests[] = {
    TEST_NO_TAG("Route change during teardown (null filter)", route_change_during_teardown_null_filter),
    TEST_NO_TAG("Teardown while the notification is being delivered", teardown_while_notification_delivered),
    TEST_NO_TAG("Route change on a live call is delivered", route_change_on_live_call_delivered)};

test_suite_t iounit_route_change_test_suite = {"IOUnit route change",
                                               route_change_before_all,
                                               route_change_after_all,
                                               NULL,
                                               NULL,
                                               sizeof(iounit_route_change_tests) /
                                                   sizeof(iounit_route_change_tests[0]),
                                               iounit_route_change_tests,
                                               0};

#endif /* TARGET_OS_IPHONE */
