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
 * The "App owns route" / "Default" cases (CALL-2102) and the rate cases (CALL-2136) are described further down.
 */

#include "TargetConditionals.h"
#if TARGET_OS_IPHONE

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>

#include <pthread.h>
#include <stdlib.h>

#include <atomic>
#include <mutex>
#include <string>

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

/*
 * CALL-2102: ms_snd_card_set_app_owns_audio_route(). The simulator does not change routes, so these cases observe the
 * AVAudioSession writes themselves: -setPreferredInput:error: and -overrideOutputAudioPort:error: are swizzled to count
 * the calls (the originals are not called), and -availableInputs / -currentRoute return fakes, so that the code paths
 * are deterministic. Every swizzle is restored at the end of the case.
 */
static NSString *const kFakeBtInputName = @"Test BT headset";
static NSString *const kFakeMicInputName = @"iPhone Microphone";

@interface CALL2102FakePort : AVAudioSessionPortDescription {
	NSString *_fakeName;
	NSString *_fakeType;
}
- (instancetype)initWithFakeName:(NSString *)name type:(NSString *)type;
@end

@implementation CALL2102FakePort
- (instancetype)initWithFakeName:(NSString *)name type:(NSString *)type {
	if ((self = [super init])) {
		_fakeName = [name copy];
		_fakeType = [type copy];
	}
	return self;
}
- (void)dealloc {
	[_fakeName release];
	[_fakeType release];
	[super dealloc];
}
- (NSString *)portName {
	return _fakeName;
}
- (AVAudioSessionPort)portType {
	return _fakeType;
}
- (NSString *)UID {
	return _fakeName;
}
- (BOOL)hasHardwareVoiceCallProcessing {
	return NO;
}
- (BOOL)isSpatialAudioEnabled {
	return NO;
}
- (NSArray *)channels {
	return nil;
}
- (NSArray *)dataSources {
	return nil;
}
- (AVAudioSessionDataSourceDescription *)selectedDataSource {
	return nil;
}
- (AVAudioSessionDataSourceDescription *)preferredDataSource {
	return nil;
}
- (NSString *)description {
	return [NSString stringWithFormat:@"<CALL2102FakePort %@ (%@)>", _fakeName, _fakeType];
}
@end

@interface CALL2102FakeRoute : AVAudioSessionRouteDescription {
	NSArray *_fakeInputs;
	NSArray *_fakeOutputs;
}
- (instancetype)initWithFakeInputs:(NSArray *)inputs outputs:(NSArray *)outputs;
@end

@implementation CALL2102FakeRoute
- (instancetype)initWithFakeInputs:(NSArray *)inputs outputs:(NSArray *)outputs {
	if ((self = [super init])) {
		_fakeInputs = [inputs retain];
		_fakeOutputs = [outputs retain];
	}
	return self;
}
- (void)dealloc {
	[_fakeInputs release];
	[_fakeOutputs release];
	[super dealloc];
}
- (NSArray *)inputs {
	return _fakeInputs;
}
- (NSArray *)outputs {
	return _fakeOutputs;
}
- (NSString *)description {
	return [NSString stringWithFormat:@"<CALL2102FakeRoute inputs=%@ outputs=%@>", _fakeInputs, _fakeOutputs];
}
@end

/* The fakes live for the whole process: a route change delivered on main may still hold one after the restore. */
static NSArray *_fake_inputs_bt_mic = nil;
static NSArray *_fake_inputs_mic = nil;
static CALL2102FakeRoute *_fake_route = nil;
static std::atomic<NSArray *> _fake_inputs{nil};

static std::atomic<int> _preferred_input_calls{0};
static std::atomic<int> _override_calls{0};
static std::mutex _seam_mutex;
static std::string _last_preferred_input;
static long _last_override = -1;

enum { SeamPreferredInput, SeamOverride, SeamAvailableInputs, SeamCurrentRoute, SeamCount };
static Method _seam_methods[SeamCount];
static IMP _seam_original_imps[SeamCount];
static IMP _seam_block_imps[SeamCount];

static void create_fakes(void) {
	if (_fake_route) return;
	CALL2102FakePort *bt = [[CALL2102FakePort alloc] initWithFakeName:kFakeBtInputName type:AVAudioSessionPortBluetoothHFP];
	CALL2102FakePort *mic = [[CALL2102FakePort alloc] initWithFakeName:kFakeMicInputName type:AVAudioSessionPortBuiltInMic];
	CALL2102FakePort *receiver = [[CALL2102FakePort alloc] initWithFakeName:@"Receiver" type:AVAudioSessionPortBuiltInReceiver];
	_fake_inputs_bt_mic = [[NSArray alloc] initWithObjects:bt, mic, nil];
	_fake_inputs_mic = [[NSArray alloc] initWithObjects:mic, nil];
	_fake_route = [[CALL2102FakeRoute alloc] initWithFakeInputs:@[ mic ] outputs:@[ receiver ]];
	[bt release];
	[mic release];
	[receiver release];
}

static void seam_reset_counts(void) {
	std::lock_guard<std::mutex> lock(_seam_mutex);
	_preferred_input_calls = 0;
	_override_calls = 0;
	_last_preferred_input.clear();
	_last_override = -1;
}

static std::string seam_last_preferred_input(void) {
	std::lock_guard<std::mutex> lock(_seam_mutex);
	return _last_preferred_input;
}

static long seam_last_override(void) {
	std::lock_guard<std::mutex> lock(_seam_mutex);
	return _last_override;
}

static void seam_swizzle(int index, const char *selName, id block) {
	Class cls = object_getClass([AVAudioSession sharedInstance]);
	Method method = class_getInstanceMethod(cls, sel_registerName(selName));
	BC_ASSERT_PTR_NOT_NULL(method);
	if (!method) return;
	_seam_methods[index] = method;
	_seam_block_imps[index] = imp_implementationWithBlock(block);
	_seam_original_imps[index] = method_setImplementation(method, _seam_block_imps[index]);
}

static void install_route_seam(void) {
	create_fakes();
	_fake_inputs = _fake_inputs_bt_mic;
	seam_reset_counts();
	seam_swizzle(SeamPreferredInput, "setPreferredInput:error:",
	             ^BOOL(BCTBX_UNUSED(id self_), AVAudioSessionPortDescription *port, NSError **outError) {
		           {
			           std::lock_guard<std::mutex> lock(_seam_mutex);
			           _last_preferred_input = port.portName ? std::string(port.portName.UTF8String) : std::string();
			           _preferred_input_calls++;
		           }
		           ms_message(RC_LOG "seam: setPreferredInput:%s", port.portName.UTF8String);
		           if (outError) *outError = nil;
		           return YES;
	             });
	seam_swizzle(SeamOverride, "overrideOutputAudioPort:error:",
	             ^BOOL(BCTBX_UNUSED(id self_), AVAudioSessionPortOverride portOverride, NSError **outError) {
		           {
			           std::lock_guard<std::mutex> lock(_seam_mutex);
			           _last_override = (long)portOverride;
			           _override_calls++;
		           }
		           ms_message(RC_LOG "seam: overrideOutputAudioPort:%ld", (long)portOverride);
		           if (outError) *outError = nil;
		           return YES;
	             });
	seam_swizzle(SeamAvailableInputs, "availableInputs", ^NSArray *(BCTBX_UNUSED(id self_)) {
	  return _fake_inputs.load();
	});
	seam_swizzle(SeamCurrentRoute, "currentRoute", ^AVAudioSessionRouteDescription *(BCTBX_UNUSED(id self_)) {
	  return _fake_route;
	});
}

static void remove_route_seam(void) {
	for (int i = 0; i < SeamCount; i++) {
		if (_seam_methods[i] && _seam_original_imps[i]) method_setImplementation(_seam_methods[i], _seam_original_imps[i]);
		if (_seam_block_imps[i]) imp_removeBlock(_seam_block_imps[i]);
		_seam_methods[i] = NULL;
		_seam_original_imps[i] = NULL;
		_seam_block_imps[i] = NULL;
	}
}

/* -1 if the holder has no such property (msiounit.mm without the switch). */
static int holder_app_owns_audio_route(void) {
	id holder = audio_unit_holder();
	SEL sel = sel_registerName("app_owns_audio_route");
	if (!holder || ![holder respondsToSelector:sel]) return -1;
	return (int)((bool_t(*)(id, SEL))objc_msgSend)(holder, sel);
}

static MSSndCard *holder_card(void) {
	id holder = audio_unit_holder();
	if (!holder) return NULL;
	return ((MSSndCard * (*)(id, SEL)) objc_msgSend)(holder, sel_registerName("ms_snd_card"));
}

static void holder_call(const char *selName) {
	id holder = audio_unit_holder();
	if (holder) ((void (*)(id, SEL))objc_msgSend)(holder, sel_registerName(selName));
}

static void holder_set_audio_session_configured(bool_t configured) {
	id holder = audio_unit_holder();
	if (holder) ((void (*)(id, SEL, bool_t))objc_msgSend)(holder, sel_registerName("setAudio_session_configured:"), configured);
}

static MSSndCard *find_au_card_by_port(NSString *portName) {
	std::string name = std::string("[") + portName.UTF8String + "]";
	MSSndCardManager *manager = ms_factory_get_snd_card_manager(_factory);
	for (const bctbx_list_t *it = ms_snd_card_manager_get_list(manager); it != NULL; it = it->next) {
		MSSndCard *card = (MSSndCard *)it->data;
		if (strcmp(ms_snd_card_get_driver_type(card), "AU") == 0 && strcmp(ms_snd_card_get_name(card), name.c_str()) == 0) {
			return card;
		}
	}
	return NULL;
}

/* Fake inputs [BT, mic], reload, take the BT card (non-CallKit) and set the switch on it. */
static MSSndCard *reload_and_take_bt_card(bool_t app_owns_route) {
	_fake_inputs = _fake_inputs_bt_mic;
	ms_snd_card_manager_reload(ms_factory_get_snd_card_manager(_factory));
	MSSndCard *bt = find_au_card_by_port(kFakeBtInputName);
	BC_ASSERT_PTR_NOT_NULL(bt);
	if (!bt) return NULL;
	ms_snd_card_app_notifies_activation(bt, FALSE);
	ms_snd_card_set_app_owns_audio_route(bt, app_owns_route);
	int flag = holder_app_owns_audio_route();
	ms_message(RC_LOG "switch set to %i on [%s], holder flag=%i", (int)app_owns_route, ms_snd_card_get_string_id(bt), flag);
	if (app_owns_route) {
		BC_ASSERT_EQUAL(flag, 1, int, "%d");
	} else {
		BC_ASSERT_NOT_EQUAL(flag, 1, int, "%d");
	}
	return bt;
}

/* Turns the switch off again, restores AVAudioSession and reloads the real cards. */
static void app_route_case_cleanup(void) {
	MSSndCard *card = find_default_au_card();
	if (card) ms_snd_card_set_app_owns_audio_route(card, FALSE);
	BC_ASSERT_NOT_EQUAL(holder_app_owns_audio_route(), 1, int, "%d");
	remove_route_seam();
	ms_snd_card_manager_reload(ms_factory_get_snd_card_manager(_factory));
}

/* (a) What liblinphone does after linphone_core_reload_sound_devices() when the input in use is gone: it falls back
 * to the built-in microphone (MS_AUDIO_CAPTURE_SET_INTERNAL_ID), then e.g. selects the speaker. */
static void card_change_after_reload(bool_t app_owns_route) {
	MSFilter *read = NULL;
	MSFilter *write = NULL;
	MSSndCard *bt, *mic, *speaker;
	int mic_preferred, mic_override, speaker_preferred, speaker_override;
	std::string mic_port;
	long speaker_value;

	install_route_seam();
	bt = reload_and_take_bt_card(app_owns_route);
	if (!bt) goto end;
	read = ms_snd_card_create_reader(bt);
	write = ms_snd_card_create_writer(bt);
	BC_ASSERT_PTR_NOT_NULL(read);
	BC_ASSERT_PTR_NOT_NULL(write);
	if (!read || !write) goto end;
	BC_ASSERT_PTR_EQUAL(holder_card(), bt);

	/* The BT input is gone: reload, as liblinphone does on a route change that needs a device list update. */
	_fake_inputs = _fake_inputs_mic;
	ms_snd_card_manager_reload(ms_factory_get_snd_card_manager(_factory));
	BC_ASSERT_PTR_NULL(find_au_card_by_port(kFakeBtInputName));
	mic = find_au_card_by_port(kFakeMicInputName);
	speaker = find_au_card_by_port(@"Speaker");
	BC_ASSERT_PTR_NOT_NULL(mic);
	BC_ASSERT_PTR_NOT_NULL(speaker);
	if (!mic || !speaker) goto end;

	seam_reset_counts();
	BC_ASSERT_EQUAL(ms_filter_call_method(read, MS_AUDIO_CAPTURE_SET_INTERNAL_ID, mic), 0, int, "%d");
	mic_preferred = _preferred_input_calls.load();
	mic_override = _override_calls.load();
	mic_port = seam_last_preferred_input();
	BC_ASSERT_PTR_EQUAL(holder_card(), mic);

	seam_reset_counts();
	BC_ASSERT_EQUAL(ms_filter_call_method(write, MS_AUDIO_PLAYBACK_SET_INTERNAL_ID, speaker), 0, int, "%d");
	speaker_preferred = _preferred_input_calls.load();
	speaker_override = _override_calls.load();
	speaker_value = seam_last_override();
	BC_ASSERT_PTR_EQUAL(holder_card(), speaker);

	ms_message(RC_LOG "reload card change result (app owns route=%i): mic card: setPreferredInput=%i [%s] "
	                  "overrideOutputAudioPort=%i; speaker card: setPreferredInput=%i overrideOutputAudioPort=%i (%ld)",
	           (int)app_owns_route, mic_preferred, mic_port.c_str(), mic_override, speaker_preferred, speaker_override,
	           speaker_value);
	if (app_owns_route) {
		BC_ASSERT_EQUAL(mic_preferred, 0, int, "%d");
		BC_ASSERT_EQUAL(mic_override, 0, int, "%d");
		BC_ASSERT_EQUAL(speaker_preferred, 0, int, "%d");
		BC_ASSERT_EQUAL(speaker_override, 0, int, "%d");
	} else {
		BC_ASSERT_EQUAL(mic_preferred, 1, int, "%d");
		BC_ASSERT_STRING_EQUAL(mic_port.c_str(), kFakeMicInputName.UTF8String);
		BC_ASSERT_EQUAL(mic_override, 0, int, "%d");
		BC_ASSERT_EQUAL(speaker_preferred, 0, int, "%d");
		BC_ASSERT_EQUAL(speaker_override, 1, int, "%d");
		BC_ASSERT_EQUAL(speaker_value, (long)AVAudioSessionPortOverrideSpeaker, long, "%ld");
	}
end:
	if (read) ms_filter_destroy(read);
	if (write) ms_filter_destroy(write);
	app_route_case_cleanup();
}

/* (b) configure_audio_session() (setActive:TRUE then the re-apply of a non-microphone card) and
 * configure_audio_unit(), called directly on the holder, as check_audio_unit_is_up() does. */
static void configure_and_activate(bool_t app_owns_route) {
	MSFilter *read = NULL;
	MSFilter *write = NULL;
	MSSndCard *bt;
	int activate_preferred, activate_override, unit_preferred, unit_override, state_after_configure;
	std::string activate_port, unit_port;

	install_route_seam();
	bt = reload_and_take_bt_card(app_owns_route);
	if (!bt) goto end;
	read = ms_snd_card_create_reader(bt);
	write = ms_snd_card_create_writer(bt);
	BC_ASSERT_PTR_NOT_NULL(read);
	BC_ASSERT_PTR_NOT_NULL(write);
	if (!read || !write) goto end;
	BC_ASSERT_PTR_EQUAL(holder_card(), bt);
	BC_ASSERT_EQUAL(audio_unit_state(), 0, int, "%d"); /* MSAudioUnitNotCreated */

	holder_set_audio_session_configured(FALSE);
	seam_reset_counts();
	holder_call("configure_audio_session");
	activate_preferred = _preferred_input_calls.load();
	activate_override = _override_calls.load();
	activate_port = seam_last_preferred_input();

	seam_reset_counts();
	holder_call("create_audio_unit");
	BC_ASSERT_EQUAL(audio_unit_state(), 1, int, "%d"); /* MSAudioUnitCreated */
	holder_call("configure_audio_unit");
	state_after_configure = audio_unit_state();
	BC_ASSERT_EQUAL(state_after_configure, 2, int, "%d"); /* MSAudioUnitConfigured */
	unit_preferred = _preferred_input_calls.load();
	unit_override = _override_calls.load();
	unit_port = seam_last_preferred_input();
	BC_ASSERT_PTR_EQUAL(holder_card(), bt);

	ms_message(RC_LOG "configure/activate result (app owns route=%i): configure_audio_session: setPreferredInput=%i "
	                  "[%s] overrideOutputAudioPort=%i; create+configure_audio_unit: setPreferredInput=%i [%s] "
	                  "overrideOutputAudioPort=%i, audio unit state %i",
	           (int)app_owns_route, activate_preferred, activate_port.c_str(), activate_override, unit_preferred,
	           unit_port.c_str(), unit_override, state_after_configure);
	if (app_owns_route) {
		BC_ASSERT_EQUAL(activate_preferred, 0, int, "%d");
		BC_ASSERT_EQUAL(activate_override, 0, int, "%d");
		BC_ASSERT_EQUAL(unit_preferred, 0, int, "%d");
		BC_ASSERT_EQUAL(unit_override, 0, int, "%d");
	} else {
		BC_ASSERT_GREATER(activate_preferred, 1, int, "%d");
		BC_ASSERT_STRING_EQUAL(activate_port.c_str(), kFakeBtInputName.UTF8String);
		BC_ASSERT_GREATER(unit_preferred, 1, int, "%d");
		BC_ASSERT_STRING_EQUAL(unit_port.c_str(), kFakeBtInputName.UTF8String);
	}
end:
	/* Like the stream teardown: the last filter's uninit destroys the audio unit (will_be_used is FALSE). */
	if (read) ms_filter_destroy(read);
	if (write) ms_filter_destroy(write);
	BC_ASSERT_EQUAL(audio_unit_state(), 0, int, "%d");
	app_route_case_cleanup();
}

static void app_owns_route_no_write_after_reload_card_change(void) {
	@autoreleasepool {
		card_change_after_reload(TRUE);
	}
}

static void default_route_written_after_reload_card_change(void) {
	@autoreleasepool {
		card_change_after_reload(FALSE);
	}
}

static void app_owns_route_no_write_on_configure_activate(void) {
	@autoreleasepool {
		configure_and_activate(TRUE);
	}
}

static void default_route_written_on_configure_activate(void) {
	@autoreleasepool {
		configure_and_activate(FALSE);
	}
}

/*
 * CALL-2136: each time the audio unit starts, the filters must end at its rate. -[AVAudioSession sampleRate] is swizzled
 * to return _fake_rate (the real one is not called). The test mimics audiostream.c: a real MSResample per direction
 * (read: MSAURead rate -> 16000, write: 16000 -> MSAUWrite rate) set up from MS_FILTER_GET_SAMPLE_RATE on the AU filters,
 * then SYNCHRONOUS notify callbacks on the AU filters that, on MS_FILTER_OUTPUT_FMT_CHANGED, call
 * MS_FILTER_GET_SAMPLE_RATE on the AU filter (the re-entry audiostream.c does) and set the resampler's rates.
 * The checks are on what the filters do: the AU filters' rate, the holder's rate and the audio unit's stream format, a
 * block pushed through each real resampler (its output length shows the conversion it does), and the write filter's
 * bufferizer rate. Each scenario runs with the CALL-2102 switch off, then on. Every swizzle is restored at the end of
 * the case, and the switch is reset to FALSE.
 */
static const int kCodecRate = 16000;
static const int64_t stall_restart_wait_ms = 10000;
static const int64_t stall_warmup_ms = 3500;

static std::atomic<double> _fake_rate{16000.0};
static std::atomic<int> _units_created{0};
static std::atomic<int> _check_up_done{0};
static std::atomic<int> _stalls_detected{0};
static std::atomic<int> _stalls_detected_off_tester_thread{0};
static std::atomic<int> _rf_preferred_input_calls{0};
static std::atomic<int> _rf_override_calls{0};
static pthread_t _tester_thread;

/* Mirror of struct au_filter_write_data in msiounit.mm (private there): it must track that struct. */
typedef struct {
	int muted; /* au_filter_base_t */
	AudioTimeStamp writeTimeStamp;
	ms_mutex_t mutex;
	MSFlowControlledBufferizer *bufferizer;
	unsigned int n_lost_frame;
} MirrorAuFilterWriteData;

typedef struct _RateFollowCtx {
	MSSndCard *card;
	MSFilter *read;
	MSFilter *write;
	MSFilter *read_rs;
	MSFilter *write_rs;
	MSTicker *ticker;
	std::atomic<int> read_notifications;
	std::atomic<int> write_notifications;
	std::atomic<int> read_rate_seen;
	std::atomic<int> write_rate_seen;
	std::atomic<int> notifications_off_tester_thread;
} RateFollowCtx;

enum { RfSampleRate, RfPreferredInput, RfOverride, RfCreateUnit, RfCheckUp, RfSetStalled, RfStartUnit, RfCount };
static Method _rf_methods[RfCount];
static IMP _rf_original_imps[RfCount];
static IMP _rf_block_imps[RfCount];

static void rf_swizzle(int index, Class cls, const char *selName, id block) {
	BC_ASSERT_PTR_NOT_NULL(cls);
	if (!cls) return;
	Method method = class_getInstanceMethod(cls, sel_registerName(selName));
	BC_ASSERT_PTR_NOT_NULL(method);
	if (!method) return;
	_rf_methods[index] = method;
	_rf_original_imps[index] = method_getImplementation(method);
	_rf_block_imps[index] = imp_implementationWithBlock(block);
	method_setImplementation(method, _rf_block_imps[index]);
}

static AudioUnit holder_audio_unit(void) {
	id holder = audio_unit_holder();
	if (!holder) return NULL;
	return ((AudioUnit(*)(id, SEL))objc_msgSend)(holder, sel_registerName("audio_unit"));
}

static int holder_rate(void) {
	id holder = audio_unit_holder();
	if (!holder) return -1;
	return (int)((unsigned int (*)(id, SEL))objc_msgSend)(holder, sel_registerName("rate"));
}

/* -1 if the holder has no configured_rate (msiounit.mm before review round 1 of CALL-2136). */
static int holder_configured_rate(void) {
	id holder = audio_unit_holder();
	SEL sel = sel_registerName("configured_rate");
	if (!holder || ![holder respondsToSelector:sel]) return -1;
	return (int)((unsigned int (*)(id, SEL))objc_msgSend)(holder, sel);
}

static int holder_flag(const char *selName) {
	id holder = audio_unit_holder();
	if (!holder) return -1;
	return (int)((bool_t(*)(id, SEL))objc_msgSend)(holder, sel_registerName(selName));
}

/*
 * Case (f): when armed, the next start_audio_unit: (the unit is Configured) first moves the session rate to
 * _mid_start_rate and, on another thread (joined before the start goes on), calls MS_FILTER_GET_SAMPLE_RATE on
 * MSAURead: configure_audio_session() then stores the new session rate in _rate, as get_rate(), the set-rate methods or
 * au_configure() (linphone_core_configure_audio_session()) can do from another thread.
 */
static std::atomic<bool> _mid_start_armed{false};
static std::atomic<double> _mid_start_rate{0.0};
static std::atomic<int> _mid_start_fired{0};
static std::atomic<int> _mid_start_state_seen{-1};
static std::atomic<int> _mid_start_get_rate{0};
static std::atomic<int> _mid_start_holder_rate{0};
static MSFilter *_mid_start_read = NULL;

static void *get_rate_on_another_thread(void *ud) {
	MSFilter *read = (MSFilter *)ud;
	int rate = 0;
	_mid_start_state_seen = audio_unit_state();
	ms_filter_call_method(read, MS_FILTER_GET_SAMPLE_RATE, &rate);
	_mid_start_get_rate = rate;
	return NULL;
}

static void install_rate_seam(void) {
	Class session = object_getClass([AVAudioSession sharedInstance]);
	Class holder = NSClassFromString(@"AudioUnitHolder");
	_units_created = 0;
	_check_up_done = 0;
	_stalls_detected = 0;
	_stalls_detected_off_tester_thread = 0;
	_tester_thread = pthread_self();
	rf_swizzle(RfSampleRate, session, "sampleRate", ^double(BCTBX_UNUSED(id self_)) {
	  return _fake_rate.load();
	});
	/* Route writes are counted and passed on to the real methods. */
	rf_swizzle(RfPreferredInput, session, "setPreferredInput:error:",
	           ^BOOL(id self_, AVAudioSessionPortDescription *port, NSError **outError) {
		         _rf_preferred_input_calls++;
		         return ((BOOL(*)(id, SEL, AVAudioSessionPortDescription *, NSError **))_rf_original_imps[RfPreferredInput])(
		             self_, sel_registerName("setPreferredInput:error:"), port, outError);
	           });
	rf_swizzle(RfOverride, session, "overrideOutputAudioPort:error:",
	           ^BOOL(id self_, AVAudioSessionPortOverride portOverride, NSError **outError) {
		         _rf_override_calls++;
		         return ((BOOL(*)(id, SEL, AVAudioSessionPortOverride, NSError **))_rf_original_imps[RfOverride])(
		             self_, sel_registerName("overrideOutputAudioPort:error:"), portOverride, outError);
	           });
	rf_swizzle(RfCreateUnit, holder, "create_audio_unit", ^(id self_) {
	  bool had_unit = holder_audio_unit() != NULL;
	  ((void (*)(id, SEL))_rf_original_imps[RfCreateUnit])(self_, sel_registerName("create_audio_unit"));
	  if (!had_unit && holder_audio_unit() != NULL) _units_created++;
	});
	rf_swizzle(RfCheckUp, holder, "check_audio_unit_is_up", ^(id self_) {
	  ((void (*)(id, SEL))_rf_original_imps[RfCheckUp])(self_, sel_registerName("check_audio_unit_is_up"));
	  _check_up_done++;
	});
	/* au_read_process's stall detector sets the flag to TRUE (create_audio_unit clears the ivar directly). */
	rf_swizzle(RfSetStalled, holder, "setStalled:", ^(id self_, bool_t stalled) {
	  if (stalled) {
		  _stalls_detected++;
		  if (!pthread_equal(pthread_self(), _tester_thread)) _stalls_detected_off_tester_thread++;
	  }
	  ((void (*)(id, SEL, bool_t))_rf_original_imps[RfSetStalled])(self_, sel_registerName("setStalled:"), stalled);
	});
	_mid_start_armed = false;
	_mid_start_fired = 0;
	rf_swizzle(RfStartUnit, holder, "start_audio_unit:", ^bool_t(id self_, uint64_t time) {
	  bool armed = true;
	  if (_mid_start_armed.compare_exchange_strong(armed, false)) {
		  _fake_rate = _mid_start_rate.load();
		  pthread_t thread;
		  if (pthread_create(&thread, NULL, get_rate_on_another_thread, _mid_start_read) == 0) {
			  pthread_join(thread, NULL);
			  _mid_start_fired++;
		  }
		  _mid_start_holder_rate = holder_rate();
	  }
	  return ((bool_t(*)(id, SEL, uint64_t))_rf_original_imps[RfStartUnit])(self_, sel_registerName("start_audio_unit:"),
	                                                                        time);
	});
}

static void remove_rate_seam(void) {
	_mid_start_armed = false;
	_mid_start_read = NULL;
	for (int i = 0; i < RfCount; i++) {
		if (_rf_methods[i] && _rf_original_imps[i]) method_setImplementation(_rf_methods[i], _rf_original_imps[i]);
		if (_rf_block_imps[i]) imp_removeBlock(_rf_block_imps[i]);
		_rf_methods[i] = NULL;
		_rf_original_imps[i] = NULL;
		_rf_block_imps[i] = NULL;
	}
}

/* Like audio_stream_configure_resampler(): read side from the MSAURead rate to the codec rate, write side from the
 * codec rate to the MSAUWrite rate. Returns the AU filter's rate. */
static int configure_resampler_from(RateFollowCtx *ctx, MSFilter *f) {
	int rate = 0;
	int codec = kCodecRate;
	int nchannels = 1;
	ms_filter_call_method(f, MS_FILTER_GET_SAMPLE_RATE, &rate);
	MSFilter *rs = (f == ctx->read) ? ctx->read_rs : ctx->write_rs;
	ms_filter_call_method(rs, MS_FILTER_SET_SAMPLE_RATE, f == ctx->read ? &rate : &codec);
	ms_filter_call_method(rs, MS_FILTER_SET_OUTPUT_SAMPLE_RATE, f == ctx->read ? &codec : &rate);
	ms_filter_call_method(rs, MS_FILTER_SET_NCHANNELS, &nchannels);
	ms_filter_call_method(rs, MS_FILTER_SET_OUTPUT_NCHANNELS, &nchannels);
	return rate;
}

/* What audiostream.c's read_callback/write_callback do; registered SYNCHRONOUS, like there. */
static void on_rate_follow_notify(void *ud, MSFilter *f, unsigned int id, BCTBX_UNUSED(void *arg)) {
	RateFollowCtx *ctx = (RateFollowCtx *)ud;
	if (id != MS_FILTER_OUTPUT_FMT_CHANGED) return;
	int rate = configure_resampler_from(ctx, f);
	if (f == ctx->read) {
		ctx->read_rate_seen = rate;
		ctx->read_notifications++;
	} else {
		ctx->write_rate_seen = rate;
		ctx->write_notifications++;
	}
	bool off_tester = !pthread_equal(pthread_self(), _tester_thread);
	if (off_tester) ctx->notifications_off_tester_thread++;
	ms_message(RC_LOG "MS_FILTER_OUTPUT_FMT_CHANGED on %s (%s thread): resampler set from the AU filter rate %i",
	           f == ctx->read ? "MSAURead" : "MSAUWrite", off_tester ? "another" : "the tester", rate);
}

/* Pushes in_samples (mono, 16 bits) through the resampler and returns the number of samples out. */
static int resample_block(MSFilter *rs, int in_samples) {
	MSQueue in, out;
	ms_queue_init(&in);
	ms_queue_init(&out);
	rs->inputs[0] = &in;
	rs->outputs[0] = &out;
	mblk_t *m = allocb(in_samples * 2, 0);
	memset(m->b_wptr, 0, in_samples * 2);
	m->b_wptr += in_samples * 2;
	ms_queue_put(&in, m);
	ms_filter_process(rs);
	int out_samples = 0;
	mblk_t *o;
	while ((o = ms_queue_get(&out)) != NULL) {
		out_samples += (int)(msgdsize(o) / 2);
		freemsg(o);
	}
	ms_queue_flush(&in);
	rs->inputs[0] = NULL;
	rs->outputs[0] = NULL;
	return out_samples;
}

static double unit_stream_rate(AudioUnit unit, AudioUnitScope scope, AudioUnitElement element) {
	AudioStreamBasicDescription format;
	UInt32 size = sizeof(format);
	memset(&format, 0, sizeof(format));
	if (!unit || AudioUnitGetProperty(unit, kAudioUnitProperty_StreamFormat, scope, element, &format, &size) != 0) {
		return -1;
	}
	return format.mSampleRate;
}

static int bufferizer_rate(MSFilter *write) {
	MirrorAuFilterWriteData *d = (MirrorAuFilterWriteData *)write->data;
	ms_mutex_lock(&d->mutex);
	int rate = d->bufferizer->samplerate;
	ms_mutex_unlock(&d->mutex);
	return rate;
}

/* The audio unit is started, and the filters are at its rate (expected). expected_holder_rate is the holder's _rate,
 * the last session rate stored; it differs from expected only in case (f). */
static void check_filters_follow_unit_at(RateFollowCtx *ctx, int expected, int expected_holder_rate, const char *when) {
	int read_rate = 0, write_rate = 0;
	BC_ASSERT_EQUAL(audio_unit_state(), MSAudioUnitStartedState, int, "%d");
	/* configure_audio_session() returns at once on a started unit, so these do not store _rate again. */
	ms_filter_call_method(ctx->read, MS_FILTER_GET_SAMPLE_RATE, &read_rate);
	ms_filter_call_method(ctx->write, MS_FILTER_GET_SAMPLE_RATE, &write_rate);
	AudioUnit unit = holder_audio_unit();
	/* The stream format configure_audio_unit() set: output scope of the input bus, input scope of the output bus. */
	double unit_in_rate = unit_stream_rate(unit, kAudioUnitScope_Output, 1);
	double unit_out_rate = unit_stream_rate(unit, kAudioUnitScope_Input, 0);
	int buf_rate = bufferizer_rate(ctx->write);
	int read_out = resample_block(ctx->read_rs, expected / 100);  /* 10 ms at the unit rate */
	int write_out = resample_block(ctx->write_rs, kCodecRate / 100); /* 10 ms at the codec rate */
	int configured_rate = holder_configured_rate();
	ms_message(RC_LOG "%s: expected %i; MSAURead %i, MSAUWrite %i, holder %i, configured %i, unit stream format %.0f/%.0f, "
	                  "bufferizer %i; read resampler %i -> %i samples (expected %i), write resampler %i -> %i samples "
	                  "(expected %i); notifications read=%i write=%i, rate seen read=%i write=%i",
	           when, expected, read_rate, write_rate, holder_rate(), configured_rate, unit_in_rate, unit_out_rate, buf_rate,
	           expected / 100, read_out, kCodecRate / 100, kCodecRate / 100, write_out, expected / 100,
	           ctx->read_notifications.load(), ctx->write_notifications.load(), ctx->read_rate_seen.load(),
	           ctx->write_rate_seen.load());
	/* (1) the AU filters, the holder and the audio unit agree with the session rate */
	BC_ASSERT_EQUAL(read_rate, expected, int, "%d");
	BC_ASSERT_EQUAL(write_rate, expected, int, "%d");
	BC_ASSERT_EQUAL(holder_rate(), expected_holder_rate, int, "%d");
	/* the rate configure_audio_unit() set, when this msiounit.mm records it */
	if (configured_rate >= 0) BC_ASSERT_EQUAL(configured_rate, expected, int, "%d");
	BC_ASSERT_EQUAL((int)unit_in_rate, expected, int, "%d");
	BC_ASSERT_EQUAL((int)unit_out_rate, expected, int, "%d");
	/* (2) the real resamplers convert between the unit rate and the codec rate (a passthrough gives the input length) */
	BC_ASSERT_TRUE(abs(read_out - kCodecRate / 100) <= 2);
	BC_ASSERT_TRUE(abs(write_out - expected / 100) <= 2);
	/* (3) the write filter's bufferizer is at the unit rate */
	BC_ASSERT_EQUAL(buf_rate, expected, int, "%d");
}

static void check_filters_follow_unit(RateFollowCtx *ctx, int expected, const char *when) {
	check_filters_follow_unit_at(ctx, expected, expected, when);
}

/* Default AU card (CallKit mode or not), the switch, both AU filters, and the "resampler setup" at initial_rate, then
 * the callbacks, in audiostream.c's order. In CallKit mode the session is notified as activated first (on the simulator,
 * au_callkit_enabled() already marks it activated). */
static bool_t rate_follow_setup(RateFollowCtx *ctx, bool_t app_owns_route, int initial_rate, bool_t callkit) {
	_fake_rate = (double)initial_rate;
	_rf_preferred_input_calls = 0;
	_rf_override_calls = 0;
	ctx->card = find_default_au_card();
	BC_ASSERT_PTR_NOT_NULL(ctx->card);
	if (!ctx->card) return FALSE;
	ms_snd_card_app_notifies_activation(ctx->card, callkit);
	BC_ASSERT_EQUAL(holder_flag("callkit_enabled"), callkit ? 1 : 0, int, "%d");
	ms_snd_card_set_app_owns_audio_route(ctx->card, app_owns_route);
	if (app_owns_route) {
		BC_ASSERT_EQUAL(holder_app_owns_audio_route(), 1, int, "%d");
	} else {
		BC_ASSERT_NOT_EQUAL(holder_app_owns_audio_route(), 1, int, "%d");
	}
	BC_ASSERT_EQUAL(audio_unit_state(), 0, int, "%d"); /* MSAudioUnitNotCreated */
	if (callkit) {
		/* No unit yet: au_audio_session_activated() only records it. */
		ms_snd_card_notify_audio_session_activated(ctx->card, TRUE);
		BC_ASSERT_EQUAL(holder_flag("audio_session_activated"), 1, int, "%d");
		BC_ASSERT_EQUAL(audio_unit_state(), 0, int, "%d");
	}
	ctx->read = ms_snd_card_create_reader(ctx->card);
	ctx->write = ms_snd_card_create_writer(ctx->card);
	ctx->read_rs = ms_factory_create_filter(_factory, MS_RESAMPLE_ID);
	ctx->write_rs = ms_factory_create_filter(_factory, MS_RESAMPLE_ID);
	BC_ASSERT_PTR_NOT_NULL(ctx->read);
	BC_ASSERT_PTR_NOT_NULL(ctx->write);
	BC_ASSERT_PTR_NOT_NULL(ctx->read_rs);
	BC_ASSERT_PTR_NOT_NULL(ctx->write_rs);
	if (!ctx->read || !ctx->write || !ctx->read_rs || !ctx->write_rs) return FALSE;
	/* MS_FILTER_GET_SAMPLE_RATE runs configure_audio_session(), which stores the session rate in _rate. */
	BC_ASSERT_EQUAL(configure_resampler_from(ctx, ctx->read), initial_rate, int, "%d");
	BC_ASSERT_EQUAL(configure_resampler_from(ctx, ctx->write), initial_rate, int, "%d");
	ms_filter_add_notify_callback(ctx->read, on_rate_follow_notify, ctx, TRUE);
	ms_filter_add_notify_callback(ctx->write, on_rate_follow_notify, ctx, TRUE);
	ms_message(RC_LOG "rate follow setup (app owns route=%i, CallKit=%i): resamplers set up at %i", (int)app_owns_route,
	           (int)callkit, initial_rate);
	return TRUE;
}

/* preprocess runs check_audio_unit_is_up() on this thread, inside ms_ticker_attach(). */
static void rate_follow_attach(RateFollowCtx *ctx, bool_t wait_started) {
	ms_filter_link(ctx->read, 0, ctx->write, 0);
	MSTickerParams params;
	params.name = "IOUnit rate follow MSTicker";
	params.prio = MS_TICKER_PRIO_NORMAL;
	ctx->ticker = ms_ticker_new_with_params(&params);
	ms_ticker_attach(ctx->ticker, ctx->read);
	for (int i = 0; wait_started && i < 60 && audio_unit_state() != MSAudioUnitStartedState; i++) {
		ms_usleep(50000);
	}
	ms_message(RC_LOG "audio unit state after attach: %i", audio_unit_state());
}

/* Like the stream teardown: the last AU filter's uninit destroys the audio unit (will_be_used is FALSE). */
static void rate_follow_teardown(RateFollowCtx *ctx, bool_t app_owns_route) {
	if (ctx->ticker) {
		ms_ticker_detach(ctx->ticker, ctx->read);
		ms_filter_unlink(ctx->read, 0, ctx->write, 0);
	}
	if (ctx->read) ms_filter_destroy(ctx->read);
	if (ctx->write) ms_filter_destroy(ctx->write);
	if (ctx->read_rs) ms_filter_destroy(ctx->read_rs);
	if (ctx->write_rs) ms_filter_destroy(ctx->write_rs);
	if (ctx->ticker) ms_ticker_destroy(ctx->ticker);
	ms_event_queue_pump(_evq);
	BC_ASSERT_EQUAL(audio_unit_state(), 0, int, "%d");
	ms_message(RC_LOG "rate follow teardown (app owns route=%i): setPreferredInput=%i overrideOutputAudioPort=%i",
	           (int)app_owns_route, _rf_preferred_input_calls.load(), _rf_override_calls.load());
	if (app_owns_route) {
		BC_ASSERT_EQUAL(_rf_preferred_input_calls.load(), 0, int, "%d");
		BC_ASSERT_EQUAL(_rf_override_calls.load(), 0, int, "%d");
	}
	if (ctx->card) ms_snd_card_set_app_owns_audio_route(ctx->card, FALSE);
	BC_ASSERT_NOT_EQUAL(holder_app_owns_audio_route(), 1, int, "%d");
}

/* (a) The session rate changes after the resampler setup and before the audio unit is created. */
static void rate_change_before_unit_creation(bool_t app_owns_route) {
	RateFollowCtx *ctx = new RateFollowCtx();
	if (rate_follow_setup(ctx, app_owns_route, 16000, FALSE)) {
		int created = _units_created.load();
		int stalls = _stalls_detected.load();
		_fake_rate = 48000.0;
		rate_follow_attach(ctx, TRUE);
		check_filters_follow_unit(ctx, 48000, "(a) after the unit started");
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(_stalls_detected.load() - stalls, 0, int, "%d");
		/* Told once, on this thread, when check_audio_unit_is_up() started the unit; not again by the second
		 * preprocess. */
		BC_ASSERT_EQUAL(ctx->read_notifications.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_notifications.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->notifications_off_tester_thread.load(), 0, int, "%d");
	}
	rate_follow_teardown(ctx, app_owns_route);
	delete ctx;
}

/* (b) The session rate changes when au_read_process's stall detector restarts the audio unit (ticker thread). */
static void rate_change_on_stalled_unit_restart(bool_t app_owns_route) {
	RateFollowCtx *ctx = new RateFollowCtx();
	if (rate_follow_setup(ctx, app_owns_route, 16000, FALSE)) {
		int stalls = _stalls_detected.load();
		rate_follow_attach(ctx, TRUE);
		check_filters_follow_unit(ctx, 16000, "(b) before the stall");
		/* Past the detector's first two checks (ticker time 0 and 3000 ms): the unit delivers samples, so it does not
		 * fire on its own; the stall below is the one we cause. */
		ms_usleep(stall_warmup_ms * 1000);
		BC_ASSERT_EQUAL(_stalls_detected.load() - stalls, 0, int, "%d");
		AudioUnit before = holder_audio_unit();
		int created = _units_created.load();
		int checks = _check_up_done.load();
		int stalls_off_tester = _stalls_detected_off_tester_thread.load();
		int notified_off_tester = ctx->notifications_off_tester_thread.load();
		stalls = _stalls_detected.load();
		_fake_rate = 48000.0;
		/* A real stall: the unit stops delivering samples while the holder still says Started. */
		OSStatus err = AudioOutputUnitStop(before);
		BC_ASSERT_EQUAL((int)err, 0, int, "%d");
		ms_message(RC_LOG "(b) audio unit %p stopped behind the holder's back, waiting for the stall detector", before);
		uint64_t start = bctbx_get_cur_time_ms();
		while (bctbx_get_cur_time_ms() - start < (uint64_t)stall_restart_wait_ms &&
		       !(_stalls_detected.load() > stalls && _units_created.load() > created && _check_up_done.load() > checks)) {
			ms_usleep(50000);
		}
		ms_message(RC_LOG "(b) after %i ms: stalls detected %i (off the tester thread %i), units created %i, "
		                  "check_audio_unit_is_up done %i, unit %p -> %p",
		           (int)(bctbx_get_cur_time_ms() - start), _stalls_detected.load() - stalls,
		           _stalls_detected_off_tester_thread.load() - stalls_off_tester, _units_created.load() - created,
		           _check_up_done.load() - checks, before, holder_audio_unit());
		BC_ASSERT_EQUAL(_stalls_detected.load() - stalls, 1, int, "%d");
		BC_ASSERT_EQUAL(_stalls_detected_off_tester_thread.load() - stalls_off_tester, 1, int, "%d");
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_GREATER(_check_up_done.load() - checks, 0, int, "%d");
		check_filters_follow_unit(ctx, 48000, "(b) after the stalled unit restarted");
		/* Both filters were told on the ticker thread, by the restart. */
		BC_ASSERT_EQUAL(ctx->notifications_off_tester_thread.load() - notified_off_tester, 2, int, "%d");
	}
	rate_follow_teardown(ctx, app_owns_route);
	delete ctx;
}

/* (c) The session rate does not change: the filters stay right and the unit is created once. */
static void no_rate_change(bool_t app_owns_route) {
	RateFollowCtx *ctx = new RateFollowCtx();
	if (rate_follow_setup(ctx, app_owns_route, 48000, FALSE)) {
		int created = _units_created.load();
		int stalls = _stalls_detected.load();
		rate_follow_attach(ctx, TRUE);
		AudioUnit first = holder_audio_unit();
		check_filters_follow_unit(ctx, 48000, "(c) after the unit started");
		ms_usleep(300000);
		check_filters_follow_unit(ctx, 48000, "(c) 300 ms later");
		BC_ASSERT_PTR_NOT_NULL(first);
		BC_ASSERT_PTR_EQUAL(holder_audio_unit(), first);
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(_stalls_detected.load() - stalls, 0, int, "%d");
	}
	rate_follow_teardown(ctx, app_owns_route);
	delete ctx;
}

/* CallKit mode off again, as the other cases expect: the session is notified as deactivated, then the app no longer
 * notifies activation (the holder then always considers the session activated). */
static void rate_follow_callkit_cleanup(RateFollowCtx *ctx) {
	if (!ctx->card) return;
	ms_snd_card_notify_audio_session_activated(ctx->card, FALSE);
	BC_ASSERT_EQUAL(holder_flag("audio_session_activated"), 0, int, "%d");
	ms_snd_card_app_notifies_activation(ctx->card, FALSE);
	BC_ASSERT_EQUAL(holder_flag("callkit_enabled"), 0, int, "%d");
	BC_ASSERT_EQUAL(holder_flag("audio_session_activated"), 1, int, "%d");
	BC_ASSERT_EQUAL(audio_unit_state(), 0, int, "%d");
}

/* (d) CallKit activates the session again at a new rate while the unit runs: au_audio_session_activated() takes the
 * "already activated" path (recreate_audio_unit), then handle_sample_rate_change() on the new Created unit (bufferizer
 * only) and check_audio_unit_is_up(), which configures and starts it at the new rate and notifies once. */
static void session_activated_again_at_new_rate(bool_t app_owns_route) {
	RateFollowCtx *ctx = new RateFollowCtx();
	if (rate_follow_setup(ctx, app_owns_route, 16000, TRUE)) {
		int created = _units_created.load();
		int stalls = _stalls_detected.load();
		rate_follow_attach(ctx, TRUE);
		check_filters_follow_unit(ctx, 16000, "(d) after the unit started");
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_notifications.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_notifications.load(), 1, int, "%d");
		AudioUnit before = holder_audio_unit();
		created = _units_created.load();
		int checks = _check_up_done.load();
		_fake_rate = 48000.0;
		ms_snd_card_notify_audio_session_activated(ctx->card, TRUE);
		ms_message(RC_LOG "(d) session activated again at 48000: units created %i, check_audio_unit_is_up done %i, unit %p "
		                  "-> %p, state %i",
		           _units_created.load() - created, _check_up_done.load() - checks, before, holder_audio_unit(),
		           audio_unit_state());
		/* A new unit, started by check_audio_unit_is_up() on this thread. */
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(_check_up_done.load() - checks, 1, int, "%d");
		check_filters_follow_unit(ctx, 48000, "(d) after the session was activated again");
		/* One more per filter, at the start: handle_sample_rate_change() ran on a Created unit and did not notify. */
		BC_ASSERT_EQUAL(ctx->read_notifications.load(), 2, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_notifications.load(), 2, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_rate_seen.load(), 48000, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_rate_seen.load(), 48000, int, "%d");
		BC_ASSERT_EQUAL(ctx->notifications_off_tester_thread.load(), 0, int, "%d");
		BC_ASSERT_EQUAL(_stalls_detected.load() - stalls, 0, int, "%d");
	}
	rate_follow_teardown(ctx, app_owns_route);
	rate_follow_callkit_cleanup(ctx);
	delete ctx;
}

/* (e) The rate changes on a route change before the unit starts (CallKit has not activated the session yet), then
 * CallKit activates it: handle_sample_rate_change() on the Created unit only sets the bufferizer, and the filters are
 * told once, when check_audio_unit_is_up() starts the unit. */
static void rate_change_on_route_change_before_start(bool_t app_owns_route) {
	RateFollowCtx *ctx = new RateFollowCtx();
	if (rate_follow_setup(ctx, app_owns_route, 16000, TRUE)) {
		int created = _units_created.load();
		int stalls = _stalls_detected.load();
		/* No unit yet, so not zombified: the holder only records it. */
		ms_snd_card_notify_audio_session_activated(ctx->card, FALSE);
		BC_ASSERT_EQUAL(holder_flag("audio_session_activated"), 0, int, "%d");
		BC_ASSERT_EQUAL(holder_flag("zombified"), 0, int, "%d");
		rate_follow_attach(ctx, FALSE);
		/* Created, not configured: the session is not activated. */
		BC_ASSERT_EQUAL(audio_unit_state(), 1, int, "%d");
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(bufferizer_rate(ctx->write), 16000, int, "%d");
		_fake_rate = 48000.0;
		ms_snd_card_notify_audio_route_changed(ctx->card);
		int buf_rate = bufferizer_rate(ctx->write);
		ms_message(RC_LOG "(e) route change at 48000 before the start: state %i, holder %i, configured %i, bufferizer %i, "
		                  "notifications read=%i write=%i",
		           audio_unit_state(), holder_rate(), holder_configured_rate(), buf_rate, ctx->read_notifications.load(),
		           ctx->write_notifications.load());
		BC_ASSERT_EQUAL(audio_unit_state(), 1, int, "%d");
		BC_ASSERT_EQUAL(holder_rate(), 48000, int, "%d");
		BC_ASSERT_EQUAL(buf_rate, 48000, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_notifications.load(), 0, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_notifications.load(), 0, int, "%d");
		ms_snd_card_notify_audio_session_activated(ctx->card, TRUE);
		check_filters_follow_unit(ctx, 48000, "(e) after CallKit activated the session");
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_notifications.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_notifications.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_rate_seen.load(), 48000, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_rate_seen.load(), 48000, int, "%d");
		BC_ASSERT_EQUAL(ctx->notifications_off_tester_thread.load(), 0, int, "%d");
		BC_ASSERT_EQUAL(_stalls_detected.load() - stalls, 0, int, "%d");
	}
	rate_follow_teardown(ctx, app_owns_route);
	rate_follow_callkit_cleanup(ctx);
	delete ctx;
}

/* (f) Another thread stores a new session rate in _rate after configure_audio_unit() and before the unit starts. The
 * unit runs at the rate it was configured with, so the filters must stay at it; the next route change then sees the
 * difference and rebuilds the unit at the new rate. */
static void rate_change_between_unit_configuration_and_start(bool_t app_owns_route) {
	RateFollowCtx *ctx = new RateFollowCtx();
	if (rate_follow_setup(ctx, app_owns_route, 16000, FALSE)) {
		int created = _units_created.load();
		int stalls = _stalls_detected.load();
		_mid_start_read = ctx->read;
		_mid_start_rate = 48000.0;
		_mid_start_fired = 0;
		_mid_start_state_seen = -1;
		_mid_start_armed = true;
		rate_follow_attach(ctx, TRUE);
		_mid_start_armed = false;
		ms_message(RC_LOG "(f) seam: fired %i, state seen on the other thread %i, its GET %i, holder rate before the start %i",
		           _mid_start_fired.load(), _mid_start_state_seen.load(), _mid_start_get_rate.load(),
		           _mid_start_holder_rate.load());
		/* The race happened: the other thread ran while the unit was Configured and stored 48000 in _rate. */
		BC_ASSERT_EQUAL(_mid_start_fired.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(_mid_start_state_seen.load(), 2, int, "%d"); /* MSAudioUnitConfigured */
		BC_ASSERT_EQUAL(_mid_start_holder_rate.load(), 48000, int, "%d");
		check_filters_follow_unit_at(ctx, 16000, 48000, "(f) after the unit started");
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_notifications.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_notifications.load(), 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_rate_seen.load(), 16000, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_rate_seen.load(), 16000, int, "%d");
		/* The next route change: the session rate (48000) differs from the unit's, so the unit is rebuilt at 48000. */
		created = _units_created.load();
		ms_snd_card_notify_audio_route_changed(ctx->card);
		check_filters_follow_unit(ctx, 48000, "(f) after the route change");
		BC_ASSERT_EQUAL(_units_created.load() - created, 1, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_notifications.load(), 2, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_notifications.load(), 2, int, "%d");
		BC_ASSERT_EQUAL(ctx->read_rate_seen.load(), 48000, int, "%d");
		BC_ASSERT_EQUAL(ctx->write_rate_seen.load(), 48000, int, "%d");
		BC_ASSERT_EQUAL(ctx->notifications_off_tester_thread.load(), 0, int, "%d");
		BC_ASSERT_EQUAL(_stalls_detected.load() - stalls, 0, int, "%d");
	}
	_mid_start_armed = false;
	_mid_start_read = NULL;
	rate_follow_teardown(ctx, app_owns_route);
	delete ctx;
}

static void run_rate_follow_case(void (*scenario)(bool_t)) {
	@autoreleasepool {
		install_rate_seam();
		scenario(FALSE);
		scenario(TRUE);
		remove_rate_seam();
		BC_ASSERT_NOT_EQUAL(holder_app_owns_audio_route(), 1, int, "%d");
	}
}

static void rate_change_between_resampler_setup_and_unit_creation(void) {
	run_rate_follow_case(rate_change_before_unit_creation);
}

static void rate_change_when_stalled_unit_restarts(void) {
	run_rate_follow_case(rate_change_on_stalled_unit_restart);
}

static void no_rate_change_filters_stay_right(void) {
	run_rate_follow_case(no_rate_change);
}

static void session_activated_again_at_new_rate_while_unit_runs(void) {
	run_rate_follow_case(session_activated_again_at_new_rate);
}

static void rate_change_on_route_change_before_unit_starts(void) {
	run_rate_follow_case(rate_change_on_route_change_before_start);
}

static void session_rate_changes_between_unit_configuration_and_start(void) {
	run_rate_follow_case(rate_change_between_unit_configuration_and_start);
}

static test_t iounit_route_change_tests[] = {
    TEST_NO_TAG("Route change during teardown (null filter)", route_change_during_teardown_null_filter),
    TEST_NO_TAG("Teardown while the notification is being delivered", teardown_while_notification_delivered),
    TEST_NO_TAG("Route change on a live call is delivered", route_change_on_live_call_delivered),
    TEST_NO_TAG("App owns route: no route write after a reload card change",
                app_owns_route_no_write_after_reload_card_change),
    TEST_NO_TAG("Default: route written after a reload card change", default_route_written_after_reload_card_change),
    TEST_NO_TAG("App owns route: no route write on configure/activate", app_owns_route_no_write_on_configure_activate),
    TEST_NO_TAG("Default: route written on configure/activate", default_route_written_on_configure_activate),
    TEST_NO_TAG("Rate change between resampler setup and audio unit creation",
                rate_change_between_resampler_setup_and_unit_creation),
    TEST_NO_TAG("Rate change when a stalled audio unit restarts", rate_change_when_stalled_unit_restarts),
    TEST_NO_TAG("No rate change: filters stay right and the unit is not rebuilt", no_rate_change_filters_stay_right),
    TEST_NO_TAG("Session activated again at a new rate while the unit runs",
                session_activated_again_at_new_rate_while_unit_runs),
    TEST_NO_TAG("Rate change on a route change before the unit starts", rate_change_on_route_change_before_unit_starts),
    TEST_NO_TAG("Session rate changes between unit configuration and start",
                session_rate_changes_between_unit_configuration_and_start)};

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
