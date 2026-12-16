/*
 * Copyright (c) 2010-2022 Belledonne Communications SARL.
 *
 * This file is part of Liblinphone
 * (see https://gitlab.linphone.org/BC/public/liblinphone).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#include <sys/stat.h>
#include <sys/types.h>

#include <bctoolbox/defs.h>

#include "belle-sip/sipstack.h"

#include "mediastreamer2/msutils.h"

#include "liblinphone_tester.h"
#include "linphone/api/c-call-log.h"
#include "linphone/core.h"
#include "linphone/lpconfig.h"
#include "shared_tester_functions.h"
#include "tester_utils.h"

/*Case where the caller disconnects just after initiating the call (state outgoingprogress).
The callee may not have received the INVITE, so we can't send new INVITE with Replaces header,
otherwise the callee is likely to send a 481 Call Leg / Transaction does not exist, per RFC3261.
Instead, we send a CANCEL and then a new INVITE without Replaces header.*/
static void recovered_call_on_network_switch_in_very_early_state(void) {
	LinphoneCall *incoming_call;
	const LinphoneCallParams *remote_params;

	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");

	/* This is to activate media relay on Flexisip server*/
	linphone_core_set_user_agent(marie->lc, "Natted Linphone", NULL);
	linphone_core_set_user_agent(pauline->lc, "Natted Linphone", NULL);

	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingProgress, 1)))
		goto end;

	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;

	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallOutgoingRinging, 0, int, "%i");
	linphone_core_set_network_reachable(marie->lc, FALSE);
	linphone_core_set_network_reachable(marie->lc, TRUE);

	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1))) goto end;

	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 2)))
		goto end;

	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1));
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallOutgoingRinging, 1, int, "%i");

	incoming_call = linphone_core_get_current_call(pauline->lc);
	remote_params = linphone_call_get_remote_params(incoming_call);
	BC_ASSERT_PTR_NOT_NULL(remote_params);
	if (remote_params != NULL) {
		/* there should be no Replaces header here.*/
		const char *replaces_header = linphone_call_params_get_custom_header(remote_params, "Replaces");
		BC_ASSERT_PTR_NULL(replaces_header);
	}
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallIncomingReceived, 2, int, "%i");

	liblinphone_tester_check_rtcp(marie, pauline);

	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 2));
end:

	linphone_core_manager_destroy(pauline);
	linphone_core_manager_destroy(marie);
}

static void recovered_call_on_network_family_switch_in_early_state(void) {
	LinphoneCall *incoming_call;
	const LinphoneCallParams *remote_params;
	const char *ip;

	if (!liblinphone_tester_ipv6_available()) {
		bctbx_warning("Test skipped, no ipv6.");
		return;
	}

	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_sips_rc");

	/* This is to activate media relay on Flexisip server*/
	// linphone_core_set_user_agent(marie->lc, "Natted Linphone", NULL);
	// linphone_core_set_user_agent(pauline->lc, "Natted Linphone", NULL);

	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingProgress, 1)))
		goto end;

	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	ip = _linphone_call_get_remote_rtp_address(linphone_core_get_current_call(pauline->lc));
	if (BC_ASSERT_PTR_NOT_NULL(ip)) {
		BC_ASSERT_TRUE(ms_is_ipv6(ip));
	}

	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallOutgoingRinging, 0, int, "%i");
	linphone_core_set_network_reachable(marie->lc, FALSE);
	linphone_core_enable_ipv6(marie->lc, FALSE);
	linphone_core_set_network_reachable(marie->lc, TRUE);

	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1))) goto end;

	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 2)))
		goto end;

	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1));
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallOutgoingRinging, 1, int, "%i");

	incoming_call = linphone_core_get_current_call(pauline->lc);
	remote_params = linphone_call_get_remote_params(incoming_call);

	ip = _linphone_call_get_remote_rtp_address(incoming_call);
	if (BC_ASSERT_PTR_NOT_NULL(ip)) {
		BC_ASSERT_TRUE(!ms_is_ipv6(ip));
	}

	BC_ASSERT_PTR_NOT_NULL(remote_params);
	if (remote_params != NULL) {
		/* there should be no Replaces header here.*/
		const char *replaces_header = linphone_call_params_get_custom_header(remote_params, "Replaces");
		BC_ASSERT_PTR_NULL(replaces_header);
	}
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallIncomingReceived, 2, int, "%i");

	liblinphone_tester_check_rtcp(marie, pauline);

	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 2));
end:

	linphone_core_manager_destroy(pauline);
	linphone_core_manager_destroy(marie);
}

static void call_log_updated(LinphoneCore *lc, LinphoneCallLog *cl) {
	LinphoneCoreCbs *current = linphone_core_get_current_callbacks(lc);
	int *counter = (int *)linphone_core_cbs_get_user_data(current);
	(*counter)++;
	BC_ASSERT_PTR_NOT_NULL(cl);
}

/*Case where the caller disconnects just after receiving the 180 Ringing (OutgoingRinging state)
 In this scenario, we send a new INVITE with a Replaces header.*/
static void recovered_call_on_network_switch_in_early_state(LinphoneCoreManager *callerMgr) {
	const LinphoneCallParams *remote_params;
	LinphoneCall *incoming_call, *outgoing_call;
	LinphoneCoreCbs *core_cbs = linphone_factory_create_core_cbs(linphone_factory_get());
	int number_of_call_log_updated = 0;
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");

	linphone_core_cbs_set_user_data(core_cbs, &number_of_call_log_updated);
	linphone_core_cbs_set_call_log_updated(core_cbs, call_log_updated);
	linphone_core_add_callbacks(callerMgr->lc, core_cbs);

	outgoing_call = linphone_core_invite_address(callerMgr->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(
	        wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_LinphoneCallOutgoingRinging, 1));
	BC_ASSERT_EQUAL(number_of_call_log_updated, 1, int, "%d");

	linphone_core_set_network_reachable(callerMgr->lc, FALSE);
	wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(callerMgr->lc, TRUE);
	wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_NetworkReachableTrue, 2);
	bool_t callerSupportsReplaces = sal_has_supported_tag(linphone_core_get_sal(callerMgr->lc), "replaces");
	if (!!callerSupportsReplaces) {
		BC_ASSERT_TRUE(
		    wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_LinphoneCallOutgoingProgress, 2));
		char *repared_callid = bctbx_strdup(linphone_call_log_get_call_id(linphone_call_get_call_log(outgoing_call)));

		BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_LinphoneCallOutgoingRinging, 2));
		BC_ASSERT_EQUAL(number_of_call_log_updated, 2, int, "%d");
		BC_ASSERT_STRING_EQUAL(linphone_call_log_get_call_id(linphone_call_get_call_log(outgoing_call)),
		                       repared_callid);

		incoming_call = linphone_core_get_current_call(pauline->lc);
		remote_params = linphone_call_get_remote_params(incoming_call);
		BC_ASSERT_PTR_NOT_NULL(remote_params);
		if (remote_params != NULL) {
			const char *replaces_header = linphone_call_params_get_custom_header(remote_params, "Replaces");
			BC_ASSERT_PTR_NOT_NULL(replaces_header);
		}

		linphone_call_accept(incoming_call);
		BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_LinphoneCallStreamsRunning, 1));
		BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

		liblinphone_tester_check_rtcp(callerMgr, pauline);
		/*to make sure the call is only "repaired one time"*/
		BC_ASSERT_STRING_EQUAL(linphone_call_log_get_call_id(linphone_call_get_call_log(outgoing_call)),
		                       repared_callid);

		bctbx_free(repared_callid);

		linphone_call_terminate(incoming_call);
	} else {
		BC_ASSERT_FALSE(
		    wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_LinphoneCallOutgoingProgress, 2));
	}
	BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &callerMgr->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(callerMgr->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));

end:
	linphone_core_remove_callbacks(callerMgr->lc, core_cbs);
	linphone_core_cbs_unref(core_cbs);
	linphone_core_manager_destroy(pauline);
}
static void recovered_call_on_network_switch_in_early_state_1(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	recovered_call_on_network_switch_in_early_state(marie);
	linphone_core_manager_destroy(marie);
}

static void recovered_call_on_network_switch_in_early_state_without_replaces_support(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	linphone_core_remove_supported_tag(marie->lc, "replaces");
	recovered_call_on_network_switch_in_early_state(marie);
	linphone_core_manager_destroy(marie);
}

static void recovered_call_on_network_switch_in_early_state_1_no_database(void) {
	LinphoneCoreManager *marie = linphone_core_manager_create("marie_rc");
	linphone_core_enable_database(marie->lc, false);
	linphone_core_manager_start(marie, TRUE);
	recovered_call_on_network_switch_in_early_state(marie);
	linphone_core_manager_destroy(marie);
}

static void recovered_call_on_network_switch_in_early_state_1_udp(void) {
	LinphoneCoreManager *laure = linphone_core_manager_new("laure_rc_udp");
	recovered_call_on_network_switch_in_early_state(laure);
	linphone_core_manager_destroy(laure);
}

/*purpose of this test is to make sure call is not repaired several time if multiple account are configured*/
static void recovered_call_on_network_switch_in_early_state_1_multi_account(void) {
	LinphoneCoreManager *roger = linphone_core_manager_new("multi_account_rc");
	/*do not use current default account as we want to make sure it will not be register the last one after network
	 * switch*/
	/*linphone_address_unref(roger->identity);
	roger->identity =
	linphone_address_clone(linphone_account_params_get_identity_address(linphone_account_get_params((LinphoneAccount
	*)bctbx_list_get_data(bctbx_list_next(linphone_core_get_account_list(roger->lc))))));
	linphone_address_clean(roger->identity);
	*/
	linphone_core_set_default_account(
	    roger->lc, (LinphoneAccount *)bctbx_list_get_data(bctbx_list_next(linphone_core_get_account_list(roger->lc))));
	recovered_call_on_network_switch_in_early_state(roger);
	linphone_core_manager_destroy(roger);
}

/*case where the caller disconnects just after the call is accepted*/
static void recovered_call_on_network_switch_in_early_state_2(void) {
	LinphoneCall *incoming_call;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");

	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	incoming_call = linphone_core_get_current_call(pauline->lc);
	linphone_call_accept(incoming_call);
	linphone_core_set_network_reachable(marie->lc, FALSE);
	wait_for(marie->lc, pauline->lc, &marie->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(marie->lc, TRUE);
	wait_for(marie->lc, pauline->lc, &marie->stat.number_of_NetworkReachableTrue, 2);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingProgress, 2));

	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

/*case where the callee disconnects between the moment it receives the call and the moment it accepts the call*/
static void recovered_call_on_network_switch_in_early_state_3(void) {
	LinphoneCall *incoming_call;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");

	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	linphone_core_set_network_reachable(pauline->lc, FALSE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(pauline->lc, TRUE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableTrue, 2);

	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	incoming_call = linphone_core_get_current_call(pauline->lc);
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

/*case where the callee disconnects just after accepting the call*/
static void recovered_call_on_network_switch_in_early_state_4(void) {
	LinphoneCall *incoming_call;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_rc");

	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	incoming_call = linphone_core_get_current_call(pauline->lc);
	linphone_call_accept(incoming_call);
	linphone_core_set_network_reachable(pauline->lc, FALSE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(pauline->lc, TRUE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableTrue, 2);

	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

	BC_ASSERT_TRUE(sal_call_dialog_request_pending(linphone_call_get_op_as_sal_op(incoming_call)));
	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	BC_ASSERT_FALSE(sal_call_dialog_request_pending(linphone_call_get_op_as_sal_op(incoming_call)));
	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

/* Waits until the callee's call runs on another op than old_op, i.e. MediaSessionPrivate::replaceOp moved it. */
static bool_t wait_for_ringing_call_moved(LinphoneCoreManager *caller,
                                          LinphoneCoreManager *callee,
                                          LinphoneCall *callee_call,
                                          const SalOp *old_op) {
	MSTimeSpec start;
	liblinphone_tester_clock_start(&start);
	while (linphone_call_get_op_as_sal_op(callee_call) == old_op && !liblinphone_tester_clock_elapsed(&start, 10000)) {
		wait_for_until(caller->lc, callee->lc, NULL, 0, 20);
	}
	return linphone_call_get_op_as_sal_op(callee_call) != old_op;
}

/* The callee's network goes down and up while its call rings. The proxy forks the pending INVITE (same Call-ID) to the
 * callee's new registration and the callee moves its broken call to it (CorePrivate::inviteReplacesABrokenCall ->
 * MediaSessionPrivate::replaceOp). Returns TRUE once the callee's call runs on a new op, i.e. the move happened. */
static bool_t move_ringing_call_by_callee_network_switch(LinphoneCoreManager *caller,
                                                         LinphoneCoreManager *callee,
                                                         LinphoneCall *callee_call) {
	const SalOp *old_op = linphone_call_get_op_as_sal_op(callee_call);
	int reachable_false = callee->stat.number_of_NetworkReachableFalse;
	int reachable_true = callee->stat.number_of_NetworkReachableTrue;

	linphone_core_set_network_reachable(callee->lc, FALSE);
	wait_for(caller->lc, callee->lc, &callee->stat.number_of_NetworkReachableFalse, reachable_false + 1);
	linphone_core_set_network_reachable(callee->lc, TRUE);
	wait_for(caller->lc, callee->lc, &callee->stat.number_of_NetworkReachableTrue, reachable_true + 1);
	return wait_for_ringing_call_moved(caller, callee, callee_call, old_op);
}

/* The caller's network goes down and up while the call rings. The caller repairs its call with a new INVITE carrying
 * Replaces, built from a new local media description (CallSessionPrivate::repairByNewInvite), and the callee moves its
 * ringing call to it (CorePrivate::inviteReplacesABrokenCall -> MediaSessionPrivate::replaceOp). With ICE, the caller's
 * ICE session is reset first, as liblinphone does when it repairs an answered call
 * (MediaSessionPrivate::reinviteToRecoverFromConnectionLoss): the new INVITE then carries new ICE credentials and newly
 * gathered candidates. Returns TRUE once the callee's call runs on a new op. */
static bool_t move_ringing_call_by_caller_network_switch(LinphoneCoreManager *caller,
                                                         LinphoneCoreManager *callee,
                                                         LinphoneCall *caller_call,
                                                         LinphoneCall *callee_call) {
	const SalOp *old_op = linphone_call_get_op_as_sal_op(callee_call);
	int reachable_false = caller->stat.number_of_NetworkReachableFalse;
	int reachable_true = caller->stat.number_of_NetworkReachableTrue;
	int progress = caller->stat.number_of_LinphoneCallOutgoingProgress;
	IceSession *caller_ice = linphone_call_get_ice_session(caller_call);

	if (caller_ice) ice_session_reset(caller_ice, IR_Controlling);
	linphone_core_set_network_reachable(caller->lc, FALSE);
	wait_for(caller->lc, callee->lc, &caller->stat.number_of_NetworkReachableFalse, reachable_false + 1);
	linphone_core_set_network_reachable(caller->lc, TRUE);
	wait_for(caller->lc, callee->lc, &caller->stat.number_of_NetworkReachableTrue, reachable_true + 1);
	/* The new INVITE with Replaces */
	if (!BC_ASSERT_TRUE(
	        wait_for(caller->lc, callee->lc, &caller->stat.number_of_LinphoneCallOutgoingProgress, progress + 1)))
		return FALSE;
	return wait_for_ringing_call_moved(caller, callee, callee_call, old_op);
}

static void enable_ice(LinphoneCoreManager *mgr) {
	linphone_core_set_firewall_policy(mgr->lc, LinphonePolicyUseIce);
	linphone_core_manager_wait_for_stun_resolution(mgr);
}

/* The callee's ICE session never started its connectivity checks: ice_session_start_connectivity_checks() (the only
 * writer of connectivity_checks_start_ts, -1 until then) was not called, the audio check list has no candidate pair,
 * no STUN transaction and does not process checks. Its remote credentials are still the expected ones (those of the
 * INVITE seen at IncomingReceived). */
static void check_ringing_call_has_no_ice_checks(LinphoneCall *call, const char *remote_ufrag, const char *remote_pwd) {
	IceSession *ice = linphone_call_get_ice_session(call);
	IceCheckList *cl;
	if (!BC_ASSERT_PTR_NOT_NULL(ice)) return;
	BC_ASSERT_EQUAL((long long)ice->connectivity_checks_start_ts.tv_sec, -1LL, long long, "%lld");
	cl = ice_session_check_list(ice, 0);
	if (!BC_ASSERT_PTR_NOT_NULL(cl)) return;
	BC_ASSERT_FALSE(cl->connectivity_checks_running);
	BC_ASSERT_PTR_NULL(cl->pairs);
	BC_ASSERT_PTR_NULL(cl->check_list);
	BC_ASSERT_PTR_NULL(cl->valid_list);
	BC_ASSERT_PTR_NULL(cl->transaction_list);
	BC_ASSERT_STRING_EQUAL(ice_check_list_remote_ufrag(cl), remote_ufrag);
	BC_ASSERT_STRING_EQUAL(ice_check_list_remote_pwd(cl), remote_pwd);
}

/* A moved call that still rings has not started its audio stream and has sent no RTP; with ICE, no connectivity check
 * runs either. */
static void check_moved_ringing_call_has_no_media(LinphoneCall *call,
                                                  bool_t use_ice,
                                                  const char *ice_remote_ufrag,
                                                  const char *ice_remote_pwd) {
	MediaStream *ms;
	BC_ASSERT_EQUAL(linphone_call_get_state(call), LinphoneCallIncomingReceived, int, "%i");
	if (linphone_call_get_state(call) != LinphoneCallIncomingReceived) return;
	BC_ASSERT_EQUAL(_linphone_call_get_nb_audio_starts(call), 0, unsigned int, "%u");
	ms = linphone_call_get_stream(call, LinphoneStreamTypeAudio);
	if (!BC_ASSERT_PTR_NOT_NULL(ms)) return;
	BC_ASSERT_EQUAL(media_stream_get_state(ms), MSStreamInitialized, int, "%i");
	if (BC_ASSERT_PTR_NOT_NULL(ms->sessions.rtp_session)) {
		BC_ASSERT_EQUAL((unsigned long long)rtp_session_get_stats(ms->sessions.rtp_session)->packet_sent, 0ULL,
		                unsigned long long, "%llu");
	}
	if (use_ice) check_ringing_call_has_no_ice_checks(call, ice_remote_ufrag, ice_remote_pwd);
}

/* The callee sends its audio to the RTP address and port the caller announced in its SDP. */
static void check_callee_rtp_destination(LinphoneCall *callee_call, LinphoneCall *caller_call) {
	MediaStream *callee_ms = linphone_call_get_stream(callee_call, LinphoneStreamTypeAudio);
	MediaStream *caller_ms = linphone_call_get_stream(caller_call, LinphoneStreamTypeAudio);
	const char *caller_sdp_ip = _linphone_call_get_local_rtp_address(caller_call);
	const char *dest_ip;
	char ip[64] = {0};
	int port = 0;
	RtpSession *session;

	if (!BC_ASSERT_PTR_NOT_NULL(callee_ms) || !BC_ASSERT_PTR_NOT_NULL(caller_ms)) return;
	session = callee_ms->sessions.rtp_session;
	bctbx_sockaddr_to_ip_address((struct sockaddr *)&session->rtp.gs.rem_addr, session->rtp.gs.rem_addrlen, ip,
	                             sizeof(ip), &port);
	dest_ip = (strncmp(ip, "::ffff:", 7) == 0) ? ip + 7 : ip;
	ms_message("Callee RTP destination [%s]:%d, caller SDP address [%s], caller RTP port %d", dest_ip, port,
	           caller_sdp_ip, rtp_session_get_local_port(caller_ms->sessions.rtp_session));
	BC_ASSERT_EQUAL(port, rtp_session_get_local_port(caller_ms->sessions.rtp_session), int, "%d");
	BC_ASSERT_STRING_EQUAL(dest_ip, caller_sdp_ip);
	BC_ASSERT_STRING_EQUAL(_linphone_call_get_remote_rtp_address(callee_call), caller_sdp_ip);
}

/* With ICE, the callee's audio check list uses the remote credentials of the INVITE the call was moved to. */
static void check_callee_ice_remote_credentials(LinphoneCall *callee_call, const char *ufrag, const char *pwd) {
	IceSession *ice = linphone_call_get_ice_session(callee_call);
	IceCheckList *cl = ice ? ice_session_check_list(ice, 0) : NULL;
	if (!BC_ASSERT_PTR_NOT_NULL(cl)) return;
	ms_message("Callee ICE check list remote credentials [%s] [%s], expected [%s] [%s]",
	           ice_check_list_remote_ufrag(cl), ice_check_list_remote_pwd(cl), ufrag, pwd);
	BC_ASSERT_STRING_EQUAL(ice_check_list_remote_ufrag(cl), ufrag);
	BC_ASSERT_STRING_EQUAL(ice_check_list_remote_pwd(cl), pwd);
}

typedef enum _MovedRingingCallEnd {
	MovedRingingCallAnswered,
	MovedRingingCallDeclined,
	MovedRingingCallCancelled
} MovedRingingCallEnd;

typedef struct _MovedRingingCallConfig {
	int moves;               /* Number of network switches while the call rings */
	MovedRingingCallEnd end; /* How the call ends after the moves */
	bool_t use_ice;          /* ICE on both cores */
	bool_t caller_switch;    /* The caller's network switches (new INVITE with Replaces), not the callee's */
} MovedRingingCallConfig;

/* Case where the callee's network (or the caller's) switches while the call rings and the call is moved, then the call
 * is answered, declined by the callee or cancelled by the caller. A moved ringing call must keep its audio closed until
 * it is answered: no stream start, no RTP, no no-RTP timeout, no ICE connectivity checks. The no-RTP timeout is lowered
 * to 3 s (instead of 30 s by default) so that the answer comes more than twice that timeout after the move while the
 * proxy still keeps the call (fork timeout). */
static void recovered_call_on_network_switch_in_early_state_moved(const MovedRingingCallConfig *config) {
	LinphoneCall *incoming_call = NULL;
	LinphoneCall *outgoing_call;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	const int nortp_timeout = 3;
	char *first_ufrag = NULL, *first_pwd = NULL, *first_candidates = NULL;
	char *moved_ufrag = NULL, *moved_pwd = NULL, *moved_candidates = NULL;
	int i;

	/* The tester plays a file only for the second core manager: let the caller send RTP too */
	linphone_core_set_use_files(marie->lc, TRUE);
	if (config->end == MovedRingingCallAnswered) linphone_core_set_nortp_timeout(pauline->lc, nortp_timeout);
	if (config->use_ice) {
		enable_ice(marie);
		enable_ice(pauline);
	}

	outgoing_call = linphone_core_invite_address(marie->lc, pauline->identity);
	linphone_call_ref(outgoing_call);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;
	incoming_call = linphone_core_get_current_call(pauline->lc);
	if (!BC_ASSERT_PTR_NOT_NULL(incoming_call)) goto end;
	linphone_call_ref(incoming_call);

	if (config->use_ice) {
		/* The first INVITE's ICE credentials are the caller's, and the callee's ICE session already took them when
		 * the call came in (MediaSession::initiateIncoming -> IceService::createStreams) */
		first_ufrag = _linphone_call_get_remote_ice_ufrag(incoming_call);
		first_pwd = _linphone_call_get_remote_ice_pwd(incoming_call);
		first_candidates = _linphone_call_get_remote_ice_candidates(incoming_call);
		ms_message("First INVITE ICE ufrag [%s] pwd [%s] candidates [%s]", first_ufrag, first_pwd, first_candidates);
		if (!BC_ASSERT_PTR_NOT_NULL(first_ufrag) || !BC_ASSERT_PTR_NOT_NULL(first_pwd) ||
		    !BC_ASSERT_PTR_NOT_NULL(first_candidates))
			goto end;
		BC_ASSERT_STRING_EQUAL(first_ufrag, ice_session_local_ufrag(linphone_call_get_ice_session(outgoing_call)));
		BC_ASSERT_STRING_EQUAL(first_pwd, ice_session_local_pwd(linphone_call_get_ice_session(outgoing_call)));
		check_ringing_call_has_no_ice_checks(incoming_call, first_ufrag, first_pwd);
	}

	for (i = 0; i < config->moves; i++) {
		if (config->caller_switch) {
			if (!BC_ASSERT_TRUE(
			        move_ringing_call_by_caller_network_switch(marie, pauline, outgoing_call, incoming_call)))
				goto end;
			BC_ASSERT_PTR_NOT_NULL(
			    linphone_call_params_get_custom_header(linphone_call_get_remote_params(incoming_call), "Replaces"));
		} else if (!BC_ASSERT_TRUE(move_ringing_call_by_callee_network_switch(marie, pauline, incoming_call))) goto end;
		/* The call was moved, not replaced by a new one */
		BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallIncomingReceived, 1, int, "%d");
		BC_ASSERT_PTR_EQUAL(linphone_core_get_current_call(pauline->lc), incoming_call);
		BC_ASSERT_STRING_EQUAL(linphone_call_log_get_call_id(linphone_call_get_call_log(incoming_call)),
		                       linphone_call_log_get_call_id(linphone_call_get_call_log(outgoing_call)));
		if (config->use_ice) {
			bctbx_free(moved_ufrag);
			bctbx_free(moved_pwd);
			bctbx_free(moved_candidates);
			moved_ufrag = _linphone_call_get_remote_ice_ufrag(incoming_call);
			moved_pwd = _linphone_call_get_remote_ice_pwd(incoming_call);
			moved_candidates = _linphone_call_get_remote_ice_candidates(incoming_call);
			ms_message("Moved INVITE ICE ufrag [%s] pwd [%s] candidates [%s]", moved_ufrag, moved_pwd,
			           moved_candidates);
			if (!BC_ASSERT_PTR_NOT_NULL(moved_ufrag) || !BC_ASSERT_PTR_NOT_NULL(moved_pwd) ||
			    !BC_ASSERT_PTR_NOT_NULL(moved_candidates))
				goto end;
			if (config->caller_switch) {
				/* The caller's new INVITE carries its new ICE credentials */
				BC_ASSERT_STRING_NOT_EQUAL(moved_ufrag, first_ufrag);
				BC_ASSERT_STRING_NOT_EQUAL(moved_pwd, first_pwd);
				BC_ASSERT_STRING_EQUAL(moved_ufrag,
				                       ice_session_local_ufrag(linphone_call_get_ice_session(outgoing_call)));
				BC_ASSERT_STRING_EQUAL(moved_pwd, ice_session_local_pwd(linphone_call_get_ice_session(outgoing_call)));
			} else {
				/* The proxy forked the same INVITE again: same SDP */
				BC_ASSERT_STRING_EQUAL(moved_ufrag, first_ufrag);
				BC_ASSERT_STRING_EQUAL(moved_pwd, first_pwd);
				BC_ASSERT_STRING_EQUAL(moved_candidates, first_candidates);
			}
		}
		if (config->end != MovedRingingCallAnswered) break;
		wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);
		/* Nothing of the new INVITE reached the ICE session at the move: it still has the first INVITE's
		 * credentials and runs no check */
		check_moved_ringing_call_has_no_media(incoming_call, config->use_ice, first_ufrag, first_pwd);
		/* Ring past the no-RTP timeout: the call must not end because of lost media */
		BC_ASSERT_FALSE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1,
		                               (i == config->moves - 1) ? 7000 : 3000));
		check_moved_ringing_call_has_no_media(incoming_call, config->use_ice, first_ufrag, first_pwd);
		BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallError, 0, int, "%d");
		BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallEnd, 0, int, "%d");
		BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallError, 0, int, "%d");
		BC_ASSERT_EQUAL(linphone_call_get_state(outgoing_call), LinphoneCallOutgoingRinging, int, "%i");
	}
	if (linphone_call_get_state(incoming_call) != LinphoneCallIncomingReceived) goto end;

	switch (config->end) {
		case MovedRingingCallAnswered:
			linphone_call_accept(incoming_call);
			if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1)))
				goto end;
			if (!BC_ASSERT_TRUE(
			        wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1)))
				goto end;
			if (config->use_ice) {
				/* At the answer the callee's ICE session took the moved INVITE's credentials */
				check_callee_ice_remote_credentials(incoming_call, moved_ufrag, moved_pwd);
				/* ICE completes, then the caller sends its ICE re-INVITE */
				BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
				BC_ASSERT_TRUE(
				    wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
				BC_ASSERT_TRUE(check_ice(marie, pauline, LinphoneIceStateHostConnection));
				check_callee_ice_remote_credentials(incoming_call, moved_ufrag, moved_pwd);
			}
			/* The audio stream started once, at the answer */
			BC_ASSERT_EQUAL(_linphone_call_get_nb_audio_starts(incoming_call), 1, unsigned int, "%u");
			BC_ASSERT_EQUAL(media_stream_get_state(linphone_call_get_stream(incoming_call, LinphoneStreamTypeAudio)),
			                MSStreamStarted, int, "%i");
			check_callee_rtp_destination(incoming_call, outgoing_call);
			liblinphone_tester_check_rtcp(marie, pauline);
			{
				LinphoneCallStats *pauline_stats = linphone_call_get_audio_stats(incoming_call);
				LinphoneCallStats *marie_stats = linphone_call_get_audio_stats(outgoing_call);
				if (BC_ASSERT_PTR_NOT_NULL(pauline_stats) && BC_ASSERT_PTR_NOT_NULL(marie_stats)) {
					BC_ASSERT_GREATER_STRICT((unsigned long long)linphone_call_stats_get_rtp_packet_sent(pauline_stats),
					                         0ULL, unsigned long long, "%llu");
					BC_ASSERT_GREATER_STRICT((unsigned long long)linphone_call_stats_get_rtp_packet_recv(pauline_stats),
					                         0ULL, unsigned long long, "%llu");
					BC_ASSERT_GREATER_STRICT((unsigned long long)linphone_call_stats_get_rtp_packet_sent(marie_stats),
					                         0ULL, unsigned long long, "%llu");
					BC_ASSERT_GREATER_STRICT((unsigned long long)linphone_call_stats_get_rtp_packet_recv(marie_stats),
					                         0ULL, unsigned long long, "%llu");
				}
				if (pauline_stats) linphone_call_stats_unref(pauline_stats);
				if (marie_stats) linphone_call_stats_unref(marie_stats);
			}
			linphone_call_terminate(incoming_call);
			break;
		case MovedRingingCallDeclined:
			wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);
			linphone_call_decline(incoming_call, LinphoneReasonDeclined);
			break;
		case MovedRingingCallCancelled:
			wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);
			linphone_call_terminate(outgoing_call);
			break;
	}
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallIncomingReceived, 1, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallError, 0, int, "%d");
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallError, 0, int, "%d");
	{
		LinphoneCallLog *pauline_log = linphone_call_get_call_log(incoming_call);
		LinphoneCallLog *marie_log = linphone_call_get_call_log(outgoing_call);
		BC_ASSERT_STRING_EQUAL(linphone_call_log_get_call_id(pauline_log), linphone_call_log_get_call_id(marie_log));
		switch (config->end) {
			case MovedRingingCallAnswered:
				BC_ASSERT_EQUAL(linphone_call_log_get_status(pauline_log), LinphoneCallSuccess, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_log_get_status(marie_log), LinphoneCallSuccess, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_get_reason(incoming_call), LinphoneReasonNone, int, "%i");
				break;
			case MovedRingingCallDeclined:
				BC_ASSERT_EQUAL(linphone_call_log_get_status(pauline_log), LinphoneCallDeclined, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_log_get_status(marie_log), LinphoneCallDeclined, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_log_get_duration(pauline_log), 0, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_get_reason(incoming_call), LinphoneReasonDeclined, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_get_reason(outgoing_call), LinphoneReasonDeclined, int, "%i");
				BC_ASSERT_EQUAL(linphone_error_info_get_protocol_code(linphone_call_get_error_info(outgoing_call)), 603,
				                int, "%i");
				break;
			case MovedRingingCallCancelled:
				BC_ASSERT_EQUAL(linphone_call_log_get_status(pauline_log), LinphoneCallMissed, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_log_get_status(marie_log), LinphoneCallAborted, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_log_get_duration(pauline_log), 0, int, "%i");
				BC_ASSERT_EQUAL(linphone_call_get_reason(incoming_call), LinphoneReasonNone, int, "%i");
				BC_ASSERT_EQUAL(linphone_error_info_get_protocol_code(linphone_call_get_error_info(incoming_call)), 0,
				                int, "%i");
				break;
		}
	}

end:
	bctbx_free(first_ufrag);
	bctbx_free(first_pwd);
	bctbx_free(first_candidates);
	bctbx_free(moved_ufrag);
	bctbx_free(moved_pwd);
	bctbx_free(moved_candidates);
	if (incoming_call) linphone_call_unref(incoming_call);
	linphone_call_unref(outgoing_call);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void recovered_call_on_network_switch_in_early_state_3_no_media_before_answer(void) {
	const MovedRingingCallConfig config = {1, MovedRingingCallAnswered, FALSE, FALSE};
	recovered_call_on_network_switch_in_early_state_moved(&config);
}

static void recovered_call_on_network_switch_in_early_state_3_moved_twice(void) {
	const MovedRingingCallConfig config = {2, MovedRingingCallAnswered, FALSE, FALSE};
	recovered_call_on_network_switch_in_early_state_moved(&config);
}

static void recovered_call_on_network_switch_in_early_state_3_declined(void) {
	const MovedRingingCallConfig config = {1, MovedRingingCallDeclined, FALSE, FALSE};
	recovered_call_on_network_switch_in_early_state_moved(&config);
}

static void recovered_call_on_network_switch_in_early_state_3_cancelled(void) {
	const MovedRingingCallConfig config = {1, MovedRingingCallCancelled, FALSE, FALSE};
	recovered_call_on_network_switch_in_early_state_moved(&config);
}

static void recovered_call_on_network_switch_in_early_state_3_no_media_before_answer_ice(void) {
	const MovedRingingCallConfig config = {1, MovedRingingCallAnswered, TRUE, FALSE};
	recovered_call_on_network_switch_in_early_state_moved(&config);
}

static void recovered_call_on_network_switch_in_early_state_1_no_media_before_answer_new_ice_credentials(void) {
	const MovedRingingCallConfig config = {1, MovedRingingCallAnswered, TRUE, TRUE};
	recovered_call_on_network_switch_in_early_state_moved(&config);
}

static unsigned long long get_audio_rtp_packets(LinphoneCall *call, bool_t sent) {
	MediaStream *ms = linphone_call_get_stream(call, LinphoneStreamTypeAudio);
	const rtp_stats_t *stats =
	    (ms && ms->sessions.rtp_session) ? rtp_session_get_stats(ms->sessions.rtp_session) : NULL;
	if (!stats) return 0;
	return (unsigned long long)(sent ? stats->packet_sent : stats->packet_recv);
}

/* Case where the callee accepted early media, then its network switches and the call is moved: the early media stream
 * keeps running across the move as before (early media was accepted on purpose), then the call is answered. */
static void recovered_call_on_network_switch_in_early_state_3_early_media(void) {
	LinphoneCall *incoming_call = NULL;
	LinphoneCall *outgoing_call;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	unsigned long long pauline_sent, marie_recv;

	linphone_core_set_use_files(marie->lc, TRUE);
	outgoing_call = linphone_core_invite_address(marie->lc, pauline->identity);
	linphone_call_ref(outgoing_call);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;
	incoming_call = linphone_core_get_current_call(pauline->lc);
	if (!BC_ASSERT_PTR_NOT_NULL(incoming_call)) goto end;
	linphone_call_ref(incoming_call);

	linphone_call_accept_early_media(incoming_call);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingEarlyMedia, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingEarlyMedia, 1)))
		goto end;
	BC_ASSERT_EQUAL(_linphone_call_get_nb_audio_starts(incoming_call), 1, unsigned int, "%u");

	if (!BC_ASSERT_TRUE(move_ringing_call_by_callee_network_switch(marie, pauline, incoming_call))) goto end;
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallIncomingReceived, 1, int, "%d");
	BC_ASSERT_PTR_EQUAL(linphone_core_get_current_call(pauline->lc), incoming_call);
	BC_ASSERT_EQUAL(linphone_call_get_state(incoming_call), LinphoneCallIncomingEarlyMedia, int, "%i");
	BC_ASSERT_STRING_EQUAL(linphone_call_log_get_call_id(linphone_call_get_call_log(incoming_call)),
	                       linphone_call_log_get_call_id(linphone_call_get_call_log(outgoing_call)));

	/* The early media keeps flowing from the callee to the caller after the move */
	BC_ASSERT_EQUAL(media_stream_get_state(linphone_call_get_stream(incoming_call, LinphoneStreamTypeAudio)),
	                MSStreamStarted, int, "%i");
	pauline_sent = get_audio_rtp_packets(incoming_call, TRUE);
	marie_recv = get_audio_rtp_packets(outgoing_call, FALSE);
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 2000);
	BC_ASSERT_GREATER_STRICT(get_audio_rtp_packets(incoming_call, TRUE), pauline_sent, unsigned long long, "%llu");
	BC_ASSERT_GREATER_STRICT(get_audio_rtp_packets(outgoing_call, FALSE), marie_recv, unsigned long long, "%llu");
	if (linphone_call_get_state(incoming_call) != LinphoneCallIncomingEarlyMedia) goto end;

	linphone_call_accept(incoming_call);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1)))
		goto end;
	check_callee_rtp_destination(incoming_call, outgoing_call);
	liblinphone_tester_check_rtcp(marie, pauline);
	BC_ASSERT_GREATER_STRICT(get_audio_rtp_packets(incoming_call, FALSE), 0ULL, unsigned long long, "%llu");
	BC_ASSERT_GREATER_STRICT(get_audio_rtp_packets(outgoing_call, FALSE), 0ULL, unsigned long long, "%llu");

	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_EQUAL(linphone_call_log_get_status(linphone_call_get_call_log(incoming_call)), LinphoneCallSuccess, int,
	                "%i");

end:
	if (incoming_call) linphone_call_unref(incoming_call);
	linphone_call_unref(outgoing_call);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

/* This test simulates a socket disconnection (like broken pipe, connection reset by peer etc...) during an incoming
 * call in ringing state, but WITHOUT the network being down/up. This case is unhandled in the library and results in
 * the call being totally lost. Uncomment this test when this is implemented in the library. The issue is tracked by
 * ticket #5802 in bug tracker.
 */
#if 0

static void recovered_call_on_socket_disconnection_in_early_state(void) {
	LinphoneCall *incoming_call;
	LinphoneCoreManager* marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager* pauline = linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	linphone_core_set_user_agent(pauline->lc, "Natted Linphone", NULL);
	linphone_core_set_user_agent(marie->lc, "Natted Linphone", NULL);
	
	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1))) goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1))) goto end;
	
	/*simulate a general socket error*/
	sal_set_recv_error(linphone_core_get_sal(pauline->lc), 0);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneRegistrationProgress, pauline->stat.number_of_LinphoneRegistrationProgress +1));
	/*restart normal behavior*/
	sal_set_recv_error(linphone_core_get_sal(pauline->lc), 1);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneRegistrationOk, pauline->stat.number_of_LinphoneRegistrationOk +1));
	
	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	incoming_call = linphone_core_get_current_call(pauline->lc);
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));
	liblinphone_tester_check_rtcp(marie,pauline);
	end_call(marie,pauline);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

#endif

static void recovered_call_on_network_switch_during_reinvite_1(void) {
	LinphoneCall *incoming_call;
	LinphoneCall *outgoing_call;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_tcp_rc");

	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	incoming_call = linphone_core_get_current_call(pauline->lc);
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

	outgoing_call = linphone_core_get_current_call(marie->lc);
	if (!BC_ASSERT_PTR_NOT_NULL(outgoing_call)) goto end;
	linphone_call_pause(outgoing_call);
	linphone_core_set_network_reachable(marie->lc, FALSE);
	wait_for(marie->lc, pauline->lc, &marie->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(marie->lc, TRUE);
	wait_for(marie->lc, pauline->lc, &marie->stat.number_of_NetworkReachableTrue, 2);

	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPaused, 1));
	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void configure_video_policies_for_network_switch(LinphoneCore *marie, LinphoneCore *pauline) {
	LinphoneVideoActivationPolicy *policy = linphone_factory_create_video_activation_policy(linphone_factory_get());
	linphone_video_activation_policy_set_automatically_accept(policy, FALSE);
	linphone_video_activation_policy_set_automatically_initiate(policy, FALSE);

	linphone_core_enable_video_capture(marie, TRUE);
	linphone_core_enable_video_display(marie, TRUE);
	linphone_core_enable_video_capture(pauline, TRUE);
	linphone_core_enable_video_display(pauline, TRUE);
	linphone_core_set_video_activation_policy(marie, policy);
	linphone_core_set_video_activation_policy(pauline, policy);
	linphone_config_set_int(linphone_core_get_config(pauline), "sip", "defer_update_default", TRUE);
	linphone_video_activation_policy_unref(policy);
}

static void recovered_call_on_network_switch_during_reinvite_2(void) {
	LinphoneCall *incoming_call;
	LinphoneCall *outgoing_call;
	LinphoneCallParams *params;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_tcp_rc");

	configure_video_policies_for_network_switch(marie->lc, pauline->lc);
	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	incoming_call = linphone_core_get_current_call(pauline->lc);
	if (!BC_ASSERT_PTR_NOT_NULL(incoming_call)) goto end;
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

	outgoing_call = linphone_core_get_current_call(marie->lc);
	if (!BC_ASSERT_PTR_NOT_NULL(outgoing_call)) goto end;
	params = linphone_core_create_call_params(marie->lc, outgoing_call);
	linphone_call_params_enable_video(params, TRUE);
	linphone_call_update(outgoing_call, params);
	linphone_call_params_unref(params);
	linphone_core_set_network_reachable(marie->lc, FALSE);
	wait_for(marie->lc, pauline->lc, &marie->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(marie->lc, TRUE);
	wait_for(marie->lc, pauline->lc, &marie->stat.number_of_NetworkReachableTrue, 2);

	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneRegistrationOk, 2));
	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	params = linphone_core_create_call_params(pauline->lc, incoming_call);
	linphone_call_params_enable_video(params, TRUE);
	linphone_call_accept_update(incoming_call, params);
	linphone_call_params_unref(params);

	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void recovered_call_on_network_switch_during_reinvite_3(void) {
	LinphoneCall *incoming_call;
	LinphoneCall *outgoing_call;
	LinphoneCallParams *params;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_tcp_rc");

	configure_video_policies_for_network_switch(marie->lc, pauline->lc);
	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	incoming_call = linphone_core_get_current_call(pauline->lc);
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

	outgoing_call = linphone_core_get_current_call(marie->lc);
	params = linphone_core_create_call_params(marie->lc, outgoing_call);
	linphone_call_params_enable_video(params, TRUE);
	linphone_call_update(outgoing_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));

	linphone_core_set_network_reachable(pauline->lc, FALSE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(pauline->lc, TRUE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableTrue, 2);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneRegistrationOk, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdatedByRemote, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));

	params = linphone_core_create_call_params(marie->lc, outgoing_call);
	linphone_call_params_enable_video(params, TRUE);
	linphone_call_update(outgoing_call, params);
	linphone_call_params_unref(params);
	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	params = linphone_core_create_call_params(pauline->lc, incoming_call);
	linphone_call_params_enable_video(params, TRUE);
	linphone_call_accept_update(incoming_call, params);
	linphone_call_params_unref(params);

	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void recovered_call_on_network_switch_during_reinvite_4(void) {
	LinphoneCall *incoming_call;
	LinphoneCall *outgoing_call;
	LinphoneCallParams *params;
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_tcp_rc");

	configure_video_policies_for_network_switch(marie->lc, pauline->lc);
	linphone_core_invite_address(marie->lc, pauline->identity);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1)))
		goto end;

	incoming_call = linphone_core_get_current_call(pauline->lc);
	linphone_call_accept(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1));

	outgoing_call = linphone_core_get_current_call(marie->lc);
	params = linphone_core_create_call_params(marie->lc, outgoing_call);
	linphone_call_params_enable_video(params, TRUE);
	linphone_call_update(outgoing_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));

	params = linphone_core_create_call_params(pauline->lc, incoming_call);
	linphone_call_params_enable_video(params, TRUE);
	linphone_call_accept_update(incoming_call, params);
	linphone_call_params_unref(params);
	linphone_core_set_network_reachable(pauline->lc, FALSE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableFalse, 1);
	linphone_core_set_network_reachable(pauline->lc, TRUE);
	wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_NetworkReachableTrue, 2);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneRegistrationOk, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));

	wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
	linphone_call_terminate(incoming_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void recovered_call_on_network_switch_in_early_media_base(bool_t callerLosesNetwork) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_tcp_rc");
	bctbx_list_t *lcs = NULL;
	LinphoneCall *marie_call;
	LinphoneCallLog *marie_call_log;
	uint64_t connected_time = 0;
	uint64_t ended_time = 0;

	lcs = bctbx_list_append(lcs, marie->lc);
	lcs = bctbx_list_append(lcs, pauline->lc);

	/* Marie calls Pauline, and after the call has rung, transitions to an early-media session */
	marie_call = linphone_core_invite_address(marie->lc, pauline->identity);
	marie_call_log = linphone_call_get_call_log(marie_call);
	BC_ASSERT_TRUE(wait_for_list(lcs, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1, 3000));
	BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1, 1000));

	if (linphone_core_is_incoming_invite_pending(pauline->lc)) {
		/* Send a 183 to initiate the early media */
		linphone_call_accept_early_media(linphone_core_get_current_call(pauline->lc));
		BC_ASSERT_TRUE(wait_for_list(lcs, &pauline->stat.number_of_LinphoneCallIncomingEarlyMedia, 1, 2000));
		BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallOutgoingEarlyMedia, 1, 2000));
		BC_ASSERT_TRUE(linphone_call_get_all_muted(marie_call));

		liblinphone_tester_check_rtcp(marie, pauline);

		if (callerLosesNetwork) {
			/* Disconnect Marie's network and then reconnect it */
			linphone_core_set_network_reachable(marie->lc, FALSE);
			BC_ASSERT_EQUAL(marie->stat.number_of_NetworkReachableFalse, 1, int, "%d");
			linphone_core_set_network_reachable(marie->lc, TRUE);
			BC_ASSERT_EQUAL(marie->stat.number_of_NetworkReachableTrue, 2, int, "%d");
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneRegistrationOk, 2));
		} else {
			/* Disconnect Pauline's network and then reconnect it */
			linphone_core_set_network_reachable(pauline->lc, FALSE);
			BC_ASSERT_EQUAL(pauline->stat.number_of_NetworkReachableFalse, 1, int, "%d");
			linphone_core_set_network_reachable(pauline->lc, TRUE);
			BC_ASSERT_EQUAL(pauline->stat.number_of_NetworkReachableTrue, 2, int, "%d");
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneRegistrationOk, 2));
		}

		wait_for_until(marie->lc, pauline->lc, NULL, 1, 2000);
		liblinphone_tester_check_rtcp(marie, pauline);

		if (linphone_core_get_current_call(pauline->lc) &&
		    (linphone_call_get_state(linphone_core_get_current_call(pauline->lc)) == LinphoneCallIncomingEarlyMedia)) {
			linphone_call_accept(linphone_core_get_current_call(pauline->lc));
			BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallConnected, 1, 1000));
			connected_time = ms_get_cur_time_ms();
			BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallStreamsRunning, 1, 1000));
			BC_ASSERT_PTR_EQUAL(marie_call, linphone_core_get_current_call(marie->lc));
			BC_ASSERT_FALSE(linphone_call_get_all_muted(marie_call));

			liblinphone_tester_check_rtcp(marie, pauline);
			wait_for_list(lcs, 0, 1, 2000); /* Just to have a call duration != 0 */

			end_call(pauline, marie);
			ended_time = ms_get_cur_time_ms();
			BC_ASSERT_LOWER(labs((long)((linphone_call_log_get_duration(marie_call_log) * 1000) -
			                            (int64_t)(ended_time - connected_time))),
			                1500, long, "%ld");
		}
	}

	bctbx_list_free(lcs);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void recovered_call_on_network_switch_in_early_media_1(void) {
	recovered_call_on_network_switch_in_early_media_base(TRUE);
}

static void recovered_call_on_network_switch_in_early_media_2(void) {
	recovered_call_on_network_switch_in_early_media_base(FALSE);
}

typedef struct _CallConfig {
	bool_t use_ice;
	bool_t with_socket_refresh;
	bool_t enable_rtt;
	bool_t caller_pause;
	bool_t callee_pause;
	bool_t forced_relay;
	enum { None, IPv6toIPv4, IPv4toIPv6 } ip_family_change;
} CallConfig;

static void _call_with_network_switch(const CallConfig *config) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_tls_rc");
	LinphoneCoreManager *pauline = linphone_core_manager_new("pauline_rc");
	LinphoneCallParams *pauline_params = NULL;
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	bctbx_list_t *lcs = NULL;
	bool_t call_ok;

	lcs = bctbx_list_append(lcs, marie->lc);
	lcs = bctbx_list_append(lcs, pauline->lc);

	if (config->ip_family_change != None &&
	    (!liblinphone_tester_ipv6_available() || !liblinphone_tester_ipv4_available())) {
		bctbx_warning("Test skipped, both IP families are required");
		goto end;
	}
	if (config->ip_family_change == IPv4toIPv6) {
		linphone_core_enable_ipv6(marie->lc, FALSE);
		BC_ASSERT_TRUE(
		    wait_for_list(lcs, &marie->stat.number_of_LinphoneRegistrationOk, 2, liblinphone_tester_sip_timeout));
	}

	if (config->use_ice) {
		linphone_core_set_firewall_policy(marie->lc, LinphonePolicyUseIce);
		linphone_core_set_firewall_policy(pauline->lc, LinphonePolicyUseIce);
		linphone_core_manager_wait_for_stun_resolution(marie);
		linphone_core_manager_wait_for_stun_resolution(pauline);
	}
	if (config->with_socket_refresh) {
		linphone_config_set_int(linphone_core_get_config(marie->lc), "net", "recreate_sockets_when_network_is_up", 1);
		linphone_config_set_int(linphone_core_get_config(pauline->lc), "net", "recreate_sockets_when_network_is_up", 1);
	}
	if (config->enable_rtt) {
		pauline_params = linphone_core_create_call_params(pauline->lc, NULL);
		linphone_call_params_enable_realtime_text(pauline_params, TRUE);
	}

	if (config->forced_relay) {
		linphone_core_set_user_agent(pauline->lc, "Natted Linphone", NULL);
		linphone_core_set_user_agent(marie->lc, "Natted Linphone", NULL);
		linphone_core_enable_forced_ice_relay(marie->lc, TRUE);
		linphone_core_enable_forced_ice_relay(pauline->lc, TRUE);
	}

	BC_ASSERT_TRUE((call_ok = call_with_params(pauline, marie, pauline_params, NULL)));
	if (!call_ok) goto end;

	wait_for_until(marie->lc, pauline->lc, NULL, 0, 2000);
	if (config->use_ice) {
		/*wait for ICE reINVITE to complete*/
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
		if (config->forced_relay) {
			BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateRelayConnection));
		} else {
			BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateHostConnection));
		}
	}

	if (config->caller_pause) {
		pauline_call = linphone_core_get_current_call(pauline->lc);
		if (!BC_ASSERT_PTR_NOT_NULL(pauline_call)) goto end;
		linphone_call_pause(pauline_call);
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPausedByRemote, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPaused, 1));
		wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);
	} else if (config->callee_pause) {
		marie_call = linphone_core_get_current_call(marie->lc);
		if (!BC_ASSERT_PTR_NOT_NULL(marie_call)) goto end;
		linphone_call_pause(marie_call);
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPausedByRemote, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPaused, 1));
		wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);
	}

	/*marie looses the network and reconnects*/
	linphone_core_set_network_reachable(marie->lc, FALSE);

	if (config->ip_family_change == IPv4toIPv6) {
		linphone_core_enable_ipv6(marie->lc, TRUE);
	} else if (config->ip_family_change == IPv6toIPv4) {
		linphone_core_enable_ipv6(marie->lc, FALSE);
	}
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);

	/*marie will reconnect and register*/
	linphone_core_set_network_reachable(marie->lc, TRUE);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneRegistrationOk, 2));

	if (config->use_ice) {
		if (config->caller_pause) {
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPausedByRemote, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPaused, 2));

			/* There should be a ICE reINVITE: */
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPausedByRemote, 3));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPaused, 3));

			linphone_call_resume(pauline_call);
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		} else if (config->callee_pause) {
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPausing, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPausedByRemote, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPaused, 2));
			/* There should be a ICE reINVITE: */
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPausing, 3));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPausedByRemote, 3));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPaused, 3));

			linphone_call_resume(marie_call);
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		} else {
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 3));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 3));
			/*now comes the ICE reINVITE*/
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 4));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 4));
		}
	} else {
		if (config->caller_pause) {
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPausedByRemote, 2));
			linphone_call_resume(pauline_call);
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		} else if (config->callee_pause) {
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPausedByRemote, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPaused, 2));
			linphone_call_resume(marie_call);
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
		} else {
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
		}
	}

	/*check that media is back*/
	check_media_direction(marie, linphone_core_get_current_call(marie->lc), lcs, LinphoneMediaDirectionSendRecv,
	                      LinphoneMediaDirectionInvalid);
	liblinphone_tester_check_rtcp(pauline, marie);
	if (config->use_ice) {
		if (config->forced_relay) {
			BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateRelayConnection));
		} else {
			BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateHostConnection));
		}
	}

	/*pauline shall be able to end the call without problem now*/
	end_call(pauline, marie);
end:
	if (pauline_params) {
		linphone_call_params_unref(pauline_params);
	}
	bctbx_list_free(lcs);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_network_switch(void) {
	CallConfig cfg = {0};
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_ipv6_to_ipv4(void) {
	CallConfig cfg = {0};
	cfg.ip_family_change = IPv6toIPv4;
	/*
	 * FIXME: Flexisip 2.4 MediaRelay fails to propose an IPv4 address to the client that switched to IPv4.
	 * Fortunately, this may work because the RTP socket was originally created with IPv6, thus accepts
	 * an IPv6 destination.
	 * However, this does not work under the livebox network.
	 */
	cfg.forced_relay = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_ipv4_to_ipv6(void) {
	CallConfig cfg = {0};
	cfg.ip_family_change = IPv4toIPv6;
	/*
	 * FIXME: Flexisip 2.4 MediaRelay fails to propose an IPv6 address to the client that switched to IPv6.
	 */
	cfg.forced_relay = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_in_paused_state(void) {
	CallConfig cfg = {0};
	cfg.callee_pause = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_in_paused_state_and_ice(void) {
	CallConfig cfg = {0};
	cfg.callee_pause = TRUE;
	cfg.use_ice = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_in_paused_by_remote_state_and_ice(void) {
	CallConfig cfg = {0};
	cfg.caller_pause = TRUE;
	cfg.use_ice = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_in_paused_by_remote_state(void) {
	CallConfig cfg = {0};
	cfg.caller_pause = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_and_ice(void) {
	CallConfig cfg = {0};
	cfg.use_ice = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_and_ice_and_relay(void) {
	CallConfig cfg = {0};
	cfg.use_ice = TRUE;
	cfg.forced_relay = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_ice_and_rtt(void) {
	CallConfig cfg = {0};
	cfg.use_ice = TRUE;
	cfg.enable_rtt = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_and_socket_refresh(void) {
	CallConfig cfg = {0};
	cfg.use_ice = TRUE;
	cfg.with_socket_refresh = TRUE;
	_call_with_network_switch(&cfg);
}

static void call_with_network_switch_no_recovery(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCallParams *pauline_params = NULL;
	bctbx_list_t *lcs = NULL;
	bool_t call_ok;

	lcs = bctbx_list_append(lcs, marie->lc);
	lcs = bctbx_list_append(lcs, pauline->lc);

	linphone_core_set_nortp_timeout(marie->lc, 50000);

	BC_ASSERT_TRUE((call_ok = call_with_params(pauline, marie, pauline_params, NULL)));
	if (!call_ok) goto end;

	wait_for_until(marie->lc, pauline->lc, NULL, 0, 2000);

	/*marie looses the network and reconnects*/
	linphone_core_set_network_reachable(marie->lc, FALSE);
	/*but meanwhile pauline terminates the call.*/
	linphone_call_terminate(linphone_core_get_current_call(pauline->lc));
	/*
	 * We have to wait 32 seconds so that the BYE transaction is terminated, and dialog removed.
	 * This is the condition to receive a 481 when marie sends the reINVITE.*/
	wait_for_list(lcs, NULL, 0, 32500);

	/*marie will reconnect, register, and send an automatic reINVITE to try to repair the call*/
	linphone_core_set_network_reachable(marie->lc, TRUE);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneRegistrationOk, 2));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
	/*This reINVITE should of course fail, so marie's call should be terminated.*/
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallEnd, 1));

end:
	if (pauline_params) {
		linphone_call_params_unref(pauline_params);
	}
	bctbx_list_free(lcs);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_sip_and_rtp_independant_switches(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	bctbx_list_t *lcs = NULL;
	bool_t call_ok;
	bool_t use_ice = TRUE;
	bool_t with_socket_refresh = TRUE;

	lcs = bctbx_list_append(lcs, marie->lc);
	lcs = bctbx_list_append(lcs, pauline->lc);

	if (use_ice) {
		linphone_core_set_firewall_policy(marie->lc, LinphonePolicyUseIce);
		linphone_core_set_firewall_policy(pauline->lc, LinphonePolicyUseIce);
	}
	if (with_socket_refresh) {
		linphone_config_set_int(linphone_core_get_config(marie->lc), "net", "recreate_sockets_when_network_is_up", 1);
		linphone_config_set_int(linphone_core_get_config(pauline->lc), "net", "recreate_sockets_when_network_is_up", 1);
	}

	linphone_core_set_media_network_reachable(marie->lc, TRUE);

	BC_ASSERT_TRUE((call_ok = call(pauline, marie)));
	if (!call_ok) goto end;

	wait_for_until(marie->lc, pauline->lc, NULL, 0, 2000);
	if (use_ice) {
		/*wait for ICE reINVITE to complete*/
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
		BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateHostConnection));
	}
	/*marie looses the SIP network and reconnects*/
	linphone_core_set_sip_network_reachable(marie->lc, FALSE);
	linphone_core_set_media_network_reachable(marie->lc, FALSE);
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);

	/*marie will reconnect and register*/
	linphone_core_set_sip_network_reachable(marie->lc, TRUE);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneRegistrationOk, 2));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 5000);
	/*at this stage, no reINVITE is expected to be send*/
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, 0, int, "%i");

	/*now we notify the a reconnection of media network*/
	linphone_core_set_media_network_reachable(marie->lc, TRUE);

	if (use_ice) {
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 3));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 3));
		/*now comes the ICE reINVITE*/
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 4));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 4));
	} else {
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
	}

	/*check that media is back*/
	check_media_direction(marie, linphone_core_get_current_call(marie->lc), lcs, LinphoneMediaDirectionSendRecv,
	                      LinphoneMediaDirectionInvalid);
	liblinphone_tester_check_rtcp(pauline, marie);
	if (use_ice) BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateHostConnection));

	/*pauline shall be able to end the call without problem now*/
	end_call(pauline, marie);
end:
	bctbx_list_free(lcs);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static test_t call_recovery_tests[] = {
    TEST_NO_TAG("Call with network switch", call_with_network_switch),
    TEST_ONE_TAG("Call with network switch ipv6 to ipv4", call_with_network_switch_ipv6_to_ipv4, "skip"),
    TEST_NO_TAG("Call with network switch ipv4 to ipv6", call_with_network_switch_ipv4_to_ipv6),
    TEST_NO_TAG("Call with network switch and no recovery possible", call_with_network_switch_no_recovery),
    TEST_ONE_TAG("Recovered call on network switch in early state 1",
                 recovered_call_on_network_switch_in_early_state_1,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 1 with no database",
                 recovered_call_on_network_switch_in_early_state_1_no_database,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state without replaces support",
                 recovered_call_on_network_switch_in_early_state_without_replaces_support,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network family switch in early state 1",
                 recovered_call_on_network_family_switch_in_early_state,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 1 (udp caller)",
                 recovered_call_on_network_switch_in_early_state_1_udp,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 1 (multi account)",
                 recovered_call_on_network_switch_in_early_state_1_multi_account,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 2",
                 recovered_call_on_network_switch_in_early_state_2,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 3",
                 recovered_call_on_network_switch_in_early_state_3,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 3, no media before answer",
                 recovered_call_on_network_switch_in_early_state_3_no_media_before_answer,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 3, moved twice",
                 recovered_call_on_network_switch_in_early_state_3_moved_twice,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 3, declined",
                 recovered_call_on_network_switch_in_early_state_3_declined,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 3, cancelled",
                 recovered_call_on_network_switch_in_early_state_3_cancelled,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 3, early media",
                 recovered_call_on_network_switch_in_early_state_3_early_media,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 3, no media before answer, ICE",
                 recovered_call_on_network_switch_in_early_state_3_no_media_before_answer_ice,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 1, no media before answer, new ICE credentials",
                 recovered_call_on_network_switch_in_early_state_1_no_media_before_answer_new_ice_credentials,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early state 4",
                 recovered_call_on_network_switch_in_early_state_4,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in very early state",
                 recovered_call_on_network_switch_in_very_early_state,
                 "CallRecovery"),
#if 0 // enable this test when library has support for it
	TEST_ONE_TAG("Recovered call on socket disconnection in early state", recovered_call_on_socket_disconnection_in_early_state, "CallRecovery"),
#endif
    TEST_ONE_TAG("Recovered call on network switch during re-invite 1",
                 recovered_call_on_network_switch_during_reinvite_1,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch during re-invite 2",
                 recovered_call_on_network_switch_during_reinvite_2,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch during re-invite 3",
                 recovered_call_on_network_switch_during_reinvite_3,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch during re-invite 4",
                 recovered_call_on_network_switch_during_reinvite_4,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early media 1",
                 recovered_call_on_network_switch_in_early_media_1,
                 "CallRecovery"),
    TEST_ONE_TAG("Recovered call on network switch in early media 2",
                 recovered_call_on_network_switch_in_early_media_2,
                 "CallRecovery"),
    TEST_ONE_TAG("Call with network switch in paused state", call_with_network_switch_in_paused_state, "CallRecovery"),
    TEST_ONE_TAG("Call with network switch in paused state, ICE enabled",
                 call_with_network_switch_in_paused_state_and_ice,
                 "ICE"),
    TEST_ONE_TAG("Call with network switch in paused by remote state, ICE enabled",
                 call_with_network_switch_in_paused_by_remote_state_and_ice,
                 "ICE"),
    TEST_ONE_TAG("Call with network switch in paused by remote state",
                 call_with_network_switch_in_paused_by_remote_state,
                 "CallRecovery"),
    TEST_ONE_TAG("Call with network switch and ICE", call_with_network_switch_and_ice, "ICE"),
    TEST_ONE_TAG("Call with network switch and ICE with relay", call_with_network_switch_and_ice_and_relay, "ICE"),
    TEST_ONE_TAG("Call with network switch, ICE and RTT", call_with_network_switch_ice_and_rtt, "ICE"),
    TEST_NO_TAG("Call with network switch with socket refresh", call_with_network_switch_and_socket_refresh),
    TEST_NO_TAG("Call with SIP and RTP independant switches", call_with_sip_and_rtp_independant_switches)};

test_suite_t call_recovery_test_suite = {"Call recovery",
                                         NULL,
                                         NULL,
                                         liblinphone_tester_before_each,
                                         liblinphone_tester_after_each,
                                         sizeof(call_recovery_tests) / sizeof(call_recovery_tests[0]),
                                         call_recovery_tests,
                                         0};
