/*
 * Copyright (c) 2010-2026 Belledonne Communications SARL.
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

#include "bctoolbox/defs.h"

#include "belle-sip/sipstack.h"

#include "mediastreamer2/msutils.h"

#include "c-wrapper/c-wrapper.h"
#include "liblinphone_tester.h"
#include "linphone/api/c-account-params.h"
#include "linphone/api/c-account.h"
#include "linphone/api/c-call-log.h"
#include "linphone/api/c-nat-policy.h"
#include "linphone/core.h"
#include "linphone/lpconfig.h"
#include "sal/sal.h"
#include "sal/sal_media_description.h"
#include "sal/sal_stream_description.h"
#include "shared_tester_functions.h"
#include "tester_utils.h"

static void call_with_ice_in_ipv4_with_v6_enabled(void) {
	LinphoneCoreManager *marie;
	LinphoneCoreManager *pauline;

	if (liblinphone_tester_ipv4_available() && liblinphone_tester_ipv6_available()) {
		marie = linphone_core_manager_new("marie_v4proxy_rc");
		pauline = linphone_core_manager_new("pauline_v4proxy_rc");

		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, FALSE);
		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, TRUE);
		linphone_core_manager_destroy(marie);
		linphone_core_manager_destroy(pauline);
	} else ms_warning("Test skipped, need both ipv6 and v4 available");
}

static void call_with_ice_ipv4_to_ipv6(void) {
	LinphoneCoreManager *marie;
	LinphoneCoreManager *pauline;

	if (liblinphone_tester_ipv4_available() && liblinphone_tester_ipv6_available()) {
		marie = linphone_core_manager_new("marie_v4proxy_rc");
		pauline = linphone_core_manager_new("pauline_tcp_rc");

		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, FALSE);
		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, TRUE);
		linphone_core_manager_destroy(marie);
		linphone_core_manager_destroy(pauline);
	} else ms_warning("Test skipped, need both ipv6 and v4 available");
}

static void call_with_ice_ipv6_to_ipv4(void) {
	LinphoneCoreManager *marie;
	LinphoneCoreManager *pauline;

	if (liblinphone_tester_ipv4_available() && liblinphone_tester_ipv6_available()) {
		marie = linphone_core_manager_new("marie_rc");
		pauline = linphone_core_manager_new("pauline_v4proxy_rc");

		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, FALSE);
		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, TRUE);
		linphone_core_manager_destroy(marie);
		linphone_core_manager_destroy(pauline);
	} else ms_warning("Test skipped, need both ipv6 and v4 available");
}

static void call_with_ice_ipv6_to_ipv6(void) {
	LinphoneCoreManager *marie;
	LinphoneCoreManager *pauline;

	if (liblinphone_tester_ipv4_available() && liblinphone_tester_ipv6_available()) {
		marie = linphone_core_manager_new("marie_rc");
		pauline = linphone_core_manager_new("pauline_tcp_rc");

		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, FALSE);
		_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, TRUE, TRUE);
		linphone_core_manager_destroy(marie);
		linphone_core_manager_destroy(pauline);
	} else ms_warning("Test skipped, need both ipv6 and v4 available");
}

static void _early_media_call_with_ice(bool_t callee_has_ice) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_early_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCall *marie_call, *pauline_call;
	LinphoneCallStats *stats1, *stats2;
	bctbx_list_t *lcs = NULL;

	lcs = bctbx_list_append(lcs, marie->lc);
	lcs = bctbx_list_append(lcs, pauline->lc);

	enable_stun_in_mgr(pauline, TRUE, TRUE, TRUE, TRUE);

	if (callee_has_ice) {
		enable_stun_in_mgr(marie, TRUE, TRUE, TRUE, FALSE);
	}

	pauline_call = linphone_core_invite_address(pauline->lc, marie->identity);

	BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallIncomingReceived, 1, 10000));
	BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallIncomingEarlyMedia, 1, 10000));
	BC_ASSERT_TRUE(wait_for_list(lcs, &pauline->stat.number_of_LinphoneCallOutgoingEarlyMedia, 1, 10000));
	BC_ASSERT_TRUE(linphone_call_get_all_muted(pauline_call));

	marie_call = linphone_core_get_current_call(marie->lc);

	if (!BC_ASSERT_PTR_NOT_NULL(marie_call)) goto end;
	check_media_direction(marie, marie_call, lcs, LinphoneMediaDirectionSendRecv, LinphoneMediaDirectionInvalid);

	wait_for_until(pauline->lc, marie->lc, NULL, 0, 3000);
	marie_call = linphone_core_get_current_call(marie->lc);
	if (!BC_ASSERT_PTR_NOT_NULL(marie_call))
		goto end; // Second test to ensire that marie is not lost in previous iterations
	if (callee_has_ice) {
		stats1 = linphone_call_get_audio_stats(marie_call);
		stats2 = linphone_call_get_audio_stats(pauline_call);

		BC_ASSERT_TRUE(linphone_call_stats_get_ice_state(stats1) == LinphoneIceStateHostConnection);
		BC_ASSERT_TRUE(linphone_call_stats_get_ice_state(stats2) == LinphoneIceStateHostConnection);

		linphone_call_stats_unref(stats1);
		linphone_call_stats_unref(stats2);
	}

	linphone_call_accept(marie_call);
	BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallConnected, 1, 10000));
	BC_ASSERT_TRUE(wait_for_list(lcs, &pauline->stat.number_of_LinphoneCallConnected, 1, 3000));
	BC_ASSERT_TRUE(wait_for_list(lcs, &marie->stat.number_of_LinphoneCallStreamsRunning, 1, 3000));
	BC_ASSERT_TRUE(wait_for_list(lcs, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1, 3000));
	BC_ASSERT_FALSE(linphone_call_get_all_muted(pauline_call));

	end_call(marie, pauline);
end:
	bctbx_list_free(lcs);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void early_media_call_with_ice(void) {
	/*in this test, pauline has ICE activated, marie not, but marie proposes early media.
	 * We want to check that ICE processing is not disturbing early media,
	 * ICE shall not deactivate itself automatically.*/
	_early_media_call_with_ice(FALSE);
}

static void early_media_call_with_ice_2(void) {
	/*in this test, both pauline and marie do ICE, and marie requests early media.
	 Ice shall complete during the early media phase. No reINVITE can be sent.*/
	_early_media_call_with_ice(TRUE);
}

static void audio_call_with_ice_no_matching_audio_codecs(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCall *out_call;
	const bctbx_list_t *logs;
	LinphoneCallLog *cl;

	linphone_core_enable_payload_type(marie->lc, linphone_core_find_payload_type(marie->lc, "PCMU", 8000, 1),
	                                  FALSE); /* Disable PCMU */
	linphone_core_enable_payload_type(marie->lc, linphone_core_find_payload_type(marie->lc, "PCMA", 8000, 1),
	                                  TRUE); /* Enable PCMA */

	enable_stun_in_mgr(marie, TRUE, TRUE, TRUE, FALSE);
	enable_stun_in_mgr(pauline, TRUE, TRUE, FALSE, FALSE);

	out_call = linphone_core_invite_address(marie->lc, pauline->identity);
	linphone_call_ref(out_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingInit, 1));

	/* flexisip will retain the 488 until the "urgent reply" timeout arrives. */
	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallError, 1, 6000));
	BC_ASSERT_EQUAL(linphone_call_get_reason(out_call), LinphoneReasonNotAcceptable, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallIncomingReceived, 0, int, "%d");

	logs = linphone_core_get_call_logs(pauline->lc);

	BC_ASSERT_PTR_NOT_NULL(logs);
	if (logs) {
		const LinphoneErrorInfo *ei;
		cl = (LinphoneCallLog *)logs->data;
		BC_ASSERT_EQUAL(linphone_call_log_get_status(cl), LinphoneCallEarlyAborted, int, "%d");
		BC_ASSERT_TRUE(linphone_call_log_get_start_date(cl) != 0);
		ei = linphone_call_log_get_error_info(cl);
		BC_ASSERT_PTR_NOT_NULL(ei);
		if (ei) {
			BC_ASSERT_EQUAL(linphone_error_info_get_reason(ei), LinphoneReasonNotAcceptable, int, "%d");
		}
	}

	linphone_call_unref(out_call);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void dtls_srtp_ice_call(void) {
	call_base(LinphoneMediaEncryptionDTLS, FALSE, FALSE, LinphonePolicyUseIce, FALSE);
}

static void srtp_ice_call(void) {
	call_base(LinphoneMediaEncryptionSRTP, FALSE, FALSE, LinphonePolicyUseIce, FALSE);
}

static void zrtp_ice_call_with_relay(void) {
	call_base(LinphoneMediaEncryptionZRTP, FALSE, TRUE, LinphonePolicyUseIce, FALSE);
}

static void dtls_ice_call_with_relay(void) {
	call_base(LinphoneMediaEncryptionDTLS, FALSE, TRUE, LinphonePolicyUseIce, FALSE);
}

static void zrtp_ice_call(void) {
	call_base(LinphoneMediaEncryptionZRTP, FALSE, FALSE, LinphonePolicyUseIce, FALSE);
}

static void call_with_ice_and_rtcp_mux(void) {
	_call_with_rtcp_mux(TRUE, TRUE, TRUE, TRUE);
}

static void call_with_ice_and_rtcp_mux_without_reinvite(void) {
	_call_with_rtcp_mux(TRUE, TRUE, TRUE, FALSE);
}

static void call_with_ice_and_rtcp_mux_not_accepted(void) {
	_call_with_rtcp_mux(TRUE, FALSE, TRUE, TRUE);
}

static bool_t is_matching_a_local_address(const std::string &ip, const bctbx_list_t *addresses) {
	if (ip.empty()) return FALSE;
	for (; addresses != NULL; addresses = addresses->next) {
		if (ip.compare((const char *)addresses->data) == 0) return TRUE;
	}
	return FALSE;
}

static bool assert_ice_candidate_presence(const LinphonePrivate::SalMediaDescription *md,
                                          const std::string &type,
                                          const std::string &addr) {
	const auto &stOpt = md->getStreamAtIdx(0);
	if (stOpt.has_value()) {
		const LinphonePrivate::SalStreamDescription &st = **stOpt;
		for (const auto &candidate : st.getIceCandidates()) {
			if (candidate.addr == addr && candidate.type == type) return true;
		}
	}
	return false;
}

/*
 * this test setups hardcoded non working server-reflexive address, to simulate what would happen in a server that is
 * behind a nat.
 */
static void call_with_configured_sflrx_addresses(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCall *pauline_call, *marie_call;
	const char *mariev4 = "5.135.31.160";
	const char *mariev6 = "2001:41d0:303:3aee::1";
	const char *paulinev4 = "5.135.31.161";
	const char *paulinev6 = "2001:41d0:303:3aee::2";

	LinphoneNatPolicy *pol = linphone_core_create_nat_policy(marie->lc);
	linphone_nat_policy_enable_ice(pol, TRUE);
	linphone_nat_policy_set_nat_v4_address(pol, mariev4);
	linphone_nat_policy_set_nat_v6_address(pol, mariev6);
	linphone_core_set_nat_policy(marie->lc, pol);
	linphone_nat_policy_unref(pol);

	pol = linphone_core_create_nat_policy(pauline->lc);
	linphone_nat_policy_enable_ice(pol, TRUE);
	linphone_nat_policy_set_nat_v4_address(pol, paulinev4);
	linphone_nat_policy_set_nat_v6_address(pol, paulinev6);
	linphone_core_set_nat_policy(pauline->lc, pol);
	linphone_nat_policy_unref(pol);

	marie_call = linphone_core_invite_address(marie->lc, pauline->identity);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1));
	pauline_call = linphone_core_get_current_call(pauline->lc);

	if (marie_call && pauline_call) {
		linphone_call_accept(pauline_call);
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
		/*check immmediately that the offer and answer have expected sflrx candidates.*/
		BC_ASSERT_TRUE(assert_ice_candidate_presence(_linphone_call_get_remote_desc(pauline_call), "srflx", mariev4));
		BC_ASSERT_TRUE(assert_ice_candidate_presence(_linphone_call_get_remote_desc(marie_call), "srflx", paulinev4));
		if (liblinphone_tester_ipv6_available()) {
			BC_ASSERT_TRUE(
			    assert_ice_candidate_presence(_linphone_call_get_remote_desc(pauline_call), "srflx", mariev6));
			BC_ASSERT_TRUE(
			    assert_ice_candidate_presence(_linphone_call_get_remote_desc(marie_call), "srflx", paulinev6));
		}

		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
		check_ice(marie, pauline, LinphoneIceStateHostConnection);
	}
	end_call(marie, pauline);

	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

/*
 * this test checks that default candidates are correct (c= line shall be set to the ICE default candidate).
 */
static void _call_with_ice_with_default_candidate(bool_t dont_default_to_stun_candidates, bool_t with_ipv6_prefered) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCall *pauline_call, *marie_call;

	linphone_config_set_int(linphone_core_get_config(marie->lc), "net", "dont_default_to_stun_candidates",
	                        (int)dont_default_to_stun_candidates);
	linphone_config_set_int(linphone_core_get_config(marie->lc), "rtp", "prefer_ipv6", (int)with_ipv6_prefered);

	enable_stun_in_mgr(marie, TRUE, TRUE, TRUE, FALSE);
	enable_stun_in_mgr(pauline, TRUE, TRUE, TRUE, FALSE);

	marie_call = linphone_core_invite_address(marie->lc, pauline->identity);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1));
	pauline_call = linphone_core_get_current_call(pauline->lc);

	if (marie_call && pauline_call) {
		linphone_call_accept(pauline_call);
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
		/*check immmediately that the offer has a c line with the expected family.*/
		if (dont_default_to_stun_candidates) {
			/* the address in the c line shall be of requested type */
			if (with_ipv6_prefered && liblinphone_tester_ipv6_available()) {
				BC_ASSERT_TRUE(_linphone_call_get_local_desc(linphone_core_get_current_call(marie->lc))
				                   ->getConnectionAddress()
				                   .find(':') != std::string::npos);
			} else {
				BC_ASSERT_TRUE(_linphone_call_get_local_desc(linphone_core_get_current_call(marie->lc))
				                   ->getConnectionAddress()
				                   .find(':') == std::string::npos);
			}
		} else {
			const auto marieStreamOpt =
			    _linphone_call_get_local_desc(linphone_core_get_current_call(marie->lc))->getStreamAtIdx(0);
			std::string marieConnectionAddress;
			if (marieStreamOpt.has_value()) {
				marieConnectionAddress = (*marieStreamOpt)->getRtpAddress();
			}
			BC_ASSERT_TRUE(marieConnectionAddress.find(':') == std::string::npos);
		}
		liblinphone_tester_check_ice_default_candidates(
		    marie, dont_default_to_stun_candidates ? TesterIceCandidateHost : TesterIceCandidateSflrx, pauline,
		    TesterIceCandidateSflrx);

		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
		check_ice(marie, pauline, LinphoneIceStateHostConnection);
	}
	end_call(marie, pauline);

	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice_with_default_candidate_not_stun(void) {
	_call_with_ice_with_default_candidate(TRUE, TRUE);
}

static void call_with_ice_with_default_candidate_not_stun_ipv4_prefered(void) {
	_call_with_ice_with_default_candidate(TRUE, FALSE);
}

static void call_with_ice_with_default_candidate_relay_or_stun(void) {
	_call_with_ice_with_default_candidate(FALSE, FALSE);
}

static void call_with_ice_without_stun(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");

	linphone_core_set_stun_server(marie->lc, NULL);
	linphone_core_set_stun_server(pauline->lc, NULL);
	_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, FALSE, FALSE);
	_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, FALSE, TRUE);

	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice_without_stun2(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");

	// linphone_core_set_stun_server(marie->lc, NULL);
	linphone_core_set_stun_server(pauline->lc, NULL);
	_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, FALSE, FALSE);
	_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, FALSE, TRUE);

	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice_stun_not_responding(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");

	bctbx_list_t *mgrList = NULL;
	mgrList = bctbx_list_append(mgrList, marie);
	mgrList = bctbx_list_append(mgrList, pauline);

	for (const bctbx_list_t *mgr_it = mgrList; mgr_it != NULL; mgr_it = mgr_it->next) {
		LinphoneCoreManager *mgr = (LinphoneCoreManager *)(bctbx_list_get_data(mgr_it));
		linphone_core_set_stun_server(mgr->lc, NULL);
		const bctbx_list_t *accounts = linphone_core_get_account_list(mgr->lc);
		for (const bctbx_list_t *account_it = accounts; account_it != NULL; account_it = account_it->next) {
			LinphoneAccount *account = (LinphoneAccount *)(bctbx_list_get_data(account_it));
			const LinphoneAccountParams *account_params = linphone_account_get_params(account);
			LinphoneAccountParams *new_account_params = linphone_account_params_clone(account_params);
			linphone_account_params_set_nat_policy(new_account_params, NULL); // Force to use core policy
			linphone_account_set_params(account, new_account_params);
			linphone_account_params_unref(new_account_params);
		}
	}

	const char *stun_server = "belledonne-communications.com:443";

	/*set dummy stun servers*/
	linphone_core_set_stun_server(marie->lc, stun_server);
	linphone_core_set_stun_server(pauline->lc, stun_server);

	/*we expect ICE to continue without stun candidates*/
	_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, FALSE, FALSE);

	/*retry but with nat policy instead of core */
	for (const bctbx_list_t *mgr_it = mgrList; mgr_it != NULL; mgr_it = mgr_it->next) {
		LinphoneCoreManager *mgr = (LinphoneCoreManager *)(bctbx_list_get_data(mgr_it));
		linphone_core_set_stun_server(mgr->lc, NULL);
		linphone_nat_policy_set_stun_server(linphone_core_get_nat_policy(mgr->lc), "belledonne-communications.com:443");
	}

	/*we expect ICE to continue without stun candidates*/
	_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, FALSE, FALSE);
	_call_with_ice_base(marie, pauline, TRUE, TRUE, TRUE, FALSE, TRUE);

	bctbx_list_free(mgrList);

	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void
_call_with_ice(bool_t caller_with_ice, bool_t callee_with_ice, bool_t random_ports, bool_t forced_relay, bool_t ipv6) {
	LinphoneCoreManager *marie = linphone_core_manager_new_with_proxies_check("marie_rc", FALSE);
	LinphoneCoreManager *pauline = linphone_core_manager_new_with_proxies_check(
	    transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc", FALSE);
	if (ipv6) {
		linphone_core_enable_ipv6(marie->lc, TRUE);
		linphone_core_enable_ipv6(pauline->lc, TRUE);
	}
	linphone_core_manager_start(marie, TRUE);
	linphone_core_manager_start(pauline, TRUE);
	_call_with_ice_base(pauline, marie, caller_with_ice, callee_with_ice, random_ports, forced_relay, FALSE);
	_call_with_ice_base(pauline, marie, caller_with_ice, callee_with_ice, random_ports, forced_relay, TRUE);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice(void) {
	_call_with_ice(TRUE, TRUE, FALSE, FALSE, FALSE);
}

static void call_with_ice_ipv6(void) {
	if (liblinphone_tester_ipv6_available()) {
		_call_with_ice(TRUE, TRUE, FALSE, FALSE, TRUE);
	} else {
		ms_warning("Test skipped, no ipv6 available");
	}
}

static void call_with_ice_ufrag_and_password_set_in_sdp_m_line(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new_with_proxies_check("marie_rc", FALSE);
	LinphoneCoreManager *pauline = linphone_core_manager_new_with_proxies_check(
	    transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc", FALSE);
	if (liblinphone_tester_ipv6_available()) {
		linphone_core_enable_ipv6(marie->lc, TRUE);
		linphone_core_enable_ipv6(pauline->lc, TRUE);
	}
	linphone_core_manager_start(marie, TRUE);
	linphone_core_manager_start(pauline, TRUE);
	linphone_config_set_int(linphone_core_get_config(marie->lc), "sip", "ice_password_ufrag_in_media_description", 1);

	_call_with_ice_base(pauline, marie, TRUE, TRUE, TRUE, FALSE, FALSE);
	_call_with_ice_base(pauline, marie, TRUE, TRUE, TRUE, FALSE, TRUE);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice_ufrag_and_password_set_in_sdp_m_line_2(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new_with_proxies_check("marie_rc", FALSE);
	LinphoneCoreManager *pauline = linphone_core_manager_new_with_proxies_check(
	    transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc", FALSE);
	if (liblinphone_tester_ipv6_available()) {
		linphone_core_enable_ipv6(marie->lc, TRUE);
		linphone_core_enable_ipv6(pauline->lc, TRUE);
	}
	linphone_core_manager_start(marie, TRUE);
	linphone_core_manager_start(pauline, TRUE);
	linphone_config_set_int(linphone_core_get_config(pauline->lc), "sip", "ice_password_ufrag_in_media_description", 1);

	_call_with_ice_base(pauline, marie, TRUE, TRUE, TRUE, FALSE, FALSE);
	_call_with_ice_base(pauline, marie, TRUE, TRUE, TRUE, FALSE, TRUE);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice_ufrag_and_password_set_in_sdp_m_line_3(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new_with_proxies_check("marie_rc", FALSE);
	LinphoneCoreManager *pauline = linphone_core_manager_new_with_proxies_check(
	    transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc", FALSE);
	if (liblinphone_tester_ipv6_available()) {
		linphone_core_enable_ipv6(marie->lc, TRUE);
		linphone_core_enable_ipv6(pauline->lc, TRUE);
	}
	linphone_core_manager_start(marie, TRUE);
	linphone_core_manager_start(pauline, TRUE);
	linphone_config_set_int(linphone_core_get_config(pauline->lc), "sip", "ice_password_ufrag_in_media_description", 1);
	linphone_config_set_int(linphone_core_get_config(marie->lc), "sip", "ice_password_ufrag_in_media_description", 1);

	_call_with_ice_base(pauline, marie, TRUE, TRUE, TRUE, FALSE, FALSE);
	_call_with_ice_base(pauline, marie, TRUE, TRUE, TRUE, FALSE, TRUE);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

/*ICE is not expected to work in this case, however this should not crash.
 Updated 08/01/2020: now ICE works also in the case of an INVITE without SDP.
 */
static void call_with_ice_no_sdp(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");

	linphone_core_enable_sdp_200_ack(pauline->lc, TRUE);

	enable_stun_in_mgr(marie, TRUE, TRUE, TRUE, FALSE);
	enable_stun_in_mgr(pauline, TRUE, TRUE, TRUE, FALSE);

	BC_ASSERT_TRUE(call(pauline, marie));

	liblinphone_tester_check_rtcp(marie, pauline);

	end_call(pauline, marie);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice_random_ports(void) {
	_call_with_ice(TRUE, TRUE, TRUE, FALSE, FALSE);
}

static void call_with_ice_forced_relay(void) {
	_call_with_ice(TRUE, TRUE, TRUE, TRUE, FALSE);
}

static void ice_to_not_ice(void) {
	_call_with_ice(TRUE, FALSE, FALSE, FALSE, FALSE);
}

static void not_ice_to_ice(void) {
	_call_with_ice(FALSE, TRUE, FALSE, FALSE, FALSE);
}

static void ice_added_by_reinvite(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCallParams *params;
	LinphoneCall *c;
	LinphoneProxyConfig *cfg;
	bool_t call_ok;

	linphone_config_set_int(linphone_core_get_config(marie->lc), "net", "allow_late_ice", 1);
	linphone_config_set_int(linphone_core_get_config(pauline->lc), "net", "allow_late_ice", 1);

	BC_ASSERT_TRUE((call_ok = call(pauline, marie)));
	if (!call_ok) goto end;
	liblinphone_tester_check_rtcp(marie, pauline);

	/*enable ICE on both ends*/
	enable_stun_in_mgr(marie, TRUE, TRUE, TRUE, TRUE);
	enable_stun_in_mgr(pauline, TRUE, TRUE, TRUE, TRUE);

	c = linphone_core_get_current_call(marie->lc);
	params = linphone_core_create_call_params(marie->lc, c);
	linphone_call_update(c, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));

	/*wait for the ICE reINVITE*/
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 3));
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 3));
	BC_ASSERT_TRUE(check_ice(marie, pauline, LinphoneIceStateHostConnection));

	end_call(pauline, marie);

	/* Opportunistic test: perform a set_network_reachable FALSE/TRUE and call stop() immediately after.
	 * It was crashing because the DNS resolution of stun server wasn't cancelled before the main loop is destroyed.
	 */
	cfg = linphone_core_get_default_proxy_config(pauline->lc);
	linphone_proxy_config_edit(cfg);
	linphone_proxy_config_enable_register(cfg, FALSE);
	linphone_proxy_config_done(cfg);

	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneRegistrationCleared, 1));

	linphone_core_set_network_reachable(pauline->lc, FALSE);
	linphone_core_set_network_reachable(pauline->lc, TRUE);
	linphone_core_stop(pauline->lc);
end:
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_early_media_ice_and_no_sdp_in_200(void) {
	early_media_without_sdp_in_200_base(FALSE, TRUE);
}

static void call_paused_resumed_with_ice(LinphoneMediaEncryption encryption,
                                         bool_t caller_ice,
                                         bool_t callee_ice,
                                         bool_t enable_rtcp_mux) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCall *call_pauline = NULL;
	LinphoneCall *call_marie = NULL;

	bool_t call_ok;

	if (caller_ice) {
		linphone_core_set_firewall_policy(marie->lc, LinphonePolicyUseIce);
	}
	if (callee_ice) {
		linphone_core_set_firewall_policy(pauline->lc, LinphonePolicyUseIce);
	}

	if (linphone_core_media_encryption_supported(marie->lc, encryption)) {
		linphone_core_set_media_encryption(marie->lc, encryption);
		if (encryption == LinphoneMediaEncryptionDTLS) { /* for DTLS we must access certificates or at least have a
			                                                directory to store them */
			char *path = bc_tester_file("certificates-marie");
			linphone_core_set_user_certificates_path(marie->lc, path);
			bc_free(path);
			bctbx_mkdir(linphone_core_get_user_certificates_path(marie->lc));
		}
	}

	if (linphone_core_media_encryption_supported(pauline->lc, encryption)) {
		linphone_core_set_media_encryption(pauline->lc, encryption);
		if (encryption == LinphoneMediaEncryptionDTLS) { /* for DTLS we must access certificates or at least have a
			                                                directory to store them */
			char *path = bc_tester_file("certificates-pauline");
			linphone_core_set_user_certificates_path(pauline->lc, path);
			bc_free(path);
			bctbx_mkdir(linphone_core_get_user_certificates_path(pauline->lc));
		}
	}

	if (enable_rtcp_mux) {
		linphone_config_set_int(linphone_core_get_config(marie->lc), "rtp", "rtcp_mux", 1);
		linphone_config_set_int(linphone_core_get_config(pauline->lc), "rtp", "rtcp_mux", 1);
	}

	BC_ASSERT_TRUE((call_ok = call(marie, pauline)));

	if (!call_ok) goto end;

	call_marie = linphone_core_get_current_call(marie->lc);
	linphone_call_ref(call_marie);
	if (caller_ice) {
		BC_ASSERT_TRUE(check_ice_sdp(call_marie));
	} else {
		BC_ASSERT_FALSE(check_ice_sdp(call_marie));
	}

	call_pauline = linphone_core_get_current_call(pauline->lc);
	linphone_call_ref(call_pauline);

	wait_for_until(pauline->lc, marie->lc, NULL, 5, 3000);

	linphone_call_pause(call_pauline);
	if (caller_ice && callee_ice) {
		BC_ASSERT_TRUE(check_ice_sdp(call_pauline));
	} else {
		BC_ASSERT_FALSE(check_ice_sdp(call_pauline));
	}
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallPausing, 1));

	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &marie->stat.number_of_LinphoneCallPausedByRemote, 1));
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallPaused, 1));

	/*stay in pause a little while in order to generate traffic*/
	wait_for_until(pauline->lc, marie->lc, NULL, 5, 2000);

	linphone_call_resume(call_pauline);

	if (!BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2)))
		goto end;

	end_call(pauline, marie);
end:
	if (call_pauline) linphone_call_unref(call_pauline);
	if (call_marie) linphone_call_unref(call_marie);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_paused_resumed_with_caller_ice() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionNone, TRUE, FALSE, FALSE);
}

static void call_paused_resumed_with_callee_ice() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionNone, FALSE, TRUE, FALSE);
}

static void call_paused_resumed_with_both_ice() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionNone, TRUE, TRUE, FALSE);
}

static void call_paused_resumed_with_caller_ice_and_rtcp_mux() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionNone, TRUE, FALSE, TRUE);
}

static void call_paused_resumed_with_callee_ice_and_rtcp_mux() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionNone, FALSE, TRUE, TRUE);
}

static void call_paused_resumed_with_both_ice_and_rtcp_mux() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionNone, TRUE, TRUE, TRUE);
}

static void dtls_srtp_call_paused_resumed_with_caller_ice_and_rtcp_mux() {
#if 0
	call_paused_resumed_with_ice(LinphoneMediaEncryptionDTLS, TRUE, FALSE, TRUE);
#else
	BC_PASS("Test disabled until https://bugs.linphone.org/view.php?id=9288 is fixed");
#endif
}

static void dtls_srtp_call_paused_resumed_with_callee_ice_and_rtcp_mux() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionDTLS, FALSE, TRUE, TRUE);
}

static void dtls_srtp_call_paused_resumed_with_both_ice_and_rtcp_mux() {
	call_paused_resumed_with_ice(LinphoneMediaEncryptionDTLS, TRUE, TRUE, TRUE);
}

/*
 * [sip] ice_completion_wait_limit_ms cases.
 * Direct calls (no SIP server) between two local cores on 127.0.0.1, ICE with host candidates only, no STUN server.
 * Marie calls Pauline, so Marie is the ICE controlling agent, and Marie holds and resumes the call.
 */
#define ICE_WAIT_LIMIT_MS 2000
/* A wrong ICE password, at least 22 characters long as ICE requires. */
#define ICE_WAIT_LIMIT_WRONG_PWD "wrongwrongwrongwrongwrong1"

/* limit_ms < 0 leaves [sip] ice_completion_wait_limit_ms unset. */
static LinphoneCoreManager *ice_wait_limit_core_manager_new(int limit_ms, bool_t enable_ice, bool_t rtcp_mux) {
	LinphoneCoreManager *mgr = linphone_core_manager_create("empty_rc");
	LinphoneSipTransports tr;
	memset(&tr, 0, sizeof(tr));
	tr.udp_port = LC_SIP_TRANSPORT_RANDOM;
	linphone_core_set_sip_transports(mgr->lc, &tr);
	linphone_core_enable_ipv6(mgr->lc, FALSE);
	if (limit_ms >= 0) {
		linphone_config_set_int(linphone_core_get_config(mgr->lc), "sip", "ice_completion_wait_limit_ms", limit_ms);
	}
	if (rtcp_mux) linphone_config_set_int(linphone_core_get_config(mgr->lc), "rtp", "rtcp_mux", 1);
	linphone_core_manager_start(mgr, FALSE);
	linphone_core_set_network_reachable(mgr->lc, TRUE);
	linphone_core_set_stun_server(mgr->lc, NULL);
	if (enable_ice) {
		LinphoneNatPolicy *nat_policy = linphone_core_create_nat_policy(mgr->lc);
		linphone_nat_policy_enable_ice(nat_policy, TRUE);
		linphone_nat_policy_enable_stun(nat_policy, FALSE);
		linphone_core_set_nat_policy(mgr->lc, nat_policy);
		linphone_nat_policy_unref(nat_policy);
	}
	return mgr;
}

static LinphoneAddress *ice_wait_limit_core_manager_address(LinphoneCoreManager *mgr) {
	LinphoneSipTransports tr;
	LinphoneAddress *addr = linphone_address_new("sip:127.0.0.1;transport=udp");
	linphone_core_get_sip_transports_used(mgr->lc, &tr);
	linphone_address_set_port(addr, tr.udp_port);
	return addr;
}

/*
 * Marie calls Pauline. With break_ice, Pauline's answer carries its real a=ice-ufrag but a wrong a=ice-pwd in the
 * audio m-line, so Marie's connectivity checks fail MESSAGE-INTEGRITY at Pauline ("Wrong MESSAGE-INTEGRITY in received
 * binding request", 401) and Marie, the controlling agent, never gets a valid pair: the check lists stay Running.
 */
static bool_t ice_wait_limit_call(LinphoneCoreManager *marie,
                                  LinphoneCoreManager *pauline,
                                  bool_t break_ice,
                                  LinphoneCall **marie_call,
                                  LinphoneCall **pauline_call) {
	LinphoneAddress *dest = ice_wait_limit_core_manager_address(pauline);
	LinphoneCall *mcall = linphone_core_invite_address(marie->lc, dest);
	linphone_address_unref(dest);
	if (!BC_ASSERT_PTR_NOT_NULL(mcall)) return FALSE;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1)))
		return FALSE;
	LinphoneCall *pcall = linphone_core_get_current_call(pauline->lc);
	if (!BC_ASSERT_PTR_NOT_NULL(pcall)) return FALSE;
	LinphoneCallParams *params = linphone_core_create_call_params(pauline->lc, pcall);
	if (break_ice) {
		IceSession *session = linphone_call_get_ice_session(pcall);
		if (!BC_ASSERT_PTR_NOT_NULL(session)) {
			linphone_call_params_unref(params);
			return FALSE;
		}
		linphone_call_params_add_custom_sdp_media_attribute(params, LinphoneStreamTypeAudio, "ice-ufrag",
		                                                    ice_session_local_ufrag(session));
		linphone_call_params_add_custom_sdp_media_attribute(params, LinphoneStreamTypeAudio, "ice-pwd",
		                                                    ICE_WAIT_LIMIT_WRONG_PWD);
	}
	linphone_call_accept_with_params(pcall, params);
	linphone_call_params_unref(params);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1)))
		return FALSE;
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 1)))
		return FALSE;
	*marie_call = linphone_call_ref(mcall);
	*pauline_call = linphone_call_ref(pcall);
	return TRUE;
}

static bool_t ice_wait_limit_ice_completed(LinphoneCall *call) {
	IceSession *session = linphone_call_get_ice_session(call);
	return session && (ice_session_state(session) == IS_Completed);
}

static bool_t ice_wait_limit_ice_running(LinphoneCall *call) {
	IceSession *session = linphone_call_get_ice_session(call);
	IceCheckList *cl = session ? ice_session_check_list(session, 0) : NULL;
	return session && cl && (ice_session_state(session) == IS_Running) && (ice_check_list_state(cl) == ICL_Running);
}

/*
 * Lets ICE complete without any SDP change that Marie would take as an ICE restart: Pauline adopts the wrong password
 * that Marie's check lists use (Pauline's answers keep advertising it in the m-line and, from now on, at session level
 * too), Marie's session-level remote password follows, and Marie's failed pairs go back to Waiting so that Marie checks
 * them again. ICE runs on the thread that iterates the core, like this test.
 */
static void ice_wait_limit_repair_ice(LinphoneCall *marie_call, LinphoneCall *pauline_call) {
	IceSession *msession = linphone_call_get_ice_session(marie_call);
	IceSession *psession = linphone_call_get_ice_session(pauline_call);
	if (!BC_ASSERT_PTR_NOT_NULL(msession) || !BC_ASSERT_PTR_NOT_NULL(psession)) return;
	std::string ufrag = ice_session_local_ufrag(psession);
	ice_session_set_local_credentials(psession, ufrag.c_str(), ICE_WAIT_LIMIT_WRONG_PWD);
	ice_session_set_remote_credentials(msession, ufrag.c_str(), ICE_WAIT_LIMIT_WRONG_PWD);
	for (int i = 0; i < ICE_SESSION_MAX_CHECK_LISTS; i++) {
		IceCheckList *mcl = ice_session_check_list(msession, i);
		if (!mcl) continue;
		for (bctbx_list_t *it = mcl->check_list; it != NULL; it = it->next) {
			IceCandidatePair *pair = (IceCandidatePair *)it->data;
			if (pair->state == ICP_Failed) {
				pair->state = ICP_Waiting;
				pair->retransmissions = 0;
			}
		}
	}
}

/* Pauline silently discards the SIP messages it receives (TRUE) or handles them again (FALSE). */
static void ice_wait_limit_discard_incoming(LinphoneCoreManager *pauline, bool_t discard) {
	linphone_core_get_sal(pauline->lc)->setRecvError(discard ? 1500 : 1);
}

/*
 * Waits until ICE has completed on the call and the core has processed the ICE event. The session posts that event
 * (ORTP_EVENT_ICE_SESSION_PROCESSING_FINISHED) 1 s after it completes, so wait for it to be posted, not only for the
 * completed state.
 */
static bool_t ice_wait_limit_wait_ice_completed(LinphoneCoreManager *marie,
                                                LinphoneCoreManager *pauline,
                                                LinphoneCall *call,
                                                int timeout_ms) {
	uint64_t start = bctbx_get_cur_time_ms();
	IceSession *session;
	while (!ice_wait_limit_ice_completed(call) || !(session = linphone_call_get_ice_session(call)) ||
	       session->send_event) {
		if (bctbx_get_cur_time_ms() - start > (uint64_t)timeout_ms) return FALSE;
		wait_for_until(marie->lc, pauline->lc, NULL, 0, 50);
	}
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 500);
	return TRUE;
}

static bool_t ice_wait_limit_hold(LinphoneCoreManager *marie, LinphoneCoreManager *pauline, LinphoneCall *marie_call) {
	int paused = marie->stat.number_of_LinphoneCallPaused;
	int paused_by_remote = pauline->stat.number_of_LinphoneCallPausedByRemote;
	linphone_call_pause(marie_call);
	if (!BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPaused, paused + 1)))
		return FALSE;
	return BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPausedByRemote, paused_by_remote + 1));
}

/* Counts the m-lines of the last offer Pauline received that carry a=remote-candidates with an address. */
static int ice_wait_limit_remote_candidates_in_offer(LinphoneCall *pauline_call) {
	int count = 0;
	LinphonePrivate::SalMediaDescription *md = _linphone_call_get_remote_desc(pauline_call);
	if (!md) return 0;
	for (const auto &stream : md->streams) {
		const auto &candidate = stream.getIceRemoteCandidateAtIndex(0);
		if (!candidate.addr.empty() && (candidate.port != 0)) count++;
	}
	return count;
}

static void ice_wait_limit_end(LinphoneCoreManager *marie,
                               LinphoneCoreManager *pauline,
                               LinphoneCall *marie_call,
                               LinphoneCall *pauline_call) {
	if (marie_call && pauline_call) end_call(marie, pauline);
	if (marie_call) linphone_call_unref(marie_call);
	if (pauline_call) linphone_call_unref(pauline_call);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

/*
 * ICE never completes. Marie holds then resumes. With a limit, the resume's re-INVITE goes out when the limit is
 * reached and both sides reach StreamsRunning. With the limit at 0, the resume waits for ICE completion, which never
 * comes.
 */
static void call_with_ice_wait_limit_resume_while_ice_never_completes_base(int limit_ms, bool_t expect_resume) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(limit_ms, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(limit_ms, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	uint64_t resume_time;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call));
	BC_ASSERT_FALSE(ice_wait_limit_ice_completed(pauline_call));

	if (!ice_wait_limit_hold(marie, pauline, marie_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);

	resume_time = bctbx_get_cur_time_ms();
	BC_ASSERT_EQUAL(linphone_call_resume(marie_call), 0, int, "%d");
	/* The resume is deferred: ICE is running. */
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallResuming, 0, int, "%d");

	if (expect_resume) {
		BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2,
		                              ICE_WAIT_LIMIT_MS + 3000));
		BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2,
		                              ICE_WAIT_LIMIT_MS + 3000));
		BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallResuming, 1, int, "%d");
		/* The resume waited for the limit. */
		BC_ASSERT_GREATER((int)(bctbx_get_cur_time_ms() - resume_time), ICE_WAIT_LIMIT_MS - 200, int, "%d");
		BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
		BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
		/* ICE still hasn't completed. */
		BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call));
	} else {
		/* No re-INVITE reaches Pauline and Marie stays held. */
		BC_ASSERT_FALSE(
		    wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2, 6000));
		BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, 0, int, "%d");
		BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallResuming, 0, int, "%d");
		BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallStreamsRunning, 1, int, "%d");
		BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallPaused, int, "%d");
		BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call));
	}
end:
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

static void call_with_ice_wait_limit_resume_while_ice_never_completes(void) {
	call_with_ice_wait_limit_resume_while_ice_never_completes_base(ICE_WAIT_LIMIT_MS, TRUE);
}

static void call_with_ice_wait_limit_0_resume_while_ice_never_completes(void) {
	call_with_ice_wait_limit_resume_while_ice_never_completes_base(0, FALSE);
}

/*
 * Holds, then resumes while ICE doesn't complete. The limit sends the resume, which Pauline silently discards for now,
 * so Marie stays in Resuming (its INVITE is retransmitted); ICE is repaired and completes while Marie is in Resuming.
 * The caller then lets Pauline handle the resume with ice_wait_limit_discard_incoming(pauline, FALSE).
 */
static bool_t ice_wait_limit_complete_ice_during_resuming(LinphoneCoreManager *marie,
                                                          LinphoneCoreManager *pauline,
                                                          LinphoneCall *marie_call,
                                                          LinphoneCall *pauline_call) {
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	if (!BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call))) return FALSE;
	if (!ice_wait_limit_hold(marie, pauline, marie_call)) return FALSE;
	ice_wait_limit_discard_incoming(pauline, TRUE);
	BC_ASSERT_EQUAL(linphone_call_resume(marie_call), 0, int, "%d");
	if (!BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallResuming, 1,
	                                   ICE_WAIT_LIMIT_MS + 3000)))
		return FALSE;
	ice_wait_limit_repair_ice(marie_call, pauline_call);
	if (!BC_ASSERT_TRUE(ice_wait_limit_wait_ice_completed(marie, pauline, marie_call, 5000))) return FALSE;
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallResuming, int, "%d");
	return linphone_call_get_state(marie_call) == LinphoneCallResuming;
}

/* ICE completes during Resuming: Marie sends its ICE update once the call is StreamsRunning, once. */
static void call_with_ice_wait_limit_ice_completes_during_resuming(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	int updated_by_remote, updating, marie_streams_running;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	if (!ice_wait_limit_complete_ice_during_resuming(marie, pauline, marie_call, pauline_call)) goto end;

	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	ice_wait_limit_discard_incoming(pauline, FALSE);
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	/* The ICE update. */
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1));
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 2));
	BC_ASSERT_GREATER(ice_wait_limit_remote_candidates_in_offer(pauline_call), 0, int, "%d");
	/* Once. */
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating + 1, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_TRUE(ice_wait_limit_ice_completed(marie_call));
end:
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/* Marie's call states, in order, from the moment the recorder is added. */
static LinphoneCallState ice_wait_limit_marie_states[64];
static int ice_wait_limit_marie_state_count = 0;

static void ice_wait_limit_record_state(BCTBX_UNUSED(LinphoneCall *call),
                                        LinphoneCallState cstate,
                                        BCTBX_UNUSED(const char *message)) {
	if (ice_wait_limit_marie_state_count < (int)(sizeof(ice_wait_limit_marie_states) / sizeof(LinphoneCallState)))
		ice_wait_limit_marie_states[ice_wait_limit_marie_state_count++] = cstate;
}

/* Index of the first recorded state equal to cstate at or after from, or -1. */
static int ice_wait_limit_find_state(LinphoneCallState cstate, int from) {
	for (int i = from; i < ice_wait_limit_marie_state_count; i++) {
		if (ice_wait_limit_marie_states[i] == cstate) return i;
	}
	return -1;
}

/* The audio stream's ICE state is a connection (the selected pair may be host or peer-reflexive). */
static bool_t ice_wait_limit_audio_ice_connected(LinphoneCall *call) {
	LinphoneCallStats *stats = linphone_call_get_audio_stats(call);
	LinphoneIceState state = stats ? linphone_call_stats_get_ice_state(stats) : LinphoneIceStateNotActivated;
	if (stats) linphone_call_stats_unref(stats);
	return state == LinphoneIceStateHostConnection || state == LinphoneIceStateReflexiveConnection ||
	       state == LinphoneIceStateRelayConnection;
}

/*
 * The hold window: ICE completes while the call is in Pausing.
 * A hold stops the streams before it sends its re-INVITE, and ICE only runs while the streams run, so ICE can't run
 * checks in Pausing. The completion still reaches liblinphone in Pausing when ICE's check list completed before the
 * hold and its completion event (ORTP_EVENT_ICE_SESSION_PROCESSING_FINISHED, due 1 s after the check list completed)
 * is due when the hold stops the streams: stopping a stream polls ICE one last time, which posts the event, and
 * liblinphone handles ICE events at the next iteration, so onIceCompleted() runs in Pausing.
 * Since the check list completed before the hold built its offer, the hold's re-INVITE already carries the selected
 * pair (a=remote-candidates).
 */

/* Repairs ICE, then iterates until Marie's check list completes, and stops there: the completion event is not due. */
static IceSession *ice_wait_limit_complete_ice_before_hold(LinphoneCoreManager *marie,
                                                           LinphoneCoreManager *pauline,
                                                           LinphoneCall *marie_call,
                                                           LinphoneCall *pauline_call) {
	IceSession *msession = linphone_call_get_ice_session(marie_call);
	if (!BC_ASSERT_PTR_NOT_NULL(msession)) return NULL;
	ice_wait_limit_repair_ice(marie_call, pauline_call);
	uint64_t start = bctbx_get_cur_time_ms();
	while (!ice_wait_limit_ice_completed(marie_call) && (bctbx_get_cur_time_ms() - start < 5000)) {
		wait_for_until(marie->lc, pauline->lc, NULL, 0, 10);
	}
	if (!BC_ASSERT_TRUE(ice_wait_limit_ice_completed(marie_call))) return NULL;
	/* The completion event isn't posted yet: liblinphone hasn't handled the completion. */
	if (!BC_ASSERT_TRUE(msession->send_event)) return NULL;
	if (!BC_ASSERT_TRUE(msession->event_value == ORTP_EVENT_ICE_SESSION_PROCESSING_FINISHED)) return NULL;
	if (!BC_ASSERT_TRUE(linphone_call_get_state(marie_call) == LinphoneCallStreamsRunning)) return NULL;
	return msession;
}

/* Without iterating, waits until the completion event is due, then holds. */
static bool_t ice_wait_limit_hold_when_ice_event_due(LinphoneCall *marie_call, IceSession *msession) {
	MSTimeSpec now;
	for (;;) {
		ms_get_cur_time(&now);
		if (((now.tv_sec - msession->event_time.tv_sec) * 1000 +
		     (now.tv_nsec - msession->event_time.tv_nsec) / 1000000) >= 1)
			break;
		ms_usleep(1000);
	}
	if (!BC_ASSERT_TRUE(msession->send_event)) return FALSE;
	if (!BC_ASSERT_TRUE(linphone_call_pause(marie_call) == 0)) return FALSE;
	if (!BC_ASSERT_TRUE(linphone_call_get_state(marie_call) == LinphoneCallPausing)) return FALSE;
	/* Stopping the streams posted the completion event; liblinphone handles it at the next iteration, in Pausing. */
	return BC_ASSERT_FALSE(msession->send_event);
}

/*
 * The hold is accepted. Pauline silently discards the hold's re-INVITE for 1 s, which keeps Marie in Pausing (its
 * INVITE is retransmitted) while Marie handles the ICE completion. Pauline then accepts the hold, which carried the
 * selected pair: Marie reaches Paused and sends no ICE update of its own (its queued one is cleared, since the far end
 * accepted an offer carrying the selected pair). The call stays held, ICE is completed on both ends, and the resume
 * works without any ICE update after it.
 */
static void call_with_ice_wait_limit_ice_completes_during_pausing(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	LinphoneCallCbs *cbs;
	IceSession *msession;
	int updated_by_remote, updating, marie_paused, pauline_paused_by_remote, marie_streams_running,
	    pauline_streams_running;

	/* lFatal() aborts when the fatal level is enabled. */
	bctbx_set_log_level_mask("liblinphone", (int)(bctbx_get_log_level_mask("liblinphone") | BCTBX_LOG_FATAL));
	BC_ASSERT_TRUE(bctbx_log_level_enabled("liblinphone", BCTBX_LOG_FATAL));
	ice_wait_limit_marie_state_count = 0;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	if (!BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call))) goto end;
	if (!(msession = ice_wait_limit_complete_ice_before_hold(marie, pauline, marie_call, pauline_call))) goto end;

	cbs = linphone_factory_create_call_cbs(linphone_factory_get());
	linphone_call_cbs_set_state_changed(cbs, ice_wait_limit_record_state);
	linphone_call_add_callbacks(marie_call, cbs);
	linphone_call_cbs_unref(cbs);
	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_paused = marie->stat.number_of_LinphoneCallPaused;
	pauline_paused_by_remote = pauline->stat.number_of_LinphoneCallPausedByRemote;
	ice_wait_limit_discard_incoming(pauline, TRUE);
	if (!ice_wait_limit_hold_when_ice_event_due(marie_call, msession)) goto end;

	/* Marie handles the ICE completion while in Pausing, and stays there. */
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallPausing, int, "%d");
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallPaused, marie_paused, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallPausedByRemote, pauline_paused_by_remote, int, "%d");

	/* Pauline accepts the hold, whose offer carried the selected pair. */
	ice_wait_limit_discard_incoming(pauline, FALSE);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallPaused, marie_paused + 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallPausedByRemote,
	                        pauline_paused_by_remote + 1));
	BC_ASSERT_GREATER(ice_wait_limit_remote_candidates_in_offer(pauline_call), 0, int, "%d");
	/* No ICE update follows the hold. */
	BC_ASSERT_FALSE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote,
	                               updated_by_remote + 1, 4000));
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating, int, "%d");
	/* Pausing, then Paused, and nothing else. */
	BC_ASSERT_EQUAL(ice_wait_limit_marie_state_count, 2, int, "%d");
	BC_ASSERT_EQUAL(ice_wait_limit_find_state(LinphoneCallPausing, 0), 0, int, "%d");
	BC_ASSERT_EQUAL(ice_wait_limit_find_state(LinphoneCallPaused, 0), 1, int, "%d");
	/* Still held, with ICE completed on both ends. */
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallPaused, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallPausedByRemote, int, "%d");
	BC_ASSERT_TRUE(ice_wait_limit_ice_completed(marie_call));
	BC_ASSERT_TRUE(ice_wait_limit_ice_completed(pauline_call));
	BC_ASSERT_TRUE(ice_wait_limit_audio_ice_connected(marie_call));
	BC_ASSERT_TRUE(ice_wait_limit_audio_ice_connected(pauline_call));

	/* The resume works, and no ICE update follows it either. */
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	pauline_streams_running = pauline->stat.number_of_LinphoneCallStreamsRunning;
	BC_ASSERT_EQUAL(linphone_call_resume(marie_call), 0, int, "%d");
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning,
	                        pauline_streams_running + 1));
	BC_ASSERT_FALSE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote,
	                               updated_by_remote + 1, 3000));
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_TRUE(ice_wait_limit_ice_completed(marie_call));
	BC_ASSERT_TRUE(ice_wait_limit_ice_completed(pauline_call));
	BC_ASSERT_TRUE(ice_wait_limit_audio_ice_connected(marie_call));
	BC_ASSERT_TRUE(ice_wait_limit_audio_ice_connected(pauline_call));
end:
	ice_wait_limit_discard_incoming(pauline, FALSE);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * ICE completes during Resuming, then Pauline's answer to the resume carries other ICE credentials (Pauline goes back
 * to its first password), which restarts ICE on Marie before the call reaches StreamsRunning. The new run can't
 * complete (Marie's check lists keep the wrong password). The ICE update queued for the earlier run doesn't go out.
 */
static void call_with_ice_wait_limit_ice_restarts_before_ice_update(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	int updated_by_remote, updating, marie_streams_running;
	std::string pauline_ufrag, pauline_pwd;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	pauline_ufrag = ice_session_local_ufrag(linphone_call_get_ice_session(pauline_call));
	pauline_pwd = ice_session_local_pwd(linphone_call_get_ice_session(pauline_call));
	if (!ice_wait_limit_complete_ice_during_resuming(marie, pauline, marie_call, pauline_call)) goto end;

	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	ice_session_set_local_credentials(linphone_call_get_ice_session(pauline_call), pauline_ufrag.c_str(),
	                                  pauline_pwd.c_str());
	ice_wait_limit_discard_incoming(pauline, FALSE);
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	/* The restart stopped the completed run. */
	BC_ASSERT_FALSE(ice_wait_limit_ice_completed(marie_call));
	BC_ASSERT_FALSE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote,
	                               updated_by_remote + 1, 5000));
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/* Pauline answers the next requests it receives with the given code, before Liblinphone sees them (0 to stop). */
static void ice_wait_limit_answer_requests_with(LinphoneCoreManager *pauline, unsigned short code) {
	LinphonePrivate::Sal *sal = linphone_core_get_sal(pauline->lc);
	if (code) sal->setUnconditionalAnswer(code);
	sal->enableUnconditionalAnswer(code != 0);
}

/* Iterates Pauline alone, so that it handles what Marie just sent before the test changes Pauline's behaviour. */
static void ice_wait_limit_iterate_alone(LinphoneCoreManager *mgr) {
	for (int i = 0; i < 10; i++) {
		linphone_core_iterate(mgr->lc);
		ms_usleep(10000);
	}
}

/*
 * The hold window with the hold rejected: ICE completes while the call is in Pausing (see
 * call_with_ice_wait_limit_ice_completes_during_pausing()), and Pauline rejects the hold with a 488 before liblinphone
 * sees it. The far end never accepted the hold's offer, so it doesn't know the selected pair: Marie goes back to
 * StreamsRunning and then sends the ICE update it held back during Pausing, once, which Pauline accepts.
 */
static void call_with_ice_wait_limit_ice_completes_during_pausing_hold_rejected(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	LinphoneCallCbs *cbs;
	IceSession *msession;
	int updated_by_remote, updating, marie_streams_running, pauline_paused_by_remote;

	/* lFatal() aborts when the fatal level is enabled. */
	bctbx_set_log_level_mask("liblinphone", (int)(bctbx_get_log_level_mask("liblinphone") | BCTBX_LOG_FATAL));
	BC_ASSERT_TRUE(bctbx_log_level_enabled("liblinphone", BCTBX_LOG_FATAL));
	ice_wait_limit_marie_state_count = 0;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	if (!BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call))) goto end;
	if (!(msession = ice_wait_limit_complete_ice_before_hold(marie, pauline, marie_call, pauline_call))) goto end;

	cbs = linphone_factory_create_call_cbs(linphone_factory_get());
	linphone_call_cbs_set_state_changed(cbs, ice_wait_limit_record_state);
	linphone_call_add_callbacks(marie_call, cbs);
	linphone_call_cbs_unref(cbs);
	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	pauline_paused_by_remote = pauline->stat.number_of_LinphoneCallPausedByRemote;
	ice_wait_limit_answer_requests_with(pauline, 488);
	if (!ice_wait_limit_hold_when_ice_event_due(marie_call, msession)) goto end;

	/* Marie alone: it handles the ICE completion while in Pausing. */
	ice_wait_limit_iterate_alone(marie);
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallPausing, int, "%d");
	/* Pauline alone: it rejects the hold, then handles requests again. */
	ice_wait_limit_iterate_alone(pauline);
	ice_wait_limit_answer_requests_with(pauline, 0);

	/* Marie goes back to StreamsRunning, then sends the ICE update. */
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1));
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 2));
	BC_ASSERT_GREATER(ice_wait_limit_remote_candidates_in_offer(pauline_call), 0, int, "%d");
	/* Once. */
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating + 1, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallPausedByRemote, pauline_paused_by_remote, int, "%d");
	/* Pausing, StreamsRunning (the hold rejected), then the ICE update: Updating, StreamsRunning. */
	BC_ASSERT_EQUAL(ice_wait_limit_marie_state_count, 4, int, "%d");
	BC_ASSERT_EQUAL(ice_wait_limit_find_state(LinphoneCallPausing, 0), 0, int, "%d");
	BC_ASSERT_EQUAL(ice_wait_limit_find_state(LinphoneCallStreamsRunning, 0), 1, int, "%d");
	BC_ASSERT_EQUAL(ice_wait_limit_find_state(LinphoneCallUpdating, 0), 2, int, "%d");
	BC_ASSERT_EQUAL(ice_wait_limit_find_state(LinphoneCallStreamsRunning, 2), 3, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_TRUE(ice_wait_limit_ice_completed(marie_call));
	BC_ASSERT_TRUE(ice_wait_limit_ice_completed(pauline_call));
	BC_ASSERT_TRUE(ice_wait_limit_audio_ice_connected(marie_call));
	BC_ASSERT_TRUE(ice_wait_limit_audio_ice_connected(pauline_call));

	/* A hold works afterwards, and no other ICE update follows. */
	if (!ice_wait_limit_hold(marie, pauline, marie_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 3000);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating + 1, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallPaused, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallPausedByRemote, int, "%d");
end:
	ice_wait_limit_answer_requests_with(pauline, 0);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * ICE completes during Resuming. With reject_count > 0, Pauline rejects Marie's ICE update with a 488 that many times
 * (or always with reject_count < 0). Marie resends at once after a rejection, at most twice (the cap), and gives up.
 */
static void call_with_ice_wait_limit_ice_update_rejected_base(int reject_count) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	int updated_by_remote, updating, marie_streams_running;
	const int max_tries = 3; /* The first try and at most 2 retries. */

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	if (!ice_wait_limit_complete_ice_during_resuming(marie, pauline, marie_call, pauline_call)) goto end;

	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	ice_wait_limit_discard_incoming(pauline, FALSE);
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	/* Marie sends its ICE update from its next iteration. */
	ice_wait_limit_answer_requests_with(pauline, 488);
	if (reject_count > 0) {
		for (int i = 1; i <= reject_count; i++) {
			BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, updating + i));
			ice_wait_limit_iterate_alone(pauline);
		}
		ice_wait_limit_answer_requests_with(pauline, 0);
		/* The resend, accepted. */
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote,
		                        updated_by_remote + 1));
		BC_ASSERT_TRUE(
		    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, updating + reject_count + 1));
		BC_ASSERT_GREATER(ice_wait_limit_remote_candidates_in_offer(pauline_call), 0, int, "%d");
		wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
		BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
		BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating + reject_count + 1, int, "%d");
	} else {
		/* Always rejected: no more tries than the cap allows, then no loop. */
		BC_ASSERT_TRUE(
		    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, updating + max_tries));
		wait_for_until(marie->lc, pauline->lc, NULL, 0, 5000);
		BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating + max_tries, int, "%d");
		BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");
		ice_wait_limit_answer_requests_with(pauline, 0);
	}
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_answer_requests_with(pauline, 0);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

static void call_with_ice_wait_limit_ice_update_rejected_once(void) {
	call_with_ice_wait_limit_ice_update_rejected_base(1);
}

static void call_with_ice_wait_limit_ice_update_always_rejected(void) {
	call_with_ice_wait_limit_ice_update_rejected_base(-1);
}

static bool_t ice_wait_limit_info_armed = FALSE;
static int ice_wait_limit_info_sent = 0;
static LinphonePrivate::Sal *ice_wait_limit_info_trash_sal = NULL;

static void ice_wait_limit_send_info(void *data) {
	LinphoneCall *call = (LinphoneCall *)data;
	ice_wait_limit_info_trash_sal->setSendError(1500); /* Trash Pauline's messages without an error. */
	LinphoneInfoMessage *info = linphone_core_create_info_message(linphone_call_get_core(call));
	linphone_call_send_info_message(call, info);
	linphone_info_message_unref(info);
	ice_wait_limit_info_sent = 1;
}

/*
 * When Marie's call reaches StreamsRunning, Marie sends an INFO whose 200 OK Pauline trashes, so the INFO transaction
 * stays pending and Marie's next re-INVITE can't be created: the ICE update's send fails before it goes out.
 * The call's callbacks run before the core's listeners, so this task runs before the pending actions, once the ACK of
 * the resume is out.
 */
static void ice_wait_limit_send_info_on_streams_running(LinphoneCall *call,
                                                        LinphoneCallState cstate,
                                                        BCTBX_UNUSED(const char *message)) {
	if (!ice_wait_limit_info_armed || (cstate != LinphoneCallStreamsRunning)) return;
	ice_wait_limit_info_armed = FALSE;
	belle_sip_main_loop_do_later(
	    belle_sip_stack_get_main_loop(
	        (belle_sip_stack_t *)linphone_core_get_sal(linphone_call_get_core(call))->getStackImpl()),
	    ice_wait_limit_send_info, call);
}

/*
 * ICE completes during Resuming, and the ICE update's send fails once before it goes out. The update stays queued and
 * goes out at the next state change, which Pauline's re-INVITE causes.
 */
static void call_with_ice_wait_limit_ice_update_send_fails_once(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	LinphoneCallParams *params;
	int updated_by_remote, updating, marie_streams_running, marie_updated_by_remote;
	LinphoneCallCbs *cbs;
	ice_wait_limit_info_trash_sal = linphone_core_get_sal(pauline->lc);
	ice_wait_limit_info_sent = 0;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	cbs = linphone_factory_create_call_cbs(linphone_factory_get());
	linphone_call_cbs_set_state_changed(cbs, ice_wait_limit_send_info_on_streams_running);
	linphone_call_add_callbacks(marie_call, cbs);
	linphone_call_cbs_unref(cbs);
	if (!ice_wait_limit_complete_ice_during_resuming(marie, pauline, marie_call, pauline_call)) goto end;

	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	ice_wait_limit_info_armed = TRUE;
	ice_wait_limit_discard_incoming(pauline, FALSE);
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	BC_ASSERT_FALSE(ice_wait_limit_info_armed);
	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &ice_wait_limit_info_sent, 1, 1000));
	/* The send failed: nothing went out, and no state change runs the action again. */
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");
	/* Let the INFO transaction complete. */
	ice_wait_limit_info_trash_sal->setSendError(0);
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating, int, "%d");

	/* Pauline's re-INVITE changes Marie's state: the ICE update goes out and is accepted. */
	marie_updated_by_remote = marie->stat.number_of_LinphoneCallUpdatedByRemote;
	params = linphone_core_create_call_params(pauline->lc, pauline_call);
	linphone_call_update(pauline_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdatedByRemote,
	                        marie_updated_by_remote + 1));
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, updating + 1));
	BC_ASSERT_GREATER(ice_wait_limit_remote_candidates_in_offer(pauline_call), 0, int, "%d");
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating + 1, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_discard_incoming(pauline, FALSE);
	ice_wait_limit_info_armed = FALSE;
	ice_wait_limit_info_trash_sal->setSendError(0);
	ice_wait_limit_info_trash_sal = NULL;
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * The call ends while the timer runs: Marie holds, resumes (deferred, ICE doesn't complete) and ends the call before
 * the limit. Past the limit, no re-INVITE goes out and nothing aborts, with the fatal log level on as Horizon has it.
 * With bye_unanswered, Pauline doesn't answer the BYE for a while, so Marie's call is still in End when the limit is
 * reached; otherwise Marie's call is Released before the limit, and Marie's ref keeps the session alive.
 */
static void call_with_ice_wait_limit_call_ends_while_timer_runs_base(bool_t bye_unanswered) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	int updated_by_remote, pauline_streams_running;

	/* lFatal() aborts when the fatal level is enabled. */
	bctbx_set_log_level_mask("liblinphone", (int)(bctbx_get_log_level_mask("liblinphone") | BCTBX_LOG_FATAL));
	BC_ASSERT_TRUE(bctbx_log_level_enabled("liblinphone", BCTBX_LOG_FATAL));

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call));
	if (!ice_wait_limit_hold(marie, pauline, marie_call)) goto end;
	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	pauline_streams_running = pauline->stat.number_of_LinphoneCallStreamsRunning;
	BC_ASSERT_EQUAL(linphone_call_resume(marie_call), 0, int, "%d");
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 500);
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallResuming, 0, int, "%d");
	if (bye_unanswered) ice_wait_limit_discard_incoming(pauline, TRUE);
	linphone_call_terminate(marie_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallEnd, 1));
	if (bye_unanswered) {
		wait_for_until(marie->lc, pauline->lc, NULL, 0, ICE_WAIT_LIMIT_MS + 1000);
		/* The limit was reached while Marie's call was in End. */
		BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallEnd, int, "%d");
		BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallReleased, 0, int, "%d");
		ice_wait_limit_discard_incoming(pauline, FALSE);
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
	} else {
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
		wait_for_until(marie->lc, pauline->lc, NULL, 0, ICE_WAIT_LIMIT_MS + 1000);
		/* The limit was reached while Marie's call was Released; Marie's ref kept the session alive. */
		BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallReleased, int, "%d");
	}
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallResuming, 0, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallStreamsRunning, pauline_streams_running, int, "%d");
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));
	linphone_call_unref(marie_call);
	linphone_call_unref(pauline_call);
	marie_call = pauline_call = NULL;
end:
	ice_wait_limit_discard_incoming(pauline, FALSE);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

static void call_with_ice_wait_limit_call_ends_while_timer_runs(void) {
	call_with_ice_wait_limit_call_ends_while_timer_runs_base(TRUE);
}

static void call_with_ice_wait_limit_call_released_while_timer_runs(void) {
	call_with_ice_wait_limit_call_ends_while_timer_runs_base(FALSE);
}

/*
 * A 491 on the timer's resume: Pauline answers the first resume re-INVITE with a 491. Marie's retry finds ICE still
 * running, queues the resume again, a new timer starts, and the resume goes out.
 */
static void call_with_ice_wait_limit_491_on_resume(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	uint64_t first_resume_time;
	int updated_by_remote;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call));
	if (!ice_wait_limit_hold(marie, pauline, marie_call)) goto end;
	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;

	ice_wait_limit_answer_requests_with(pauline, 491);
	BC_ASSERT_EQUAL(linphone_call_resume(marie_call), 0, int, "%d");
	if (!BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallResuming, 1,
	                                   ICE_WAIT_LIMIT_MS + 3000)))
		goto end;
	first_resume_time = bctbx_get_cur_time_ms();
	ice_wait_limit_iterate_alone(pauline);
	ice_wait_limit_answer_requests_with(pauline, 0);
	/* The 491 didn't reach Liblinphone on Pauline's side. */
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");

	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2,
	                              4000 + ICE_WAIT_LIMIT_MS + 4000));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
	/* The retry waited for the 491 retry delay (at least 2.1 s for the call's caller) and a new limit timer. */
	BC_ASSERT_GREATER((int)(bctbx_get_cur_time_ms() - first_resume_time), 2100 + ICE_WAIT_LIMIT_MS - 300, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallStreamsRunning, 2, int, "%d");
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallResuming, 1, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call));
end:
	ice_wait_limit_answer_requests_with(pauline, 0);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/* The ICE engine reports the completion of the call's session again, as after another run that completed. */
static void ice_wait_limit_report_ice_completed_again(LinphoneCall *call) {
	IceSession *session = linphone_call_get_ice_session(call);
	if (!BC_ASSERT_PTR_NOT_NULL(session)) return;
	BC_ASSERT_EQUAL((int)ice_session_state(session), (int)IS_Completed, int, "%d");
	memset(&session->event_time, 0, sizeof(session->event_time));
	session->event_value = ORTP_EVENT_ICE_SESSION_PROCESSING_FINISHED;
	session->send_event = TRUE;
}

/*
 * ICE completes during Resuming and the ICE update's send fails once (its first try), so the update stays queued with
 * the call in StreamsRunning. ICE then reports its completion again, while Pauline rejects every re-INVITE. The queued
 * action alone sends the re-INVITEs for ICE: two more tries, the cap, and no extra send from the completion itself.
 */
static void call_with_ice_wait_limit_ice_completes_again_while_update_queued(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	int updated_by_remote, updating, marie_streams_running;
	LinphoneCallCbs *cbs;
	ice_wait_limit_info_trash_sal = linphone_core_get_sal(pauline->lc);
	ice_wait_limit_info_sent = 0;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	cbs = linphone_factory_create_call_cbs(linphone_factory_get());
	linphone_call_cbs_set_state_changed(cbs, ice_wait_limit_send_info_on_streams_running);
	linphone_call_add_callbacks(marie_call, cbs);
	linphone_call_cbs_unref(cbs);
	if (!ice_wait_limit_complete_ice_during_resuming(marie, pauline, marie_call, pauline_call)) goto end;

	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	ice_wait_limit_info_armed = TRUE;
	ice_wait_limit_discard_incoming(pauline, FALSE);
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &ice_wait_limit_info_sent, 1, 1000));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	ice_wait_limit_info_trash_sal->setSendError(0);
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	/* The update is queued, nothing went out. */
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");

	ice_wait_limit_answer_requests_with(pauline, 488);
	ice_wait_limit_report_ice_completed_again(marie_call);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, updating + 2));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 5000);
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating + 2, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");
	ice_wait_limit_answer_requests_with(pauline, 0);
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_answer_requests_with(pauline, 0);
	ice_wait_limit_discard_incoming(pauline, FALSE);
	ice_wait_limit_info_armed = FALSE;
	ice_wait_limit_info_trash_sal->setSendError(0);
	ice_wait_limit_info_trash_sal = NULL;
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * Pauline answers Marie's resume (sent by the limit) with a 491, so Marie stays in Resuming until the retry. ICE
 * completes meanwhile and Marie queues its ICE update. Pauline then restarts ICE as the controlling agent with a
 * re-INVITE, and the new run completes with Marie controlled while the resume's retry waits for it. Only the
 * controlling side sends the ICE update: Marie sends none once the call is StreamsRunning. Pauline sends no ICE update
 * of its own after the restart (update_call_when_ice_completed=0), so that only Marie's requests are counted.
 */
static void call_with_ice_wait_limit_far_end_restart_leaves_us_controlled(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	LinphoneCallParams *params;
	IceSession *msession;
	int updated_by_remote, updating, marie_updated_by_remote, pauline_streams_running;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1500);
	if (!BC_ASSERT_TRUE(ice_wait_limit_ice_running(marie_call))) goto end;
	if (!ice_wait_limit_hold(marie, pauline, marie_call)) goto end;

	ice_wait_limit_answer_requests_with(pauline, 491);
	BC_ASSERT_EQUAL(linphone_call_resume(marie_call), 0, int, "%d");
	if (!BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallResuming, 1,
	                                   ICE_WAIT_LIMIT_MS + 3000)))
		goto end;
	ice_wait_limit_iterate_alone(pauline);
	ice_wait_limit_answer_requests_with(pauline, 0);

	/* ICE completes during Resuming: Marie queues its ICE update. */
	ice_wait_limit_repair_ice(marie_call, pauline_call);
	if (!BC_ASSERT_TRUE(ice_wait_limit_wait_ice_completed(marie, pauline, marie_call, 5000))) goto end;
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallResuming, int, "%d");

	/* Pauline restarts ICE as the controlling agent, with its real credentials in the m-line. Set only now: with it,
	 * Pauline defers its answers to re-INVITEs until ICE completes. */
	linphone_config_set_int(linphone_core_get_config(pauline->lc), "sip", "update_call_when_ice_completed", 0);
	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_updated_by_remote = marie->stat.number_of_LinphoneCallUpdatedByRemote;
	pauline_streams_running = pauline->stat.number_of_LinphoneCallStreamsRunning;
	ice_session_restart(linphone_call_get_ice_session(pauline_call), IR_Controlling);
	params = linphone_core_create_call_params(pauline->lc, pauline_call);
	linphone_call_params_clear_custom_sdp_media_attributes(params, LinphoneStreamTypeAudio);
	linphone_call_update(pauline_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdatedByRemote,
	                        marie_updated_by_remote + 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning,
	                        pauline_streams_running + 1));
	msession = linphone_call_get_ice_session(marie_call);
	if (!BC_ASSERT_PTR_NOT_NULL(msession)) goto end;
	BC_ASSERT_EQUAL((int)ice_session_role(msession), (int)IR_Controlled, int, "%d");
	/* The new run completes with Marie controlled. The resume's retry waits for it (or for the limit). */
	if (!BC_ASSERT_TRUE(ice_wait_limit_wait_ice_completed(marie, pauline, marie_call, 5000))) goto end;
	BC_ASSERT_EQUAL((int)ice_session_role(msession), (int)IR_Controlled, int, "%d");

	/* The resume's retry is accepted, then the pending action runs. */
	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2,
	                              4000 + ICE_WAIT_LIMIT_MS + 4000));
	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote,
	                              updated_by_remote + 1, 2000));
	/* No ICE update from Marie. */
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	BC_ASSERT_EQUAL(marie->stat.number_of_LinphoneCallUpdating, updating, int, "%d");
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_answer_requests_with(pauline, 0);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * 491 glare on the ICE update: ICE completes during Resuming, Pauline answers Marie's ICE update with a 491, then
 * re-INVITEs Marie, which Marie answers before its retry. The retry resends Marie's description as it then is, i.e. the
 * one filled for that answer, which carries the selected pair. The retry's 2xx ends the pending update: Pauline gets
 * one ICE update from Marie (the retry), not a second one.
 */
static void call_with_ice_wait_limit_491_glare_on_ice_update(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(ICE_WAIT_LIMIT_MS, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	LinphoneCallParams *params;
	int updated_by_remote, updating, marie_streams_running, marie_updated_by_remote, pauline_streams_running;

	if (!ice_wait_limit_call(marie, pauline, TRUE, &marie_call, &pauline_call)) goto end;
	if (!ice_wait_limit_complete_ice_during_resuming(marie, pauline, marie_call, pauline_call)) goto end;

	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	ice_wait_limit_discard_incoming(pauline, FALSE);
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	/* Marie sends its ICE update from its next iteration: Pauline answers it with a 491. */
	ice_wait_limit_answer_requests_with(pauline, 491);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, updating + 1));
	ice_wait_limit_iterate_alone(pauline);
	ice_wait_limit_answer_requests_with(pauline, 0);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");

	/* Pauline's re-INVITE, answered by Marie before its retry. */
	marie_updated_by_remote = marie->stat.number_of_LinphoneCallUpdatedByRemote;
	pauline_streams_running = pauline->stat.number_of_LinphoneCallStreamsRunning;
	params = linphone_core_create_call_params(pauline->lc, pauline_call);
	linphone_call_update(pauline_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdatedByRemote,
	                        marie_updated_by_remote + 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning,
	                        pauline_streams_running + 1));
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");

	/* The retry, accepted. */
	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote,
	                              updated_by_remote + 1, 6000));
	BC_ASSERT_GREATER(ice_wait_limit_remote_candidates_in_offer(pauline_call), 0, int, "%d");
	/* Once. */
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_answer_requests_with(pauline, 0);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * Limit 0, 491 glare on an update after ICE completed: Pauline answers Marie's update with a 491, then re-INVITEs
 * Marie, which Marie answers before its retry. At limit 0 the retry is upstream's (localIsOfferer not restored, no
 * offer note): the retry goes out once and is accepted, and both ends are back in StreamsRunning.
 */
static void call_with_ice_wait_limit_0_491_glare_on_update(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(0, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(0, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	LinphoneCallParams *params;
	int updated_by_remote, updating, marie_updated_by_remote, pauline_streams_running;

	if (!ice_wait_limit_call(marie, pauline, FALSE, &marie_call, &pauline_call)) goto end;
	if (!BC_ASSERT_TRUE(ice_wait_limit_wait_ice_completed(marie, pauline, marie_call, 10000))) goto end;
	/* Upstream's reINVITE for ICE, sent when ICE completed in StreamsRunning. */
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);

	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	updating = marie->stat.number_of_LinphoneCallUpdating;
	ice_wait_limit_answer_requests_with(pauline, 491);
	params = linphone_core_create_call_params(marie->lc, marie_call);
	linphone_call_update(marie_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, updating + 1));
	ice_wait_limit_iterate_alone(pauline);
	ice_wait_limit_answer_requests_with(pauline, 0);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote, int, "%d");

	/* Pauline's re-INVITE, answered by Marie before its retry. */
	marie_updated_by_remote = marie->stat.number_of_LinphoneCallUpdatedByRemote;
	pauline_streams_running = pauline->stat.number_of_LinphoneCallStreamsRunning;
	params = linphone_core_create_call_params(pauline->lc, pauline_call);
	linphone_call_update(pauline_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdatedByRemote,
	                        marie_updated_by_remote + 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning,
	                        pauline_streams_running + 1));

	/* The retry, accepted, once. */
	BC_ASSERT_TRUE(wait_for_until(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote,
	                              updated_by_remote + 1, 6000));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 4000);
	BC_ASSERT_EQUAL(pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_answer_requests_with(pauline, 0);
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * Limit unset: ICE completes on RTP and RTCP, then a re-INVITE turns rtcp-mux on at both ends, so each end removes its
 * RTCP pairs after their checks succeeded (ice_check_list_remove_rtcp_candidates(), with valid-list entries for them).
 * The call stays up and both ends are back in StreamsRunning.
 */
static void call_with_ice_wait_limit_unset_rtcp_mux_turned_on_after_ice_completed(void) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(-1, TRUE, FALSE);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(-1, TRUE, FALSE);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;
	LinphoneCallParams *params;
	int updated_by_remote, marie_streams_running, pauline_streams_running;

	if (!ice_wait_limit_call(marie, pauline, FALSE, &marie_call, &pauline_call)) goto end;
	if (!BC_ASSERT_TRUE(ice_wait_limit_wait_ice_completed(marie, pauline, marie_call, 10000))) goto end;
	/* The reINVITE for ICE, sent when ICE completed in StreamsRunning. */
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 1000);

	linphone_config_set_int(linphone_core_get_config(marie->lc), "rtp", "rtcp_mux", 1);
	linphone_config_set_int(linphone_core_get_config(pauline->lc), "rtp", "rtcp_mux", 1);
	updated_by_remote = pauline->stat.number_of_LinphoneCallUpdatedByRemote;
	marie_streams_running = marie->stat.number_of_LinphoneCallStreamsRunning;
	pauline_streams_running = pauline->stat.number_of_LinphoneCallStreamsRunning;
	params = linphone_core_create_call_params(marie->lc, marie_call);
	linphone_call_update(marie_call, params);
	linphone_call_params_unref(params);
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallUpdatedByRemote, updated_by_remote + 1));
	BC_ASSERT_TRUE(
	    wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, marie_streams_running + 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning,
	                        pauline_streams_running + 1));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 2000);
	BC_ASSERT_EQUAL((int)linphone_call_get_state(marie_call), (int)LinphoneCallStreamsRunning, int, "%d");
	BC_ASSERT_EQUAL((int)linphone_call_get_state(pauline_call), (int)LinphoneCallStreamsRunning, int, "%d");
end:
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

/*
 * Limit unset: proxy-less port of call_paused_resumed_with_ice() (no encryption). ICE completes normally; Pauline holds
 * and resumes.
 */
static void call_with_ice_wait_limit_unset_paused_resumed(bool_t caller_ice, bool_t callee_ice, bool_t rtcp_mux) {
	LinphoneCoreManager *marie = ice_wait_limit_core_manager_new(-1, caller_ice, rtcp_mux);
	LinphoneCoreManager *pauline = ice_wait_limit_core_manager_new(-1, callee_ice, rtcp_mux);
	LinphoneCall *marie_call = NULL;
	LinphoneCall *pauline_call = NULL;

	if (!ice_wait_limit_call(marie, pauline, FALSE, &marie_call, &pauline_call)) goto end;
	if (caller_ice) {
		BC_ASSERT_TRUE(check_ice_sdp(marie_call));
	} else {
		BC_ASSERT_FALSE(check_ice_sdp(marie_call));
	}
	wait_for_until(pauline->lc, marie->lc, NULL, 5, 3000);
	if (caller_ice && callee_ice) {
		BC_ASSERT_TRUE(ice_wait_limit_ice_completed(marie_call));
	}

	linphone_call_pause(pauline_call);
	if (caller_ice && callee_ice) {
		BC_ASSERT_TRUE(check_ice_sdp(pauline_call));
	} else {
		BC_ASSERT_FALSE(check_ice_sdp(pauline_call));
	}
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallPausing, 1));
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &marie->stat.number_of_LinphoneCallPausedByRemote, 1));
	BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallPaused, 1));

	wait_for_until(pauline->lc, marie->lc, NULL, 5, 2000);

	linphone_call_resume(pauline_call);
	if (!BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2)))
		goto end;
	if (!BC_ASSERT_TRUE(wait_for(pauline->lc, marie->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2)))
		goto end;
end:
	ice_wait_limit_end(marie, pauline, marie_call, pauline_call);
}

static void call_with_ice_wait_limit_unset_paused_resumed_with_caller_ice(void) {
	call_with_ice_wait_limit_unset_paused_resumed(TRUE, FALSE, FALSE);
}

static void call_with_ice_wait_limit_unset_paused_resumed_with_callee_ice(void) {
	call_with_ice_wait_limit_unset_paused_resumed(FALSE, TRUE, FALSE);
}

static void call_with_ice_wait_limit_unset_paused_resumed_with_both_ice(void) {
	call_with_ice_wait_limit_unset_paused_resumed(TRUE, TRUE, FALSE);
}

static void call_with_ice_wait_limit_unset_paused_resumed_with_caller_ice_and_rtcp_mux(void) {
	call_with_ice_wait_limit_unset_paused_resumed(TRUE, FALSE, TRUE);
}

static void call_with_ice_wait_limit_unset_paused_resumed_with_callee_ice_and_rtcp_mux(void) {
	call_with_ice_wait_limit_unset_paused_resumed(FALSE, TRUE, TRUE);
}

static void call_with_ice_wait_limit_unset_paused_resumed_with_both_ice_and_rtcp_mux(void) {
	call_with_ice_wait_limit_unset_paused_resumed(TRUE, TRUE, TRUE);
}

static void call_terminated_during_ice_reinvite(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_sips_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	LinphoneCall *pauline_call, *marie_call;

	enable_stun_in_mgr(marie, TRUE, TRUE, TRUE, TRUE);
	enable_stun_in_mgr(pauline, TRUE, TRUE, TRUE, TRUE);

	marie_call = linphone_core_invite_address(marie->lc, pauline->identity);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1));
	pauline_call = linphone_core_get_current_call(pauline->lc);

	if (marie_call && pauline_call) {
		linphone_call_accept(pauline_call);
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));
		/*wait for ICE reINVITE to be received */
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallUpdating, 1));
		/* let the callee answer the reINVITE */
		BC_ASSERT_TRUE(wait_for(NULL, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		/* callee now sends a reINVITE now */
		linphone_call_pause(pauline_call);
		/* Wait for the INVITE to be challenged by proxy and restarted by pauline */
		wait_for_until(NULL, pauline->lc, NULL, 0, 5000);
		/* Caller sends BYE but the 200OK is not received yet. */
		linphone_call_terminate(marie_call);
		/* The 200 ok will be received and processed by marie, followed by the INVITE(pause) */

		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallEnd, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallEnd, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallReleased, 1));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallReleased, 1));

		BC_ASSERT_TRUE(marie->stat.number_of_LinphoneCallStreamsRunning == 1);
	}
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void call_with_ice_and_dual_stack_stun_server(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	bctbx_list_t *local_addresses = linphone_fetch_local_addresses();
	LinphoneCall *pauline_call, *marie_call;

	LinphoneNatPolicy *pol = linphone_core_get_nat_policy(marie->lc);
	pol = linphone_nat_policy_clone(pol);
	linphone_nat_policy_set_stun_server(pol, "sip.example.org"); /* this host has ipv4 and ipv6 address.*/
	linphone_nat_policy_enable_stun(pol, TRUE);
	linphone_nat_policy_enable_ice(pol, TRUE);
	linphone_core_set_nat_policy(marie->lc, pol);
	linphone_nat_policy_unref(pol);

	const bctbx_list_t *accounts = linphone_core_get_account_list(marie->lc);
	for (const bctbx_list_t *account_it = accounts; account_it != NULL; account_it = account_it->next) {
		LinphoneAccount *account = (LinphoneAccount *)(bctbx_list_get_data(account_it));
		const LinphoneAccountParams *account_params = linphone_account_get_params(account);
		LinphoneAccountParams *new_account_params = linphone_account_params_clone(account_params);
		linphone_account_params_set_nat_policy(new_account_params, NULL);
		linphone_account_set_params(account, new_account_params);
		linphone_account_params_unref(new_account_params);
	}
	linphone_core_manager_wait_for_stun_resolution(marie);

	enable_stun_in_mgr(pauline, TRUE, TRUE, TRUE, TRUE);

	marie_call = linphone_core_invite_address(marie->lc, pauline->identity);
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallOutgoingRinging, 1));
	BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallIncomingReceived, 1));
	pauline_call = linphone_core_get_current_call(pauline->lc);

	if (marie_call && pauline_call) {
		const auto paulineStreamOpt =
		    _linphone_call_get_local_desc(linphone_core_get_current_call(pauline->lc))->getStreamAtIdx(0);
		std::string paulineConnectionAddress;
		if (paulineStreamOpt.has_value()) {
			paulineConnectionAddress = (*paulineStreamOpt)->getRtpAddress();
		}
		const auto marieStreamOpt =
		    _linphone_call_get_local_desc(linphone_core_get_current_call(marie->lc))->getStreamAtIdx(0);
		std::string marieConnectionAddress;
		if (marieStreamOpt.has_value()) {
			marieConnectionAddress = (*marieStreamOpt)->getRtpAddress();
		}

		/* The stun server shall provide marie with an IPv4 address, that we should find in c= of SDP.*/
		BC_ASSERT_TRUE(marieConnectionAddress.find(':') == std::string::npos);

		/* Pauline has an IPv4-only stun server, that is expected to work. */
		bool isBehindNat = !is_matching_a_local_address(paulineConnectionAddress, local_addresses);

		linphone_call_accept(pauline_call);

		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 1));

		if (isBehindNat) {
			/*check immmediately that the offer has a c line with a v4 IP address that is not the local one, which means
			that STUN discovery was successful.*/
			BC_ASSERT_FALSE(is_matching_a_local_address(marieConnectionAddress, local_addresses));
		} else {
			ms_warning("Test skipped, the tester is not behind a NAT.");
		}

		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &pauline->stat.number_of_LinphoneCallStreamsRunning, 2));
		BC_ASSERT_TRUE(wait_for(marie->lc, pauline->lc, &marie->stat.number_of_LinphoneCallStreamsRunning, 2));
		check_ice(marie, pauline, LinphoneIceStateHostConnection);
	}
	end_call(marie, pauline);
	bctbx_list_free_with_data(local_addresses, bctbx_free);
	linphone_core_manager_destroy(marie);
	linphone_core_manager_destroy(pauline);
}

static void srtp_ice_call_to_no_encryption(void) {
	LinphoneCoreManager *marie = linphone_core_manager_new("marie_rc");
	LinphoneCoreManager *pauline =
	    linphone_core_manager_new(transport_supported(LinphoneTransportTls) ? "pauline_rc" : "pauline_tcp_rc");
	bool_t call_ok;

	// important: VP8 has really poor performances with the mire camera, at least
	// on iOS - so when ever h264 is available, let's use it instead
	if (linphone_core_find_payload_type(pauline->lc, "h264", -1, -1) != NULL) {
		disable_all_video_codecs_except_one(pauline->lc, "h264");
		disable_all_video_codecs_except_one(marie->lc, "h264");
	}
	linphone_core_set_video_device(pauline->lc, liblinphone_tester_mire_id);
	linphone_core_set_video_device(marie->lc, liblinphone_tester_mire_id);

	linphone_core_enable_video_display(marie->lc, TRUE);
	linphone_core_enable_video_display(pauline->lc, TRUE);

	linphone_core_enable_video_capture(marie->lc, TRUE);
	linphone_core_enable_video_capture(pauline->lc, TRUE);

	// Marie and Pauline use the Nat Policy stored in the core
	const bctbx_list_t *accounts = linphone_core_get_account_list(marie->lc);
	for (const bctbx_list_t *account_it = accounts; account_it != NULL; account_it = account_it->next) {
		LinphoneAccount *account = (LinphoneAccount *)(bctbx_list_get_data(account_it));
		const LinphoneAccountParams *account_params = linphone_account_get_params(account);
		LinphoneAccountParams *new_account_params = linphone_account_params_clone(account_params);
		linphone_account_params_set_nat_policy(new_account_params, NULL);
		linphone_account_set_params(account, new_account_params);
		linphone_account_params_unref(new_account_params);
	}
	enable_stun_in_core(marie, TRUE, TRUE);
	linphone_core_manager_wait_for_stun_resolution(marie);

	accounts = linphone_core_get_account_list(pauline->lc);
	for (const bctbx_list_t *account_it = accounts; account_it != NULL; account_it = account_it->next) {
		LinphoneAccount *account = (LinphoneAccount *)(bctbx_list_get_data(account_it));
		const LinphoneAccountParams *account_params = linphone_account_get_params(account);
		LinphoneAccountParams *new_account_params = linphone_account_params_clone(account_params);
		linphone_account_params_set_nat_policy(new_account_params, NULL);
		linphone_account_set_params(account, new_account_params);
		linphone_account_params_unref(new_account_params);
	}
	enable_stun_in_core(pauline, TRUE, TRUE);
	linphone_core_manager_wait_for_stun_resolution(pauline);

	linphone_core_set_media_encryption(marie->lc, LinphoneMediaEncryptionSRTP);
	linphone_core_set_media_encryption(pauline->lc, LinphoneMediaEncryptionNone);

	bctbx_list_t *call_enc = NULL;
	call_enc = bctbx_list_append(call_enc, LINPHONE_INT_TO_PTR(LinphoneMediaEncryptionNone));
	linphone_core_set_supported_media_encryptions(pauline->lc, call_enc);
	bctbx_list_free(call_enc);

	BC_ASSERT_FALSE(linphone_core_is_media_encryption_supported(pauline->lc, LinphoneMediaEncryptionSRTP));

	linphone_core_set_avpf_mode(marie->lc, LinphoneAVPFEnabled);
	linphone_core_set_avpf_mode(pauline->lc, LinphoneAVPFDisabled);

	linphone_config_set_bool(linphone_core_get_config(pauline->lc), "misc", "no_avpf_for_audio", TRUE);

	BC_ASSERT_TRUE((call_ok = call(marie, pauline)));
	if (!call_ok) goto end;

	BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateHostConnection));
	wait_for_until(marie->lc, pauline->lc, NULL, 0, 2000); /*fixme to workaround a crash*/

#ifdef VIDEO_ENABLED
	if (linphone_core_video_supported(marie->lc)) {
		BC_ASSERT_TRUE(request_video(pauline, marie, TRUE));
		BC_ASSERT_TRUE(check_ice(pauline, marie, LinphoneIceStateHostConnection));
		liblinphone_tester_check_rtcp(marie, pauline);
	} else {
		ms_warning("not tested because video not available");
	}
#endif
	end_call(marie, pauline);

end:
	linphone_core_manager_destroy(pauline);
	linphone_core_manager_destroy(marie);
}

static test_t call_with_ice_tests[] = {
    TEST_ONE_TAG("Call with ICE in IPv4 with IPv6 enabled", call_with_ice_in_ipv4_with_v6_enabled, "ICE"),
    TEST_ONE_TAG("Call with ICE IPv4 to IPv6", call_with_ice_ipv4_to_ipv6, "ICE"),
    TEST_ONE_TAG("Call with ICE IPv6 to IPv4", call_with_ice_ipv6_to_ipv4, "ICE"),
    TEST_ONE_TAG("Call with ICE IPv6 to IPv6", call_with_ice_ipv6_to_ipv6, "ICE"),
    TEST_ONE_TAG("Early-media call with ICE", early_media_call_with_ice, "ICE"),
    TEST_ONE_TAG("Early-media call with ICE 2", early_media_call_with_ice_2, "ICE"),
    TEST_ONE_TAG("Audio call with ICE no matching audio codecs", audio_call_with_ice_no_matching_audio_codecs, "ICE"),
    TEST_ONE_TAG("SRTP ice call", srtp_ice_call, "ICE"), TEST_ONE_TAG("ZRTP ice call", zrtp_ice_call, "ICE"),
    TEST_ONE_TAG("ZRTP ice call with relay", zrtp_ice_call_with_relay, "ICE"),
    TEST_TWO_TAGS("DTLS SRTP ice call", dtls_srtp_ice_call, "ICE", "DTLS"),
    TEST_TWO_TAGS("DTLS ice call with relay", dtls_ice_call_with_relay, "ICE", "DTLS"),
    TEST_ONE_TAG("Call with ICE", call_with_ice, "ICE"), TEST_ONE_TAG("Call with ICE IPv6", call_with_ice_ipv6, "ICE"),
    TEST_ONE_TAG("Call with ICE without SDP", call_with_ice_no_sdp, "ICE"),
    TEST_ONE_TAG("Call with ICE (random ports)", call_with_ice_random_ports, "ICE"),
    TEST_ONE_TAG("Call with ICE (forced relay)", call_with_ice_forced_relay, "ICE"),
    TEST_ONE_TAG("Call from ICE to not ICE", ice_to_not_ice, "ICE"),
    TEST_ONE_TAG("Call from not ICE to ICE", not_ice_to_ice, "ICE"),
    TEST_ONE_TAG("Call with ICE added by reINVITE", ice_added_by_reinvite, "ICE"),
    TEST_ONE_TAG("Call with ICE and no SDP in 200 OK", call_with_early_media_ice_and_no_sdp_in_200, "ICE"),
    TEST_ONE_TAG("Call with ICE and rtcp-mux", call_with_ice_and_rtcp_mux, "ICE"),
    TEST_ONE_TAG(
        "Call with ICE and rtcp-mux without ICE re-invite", call_with_ice_and_rtcp_mux_without_reinvite, "ICE"),
    TEST_ONE_TAG("Call with ICE and rtcp-mux not accepted", call_with_ice_and_rtcp_mux_not_accepted, "ICE"),
    TEST_ONE_TAG("Call with ICE with default candidate not stun", call_with_ice_with_default_candidate_not_stun, "ICE"),
    TEST_ONE_TAG("Call with ICE with default candidate not stun and ipv4 prefered",
                 call_with_ice_with_default_candidate_not_stun_ipv4_prefered,
                 "ICE"),
    TEST_ONE_TAG(
        "Call with ICE with default default candidate", call_with_ice_with_default_candidate_relay_or_stun, "ICE"),
    TEST_ONE_TAG("Call with ICE without stun server", call_with_ice_without_stun, "ICE"),
    TEST_ONE_TAG("Call with ICE without stun server one side", call_with_ice_without_stun2, "ICE"),
    TEST_ONE_TAG(
        "Call with ICE and configured server-reflexive addresses", call_with_configured_sflrx_addresses, "ICE"),
    TEST_ONE_TAG("Call with ICE and stun server not responding", call_with_ice_stun_not_responding, "ICE"),
    TEST_ONE_TAG("Call with ICE ufrag and password set in SDP m line",
                 call_with_ice_ufrag_and_password_set_in_sdp_m_line,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE ufrag and password set in SDP m line 2",
                 call_with_ice_ufrag_and_password_set_in_sdp_m_line_2,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE ufrag and password set in SDP m line 3",
                 call_with_ice_ufrag_and_password_set_in_sdp_m_line_3,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE pause and resume with caller ice", call_paused_resumed_with_caller_ice, "ICE"),
    TEST_ONE_TAG("Call with ICE pause and resume with callee ice", call_paused_resumed_with_callee_ice, "ICE"),
    TEST_ONE_TAG("Call with ICE pause and resume with both ice", call_paused_resumed_with_both_ice, "ICE"),
    TEST_ONE_TAG("Call with ICE pause and resume with caller ice and rtcp mux",
                 call_paused_resumed_with_caller_ice_and_rtcp_mux,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE pause and resume with callee ice and rtcp mux",
                 call_paused_resumed_with_callee_ice_and_rtcp_mux,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE pause and resume with both ice and rtcp mux",
                 call_paused_resumed_with_both_ice_and_rtcp_mux,
                 "ICE"),
    TEST_TWO_TAGS("DTLS SRTP Call with ICE pause and resume with caller ice and rtcp mux",
                  dtls_srtp_call_paused_resumed_with_caller_ice_and_rtcp_mux,
                  "ICE",
                  "DTLS"),
    TEST_TWO_TAGS("DTLS SRTP Call with ICE pause and resume with callee ice and rtcp mux",
                  dtls_srtp_call_paused_resumed_with_callee_ice_and_rtcp_mux,
                  "ICE",
                  "DTLS"),
    TEST_TWO_TAGS("DTLS SRTP Call with ICE pause and resume with both ice and rtcp mux",
                  dtls_srtp_call_paused_resumed_with_both_ice_and_rtcp_mux,
                  "ICE",
                  "DTLS"),
    TEST_ONE_TAG("Call with ICE wait limit, resume while ICE never completes",
                 call_with_ice_wait_limit_resume_while_ice_never_completes,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit 0, resume while ICE never completes",
                 call_with_ice_wait_limit_0_resume_while_ice_never_completes,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, ICE completes during resuming",
                 call_with_ice_wait_limit_ice_completes_during_resuming,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, ICE completes during pausing",
                 call_with_ice_wait_limit_ice_completes_during_pausing,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, ICE completes during pausing, hold rejected",
                 call_with_ice_wait_limit_ice_completes_during_pausing_hold_rejected,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, ICE restarts before the ICE update",
                 call_with_ice_wait_limit_ice_restarts_before_ice_update,
                 "ICE"),
    TEST_ONE_TAG(
        "Call with ICE wait limit, ICE update rejected once", call_with_ice_wait_limit_ice_update_rejected_once, "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, ICE update send fails once",
                 call_with_ice_wait_limit_ice_update_send_fails_once,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, ICE update always rejected",
                 call_with_ice_wait_limit_ice_update_always_rejected,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, call ends while the timer runs",
                 call_with_ice_wait_limit_call_ends_while_timer_runs,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, call released while the timer runs",
                 call_with_ice_wait_limit_call_released_while_timer_runs,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, 491 on the resume", call_with_ice_wait_limit_491_on_resume, "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, ICE completes again while the ICE update is queued",
                 call_with_ice_wait_limit_ice_completes_again_while_update_queued,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, far-end ICE restart leaves us controlled",
                 call_with_ice_wait_limit_far_end_restart_leaves_us_controlled,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit, 491 glare on the ICE update",
                 call_with_ice_wait_limit_491_glare_on_ice_update,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit 0, 491 glare on an update",
                 call_with_ice_wait_limit_0_491_glare_on_update,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit unset, rtcp-mux turned on after ICE completed",
                 call_with_ice_wait_limit_unset_rtcp_mux_turned_on_after_ice_completed,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit unset, pause and resume with caller ice",
                 call_with_ice_wait_limit_unset_paused_resumed_with_caller_ice,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit unset, pause and resume with callee ice",
                 call_with_ice_wait_limit_unset_paused_resumed_with_callee_ice,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit unset, pause and resume with both ice",
                 call_with_ice_wait_limit_unset_paused_resumed_with_both_ice,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit unset, pause and resume with caller ice and rtcp mux",
                 call_with_ice_wait_limit_unset_paused_resumed_with_caller_ice_and_rtcp_mux,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit unset, pause and resume with callee ice and rtcp mux",
                 call_with_ice_wait_limit_unset_paused_resumed_with_callee_ice_and_rtcp_mux,
                 "ICE"),
    TEST_ONE_TAG("Call with ICE wait limit unset, pause and resume with both ice and rtcp mux",
                 call_with_ice_wait_limit_unset_paused_resumed_with_both_ice_and_rtcp_mux,
                 "ICE"),
    TEST_ONE_TAG("Call terminated during ICE re-INVITE", call_terminated_during_ice_reinvite, "ICE"),
    TEST_ONE_TAG("Call with ICE using dual-stack stun server", call_with_ice_and_dual_stack_stun_server, "ICE"),
    TEST_ONE_TAG("SRTP ice call to no encryption", srtp_ice_call_to_no_encryption, "ICE")};

test_suite_t call_with_ice_test_suite = {"Call with ICE",
                                         NULL,
                                         NULL,
                                         liblinphone_tester_before_each,
                                         liblinphone_tester_after_each,
                                         sizeof(call_with_ice_tests) / sizeof(call_with_ice_tests[0]),
                                         call_with_ice_tests,
                                         0};
