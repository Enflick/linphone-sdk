/*
 * Copyright (c) 2010-2026 Belledonne Communications SARL.
 *
 * This file is part of mediastreamer2.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * Tests of the ICE agent (src/voip/ice.c) through the public API of mediastreamer2/ice.h, when its list of local
 * candidates is full (CALL-2205).
 * The test itself plays the ICE peer with plain UDP sockets on 127.0.0.1. The agent has one local host candidate that
 * exists, the address of its RTP session on 127.0.0.1, and filler host candidates with documentation addresses
 * (192.0.2.x). So nothing depends on the addresses of the machine or on a NAT: the peer reflexive address is just what
 * the peer writes in its response.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "bctoolbox/list.h"
#include "bctoolbox/port.h"
#include "mediastreamer2/ice.h"
#include "mediastreamer2/stun.h"
#include "mediastreamer2_tester.h"
#include "mediastreamer2_tester_private.h"
#include "ortp/ortp.h"
#include "ortp/rtpsession.h"

namespace {

/* Same value as ICE_MAX_NB_CANDIDATES in ice.c. */
constexpr int kMaxCandidates = 32;
/* Same value as ICE_MAX_NB_REMOTE_CANDIDATES in ice.c. */
constexpr int kMaxRemoteCandidates = 160;
constexpr int kTimeoutMs = 5000;
constexpr int kPollIntervalUs = 5000;

constexpr const char *kLoopback = "127.0.0.1";
/* The address the peer says it sees the agent's checks coming from. */
constexpr const char *kMappedIp = "203.0.113.7";
constexpr int kMappedPort = 40000;
/* Other candidates of the peer, for the losing pair tests. */
constexpr const char *kPeerSrflxIp = "203.0.113.9";
constexpr int kPeerSrflxPort = 41000;
constexpr const char *kRelayIp = "198.51.100.20";
constexpr int kPeerRelayPort = 50000;
constexpr int kMissingRelayPort = 50002;

constexpr const char *kLocalUfrag = "localufrag";
constexpr const char *kLocalPwd = "localpasswordlocalpassword";
constexpr const char *kPeerUfrag = "peerufrag";
constexpr const char *kPeerPwd = "peerpasswordpeerpassword";
constexpr uint64_t kPeerTieBreaker = 0x0123456789abcdefULL;
/* PRIORITY of the peer's checks: a peer reflexive candidate (110) of the RTP component. */
constexpr uint32_t kPeerPriority = (110u << 24) | (65535u << 8) | (128u - ICE_RTP_COMPONENT_ID);

struct Agent {
	RtpSession *rtp = nullptr;
	OrtpEvQueue *queue = nullptr;
	IceSession *ice = nullptr;
	IceCheckList *cl = nullptr;
	IceCandidate *host = nullptr; /* The only local candidate that exists. */
	uint32_t userTs = 0;
	int peerFd = -1;
	int peerPort = 0;
	/* Another socket of the peer, whose address is not in its candidates. */
	int secondPeerFd = -1;
	int secondPeerPort = 0;
	/* The mapped address of the peer's responses. */
	const char *mappedIp = kMappedIp;
	int mappedPort = kMappedPort;

	~Agent() {
		if (ice) ice_session_destroy(ice);
		if (rtp) {
			if (queue) rtp_session_unregister_event_queue(rtp, queue);
			rtp_session_destroy(rtp);
		}
		if (queue) ortp_ev_queue_destroy(queue);
		if (peerFd >= 0) close(peerFd);
		if (secondPeerFd >= 0) close(secondPeerFd);
	}

	int localCount() const {
		return (int)bctbx_list_size(cl->local_candidates);
	}
	int remoteCount() const {
		return (int)bctbx_list_size(cl->remote_candidates);
	}
	int pairCount() const {
		return (int)bctbx_list_size(cl->pairs);
	}
	int validCount() const {
		return (int)bctbx_list_size(cl->valid_list);
	}
	IceCandidate *lastLocal() const {
		return (IceCandidate *)bctbx_list_nth_data(cl->local_candidates, localCount() - 1);
	}
	IceCandidate *lastRemote() const {
		return (IceCandidate *)bctbx_list_nth_data(cl->remote_candidates, remoteCount() - 1);
	}
	int countLocal(const char *ip, int port) const {
		int n = 0;
		for (const bctbx_list_t *it = cl->local_candidates; it != NULL; it = it->next) {
			const IceCandidate *candidate = (const IceCandidate *)it->data;
			if (candidate->taddr.port == port && strcmp(candidate->taddr.ip, ip) == 0) n++;
		}
		return n;
	}
	/* The pair whose check can succeed: from the real host candidate to the peer's socket. */
	IceCandidatePair *realPair() const {
		for (const bctbx_list_t *it = cl->pairs; it != NULL; it = it->next) {
			IceCandidatePair *pair = (IceCandidatePair *)it->data;
			if (pair->local == host && pair->remote->taddr.port == peerPort &&
			    strcmp(pair->remote->taddr.ip, kLoopback) == 0)
				return pair;
		}
		return nullptr;
	}
};

void checkCandidate(const IceCandidate *candidate, IceCandidateType type, const char *ip, int port) {
	if (!BC_ASSERT_PTR_NOT_NULL(candidate)) return;
	BC_ASSERT_EQUAL((int)candidate->type, (int)type, int, "%d");
	BC_ASSERT_STRING_EQUAL(candidate->taddr.ip, ip);
	BC_ASSERT_EQUAL(candidate->taddr.port, port, int, "%d");
	BC_ASSERT_EQUAL((int)candidate->componentID, ICE_RTP_COMPONENT_ID, int, "%d");
}

bool openPeerSocket(int &fd, int &port) {
	struct sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	socklen_t len = sizeof(addr);
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (!BC_ASSERT_TRUE(fd >= 0)) return false;
	if (!BC_ASSERT_TRUE(bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0)) return false;
	if (!BC_ASSERT_TRUE(getsockname(fd, (struct sockaddr *)&addr, &len) == 0)) return false;
	port = ntohs(addr.sin_port);
	return true;
}

/*
 * Creates an agent with nbLocal local candidates, all of the RTP component, and starts its connectivity checks with the
 * same calls as liblinphone's IceService.
 * The real host candidate is added after the fillers: all the pairs with a given remote candidate have the same
 * priority and ice.c checks the last one added first, so the first check sent is the one of the real pair.
 */
bool agentStart(Agent &a, int nbLocal, bool withPeerSrflxAndRelay, IceRole role = IR_Controlling) {
	if (!openPeerSocket(a.peerFd, a.peerPort)) return false;

	a.rtp = rtp_session_new(RTP_SESSION_SENDRECV);
	/* ICE needs the destination address of the packets received. */
	rtp_session_set_pktinfo(a.rtp, TRUE);
	if (!BC_ASSERT_TRUE(rtp_session_set_local_addr(a.rtp, kLoopback, -1, -1) == 0)) return false;
	/* No RTCP candidates: the check list completes with the RTP component alone. */
	rtp_session_enable_rtcp_mux(a.rtp, TRUE);
	a.queue = ortp_ev_queue_new();
	rtp_session_register_event_queue(a.rtp, a.queue);

	a.ice = ice_session_new();
	ice_session_set_role(a.ice, role);
	ice_session_set_local_credentials(a.ice, kLocalUfrag, kLocalPwd);
	a.cl = ice_check_list_new();
	ice_session_add_check_list(a.ice, a.cl, 0);
	ice_check_list_set_rtp_session(a.cl, a.rtp);

	/* The remote candidates come first: ice_add_remote_candidate() used to refuse them once the local list was full,
	 * and the tests must also run on such a version. */
	ice_session_set_remote_credentials(a.ice, kPeerUfrag, kPeerPwd);
	BC_ASSERT_PTR_NOT_NULL(
	    ice_add_remote_candidate(a.cl, "host", AF_INET, kLoopback, a.peerPort, ICE_RTP_COMPONENT_ID, 0, "1", TRUE));
	if (withPeerSrflxAndRelay) {
		BC_ASSERT_PTR_NOT_NULL(ice_add_remote_candidate(a.cl, "srflx", AF_INET, kPeerSrflxIp, kPeerSrflxPort,
		                                                ICE_RTP_COMPONENT_ID, 0, "2", FALSE));
		BC_ASSERT_PTR_NOT_NULL(ice_add_remote_candidate(a.cl, "relay", AF_INET, kRelayIp, kPeerRelayPort,
		                                                ICE_RTP_COMPONENT_ID, 0, "3", FALSE));
	}

	for (int i = 1; i < nbLocal; i++) {
		char ip[32];
		snprintf(ip, sizeof(ip), "192.0.2.%d", i);
		ice_add_local_candidate(a.cl, "host", AF_INET, ip, 30000 + i, ICE_RTP_COMPONENT_ID, NULL);
	}
	a.host = ice_add_local_candidate(a.cl, "host", AF_INET, kLoopback, rtp_session_get_local_port(a.rtp),
	                                 ICE_RTP_COMPONENT_ID, NULL);
	if (!BC_ASSERT_PTR_NOT_NULL(a.host)) return false;
	if (!BC_ASSERT_TRUE(a.localCount() == nbLocal)) return false;

	const IceCandidateType types[ICT_CandidateTypeMax] = {ICT_RelayedCandidate, ICT_ServerReflexiveCandidate,
	                                                      ICT_HostCandidate, ICT_CandidateInvalid};
	ice_session_compute_candidates_foundations(a.ice);
	ice_session_eliminate_redundant_candidates(a.ice);
	ice_session_set_default_candidates_types(a.ice, types);
	ice_session_choose_default_candidates(a.ice);
	ice_session_check_mismatch(a.ice);
	ice_session_start_connectivity_checks(a.ice);
	BC_ASSERT_EQUAL(a.localCount(), nbLocal, int, "%d");
	BC_ASSERT_EQUAL((int)ice_check_list_state(a.cl), (int)ICL_Running, int, "%d");
	return BC_ASSERT_PTR_NOT_NULL(a.realPair());
}

/* Reads the RTP socket and gives the STUN packets received to the ICE agent, like media_stream_iterate(). */
void agentReceive(Agent &a) {
	/* The timestamp must change, otherwise the socket is not read. */
	a.userTs += 160;
	mblk_t *m = rtp_session_recvm_with_ts(a.rtp, a.userTs);
	if (m) freemsg(m);
	OrtpEvent *ev;
	while ((ev = ortp_ev_queue_get(a.queue)) != NULL) {
		if (ortp_event_get_type(ev) == ORTP_EVENT_STUN_PACKET_RECEIVED)
			ice_handle_stun_packet(a.cl, a.rtp, ortp_event_get_data(ev));
		ortp_event_destroy(ev);
	}
}

/* Tells whether the transaction is a check sent from the real host candidate. A filler's check is sent from an address
 * that the machine does not have: depending on the OS it is not sent at all, or it reaches the peer from 127.0.0.1 like
 * the real one. Its PRIORITY is the same too, so only the transaction tells them apart. */
bool isHostCheck(const Agent &a, const UInt96 &trId) {
	for (const bctbx_list_t *it = a.cl->transaction_list; it != NULL; it = it->next) {
		const IceTransaction *transaction = (const IceTransaction *)it->data;
		if (memcmp(&transaction->transactionID, &trId, sizeof(trId)) == 0) return transaction->pair->local == a.host;
	}
	return false;
}

/* Encodes the message and sends it from one of the peer's sockets. */
void peerSend(int fd, MSStunMessage *msg, const struct sockaddr_in &to) {
	char *buf = NULL;
	size_t len = ms_stun_message_encode(msg, &buf);
	BC_ASSERT_GREATER((int)len, 20, int, "%d");
	BC_ASSERT_EQUAL((int)sendto(fd, buf, len, 0, (const struct sockaddr *)&to, sizeof(to)), (int)len, int, "%d");
	if (buf) ms_free(buf);
}

/* Sends the peer's response, built like ice_send_binding_response() does. */
void peerRespond(const Agent &a, int fd, const UInt96 &trId, const struct sockaddr_in &to) {
	char username[64];
	snprintf(username, sizeof(username), "%s:%s", kPeerUfrag, kLocalUfrag);
	MSStunMessage *response = ms_stun_binding_success_response_create();
	ms_stun_message_set_tr_id(response, trId);
	ms_stun_message_enable_message_integrity(response, TRUE);
	ms_stun_message_enable_fingerprint(response, TRUE);
	ms_stun_message_set_username(response, username);
	ms_stun_message_include_username_attribute(response, FALSE);
	ms_stun_message_set_password(response, kPeerPwd);
	ms_stun_message_set_xor_mapped_address(
	    response, ms_ip_address_to_stun_address(AF_INET, SOCK_DGRAM, a.mappedIp, a.mappedPort));
	peerSend(fd, response, to);
	ms_stun_message_destroy(response);
}

/* Reads what a socket of the peer received and answers the checks sent from the real host candidate only: filler checks
 * stay unanswered. Returns the number of checks answered, at most maxAnswers. */
int peerAnswer(const Agent &a, int fd, int maxAnswers) {
	int answers = 0;
	while (answers < maxAnswers) {
		uint8_t buf[MS_STUN_MAX_MESSAGE_SIZE];
		struct sockaddr_in from{};
		socklen_t fromlen = sizeof(from);
		ssize_t size = recvfrom(fd, buf, sizeof(buf), MSG_DONTWAIT, (struct sockaddr *)&from, &fromlen);
		if (size <= 0) break;
		MSStunMessage *request = ms_stun_message_create_from_buffer_parsing(buf, size);
		if (request == NULL) continue;
		if (ms_stun_message_is_request(request) && ms_stun_message_get_method(request) == MS_STUN_METHOD_BINDING) {
			UInt96 trId = ms_stun_message_get_tr_id(request);
			if (isHostCheck(a, trId)) {
				peerRespond(a, fd, trId, from);
				answers++;
			}
		}
		ms_stun_message_destroy(request);
	}
	return answers;
}

/* Runs the checks until the real pair's first check is answered and the agent has handled the response. The agent sends
 * nothing after that: the state left by the response can be examined. */
bool runFirstCheck(Agent &a) {
	uint64_t deadline = bctbx_get_cur_time_ms() + kTimeoutMs;
	int answers = 0;
	while (answers == 0 && bctbx_get_cur_time_ms() < deadline) {
		ice_check_list_process(a.cl, a.rtp);
		answers = peerAnswer(a, a.peerFd, 1);
		if (answers == 0) ms_usleep(kPollIntervalUs);
	}
	if (!BC_ASSERT_TRUE(answers == 1)) return false;
	while (a.validCount() == 0 && bctbx_get_cur_time_ms() < deadline) {
		agentReceive(a);
		if (a.validCount() == 0) ms_usleep(kPollIntervalUs);
	}
	return BC_ASSERT_TRUE(a.validCount() == 1);
}

/* Goes on answering the checks of the real pair (the nomination is one) until the check list completes. */
void runUntilCompleted(Agent &a) {
	uint64_t deadline = bctbx_get_cur_time_ms() + kTimeoutMs;
	while (ice_check_list_state(a.cl) == ICL_Running && bctbx_get_cur_time_ms() < deadline) {
		ice_check_list_process(a.cl, a.rtp);
		peerAnswer(a, a.peerFd, kMaxCandidates);
		agentReceive(a);
		ms_usleep(kPollIntervalUs);
	}
	BC_ASSERT_EQUAL((int)ice_check_list_state(a.cl), (int)ICL_Completed, int, "%d");
	BC_ASSERT_EQUAL((int)ice_session_state(a.ice), (int)IS_Completed, int, "%d");
}

/* Checks the only entry of the valid list. */
void checkValidPair(const Agent &a, const IceCandidate *local) {
	BC_ASSERT_EQUAL(a.validCount(), 1, int, "%d");
	const IceValidCandidatePair *entry = (const IceValidCandidatePair *)bctbx_list_nth_data(a.cl->valid_list, 0);
	if (!BC_ASSERT_PTR_NOT_NULL(entry)) return;
	BC_ASSERT_PTR_EQUAL(entry->valid->local, local);
	checkCandidate(entry->valid->remote, ICT_HostCandidate, kLoopback, a.peerPort);
	BC_ASSERT_PTR_EQUAL(entry->generated_from, a.realPair());
}

void checkSelectedPair(const Agent &a, const IceCandidate *local, IceCandidateType remoteType, int remotePort) {
	IceCandidate *rtp = nullptr;
	IceCandidate *rtcp = nullptr;
	if (BC_ASSERT_TRUE(ice_check_list_selected_valid_remote_candidate(a.cl, &rtp, &rtcp)))
		checkCandidate(rtp, remoteType, kLoopback, remotePort);
	rtp = nullptr;
	if (BC_ASSERT_TRUE(ice_check_list_selected_valid_local_candidate(a.cl, &rtp, NULL)))
		BC_ASSERT_PTR_EQUAL(rtp, local);
	/* The media are sent from the base, whatever the local candidate of the valid pair is. */
	rtp = nullptr;
	if (BC_ASSERT_TRUE(ice_check_list_selected_valid_local_base_candidate(a.cl, &rtp, NULL)))
		BC_ASSERT_PTR_EQUAL(rtp, a.host);
}

/* Runs the checks until the one of the real pair is in progress (not answered). A losing pair with that remote
 * candidate is then kept in the list of losing pairs, to wait for the check. */
bool runUntilCheckInProgress(Agent &a) {
	uint64_t deadline = bctbx_get_cur_time_ms() + kTimeoutMs;
	while (a.realPair()->state != ICP_InProgress && bctbx_get_cur_time_ms() < deadline) {
		ice_check_list_process(a.cl, a.rtp);
		ms_usleep(kPollIntervalUs);
	}
	return BC_ASSERT_TRUE(a.realPair()->state == ICP_InProgress);
}

/* Sends the agent a check with USE-CANDIDATE from the second socket of the peer, built like ice_send_binding_request()
 * does, and waits for the response. The agent sends it after having handled the whole request, and even if it refuses
 * the new remote candidate. It sends nothing else here: the state left by the request can be examined. */
bool nominateFromSecondSocket(Agent &a) {
	struct sockaddr_in to{};
	to.sin_family = AF_INET;
	to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	to.sin_port = htons((uint16_t)rtp_session_get_local_port(a.rtp));

	char username[64];
	snprintf(username, sizeof(username), "%s:%s", kLocalUfrag, kPeerUfrag);
	MSStunMessage *request = ms_stun_binding_request_create();
	UInt96 trId = ms_stun_message_get_tr_id(request);
	ms_stun_message_set_username(request, username);
	ms_stun_message_set_password(request, kLocalPwd);
	ms_stun_message_enable_message_integrity(request, TRUE);
	ms_stun_message_enable_fingerprint(request, TRUE);
	ms_stun_message_set_priority(request, kPeerPriority);
	ms_stun_message_enable_use_candidate(request, TRUE);
	ms_stun_message_set_ice_controlling(request, kPeerTieBreaker);
	peerSend(a.secondPeerFd, request, to);
	ms_stun_message_destroy(request);

	uint64_t deadline = bctbx_get_cur_time_ms() + kTimeoutMs;
	bool answered = false;
	while (!answered && bctbx_get_cur_time_ms() < deadline) {
		agentReceive(a);
		uint8_t buf[MS_STUN_MAX_MESSAGE_SIZE];
		ssize_t size = recv(a.secondPeerFd, buf, sizeof(buf), MSG_DONTWAIT);
		if (size <= 0) {
			ms_usleep(kPollIntervalUs);
			continue;
		}
		MSStunMessage *response = ms_stun_message_create_from_buffer_parsing(buf, size);
		if (response == NULL) continue;
		UInt96 responseTrId = ms_stun_message_get_tr_id(response);
		answered = ms_stun_message_is_success_response(response) && memcmp(&responseTrId, &trId, sizeof(trId)) == 0;
		ms_stun_message_destroy(response);
	}
	return BC_ASSERT_TRUE(answered);
}

} // namespace

/*
 * The local candidates list is full when the response to the first check says that the agent is behind a NAT. The peer
 * reflexive candidate can't be added: the pair that was checked must become the valid pair and ICE must complete with
 * it. Without the fix the agent dereferences the NULL candidate returned by ice_add_local_candidate().
 */
static void peer_reflexive_candidate_with_full_list(void) {
	Agent a;
	if (!agentStart(a, kMaxCandidates, false)) return;
	if (!runFirstCheck(a)) return;

	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	BC_ASSERT_EQUAL(a.countLocal(kMappedIp, kMappedPort), 0, int, "%d");
	BC_ASSERT_EQUAL((int)a.realPair()->state, (int)ICP_Succeeded, int, "%d");
	checkCandidate(a.host, ICT_HostCandidate, kLoopback, rtp_session_get_local_port(a.rtp));
	checkValidPair(a, a.host);

	runUntilCompleted(a);
	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	checkValidPair(a, a.host);
	checkSelectedPair(a, a.host, ICT_HostCandidate, a.peerPort);
}

/*
 * Same as above with one free slot: the peer reflexive candidate is added and is the local candidate of the valid pair.
 * Passes with and without the fix: it guards the behaviour when the list is not full.
 */
static void peer_reflexive_candidate_with_one_free_slot(void) {
	Agent a;
	if (!agentStart(a, kMaxCandidates - 1, false)) return;
	if (!runFirstCheck(a)) return;

	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	const IceCandidate *prflx = a.lastLocal();
	checkCandidate(prflx, ICT_PeerReflexiveCandidate, kMappedIp, kMappedPort);
	BC_ASSERT_PTR_EQUAL(prflx->base, a.host);
	BC_ASSERT_GREATER((int)strlen(prflx->foundation), 1, int, "%d");
	BC_ASSERT_EQUAL((int)a.realPair()->state, (int)ICP_Succeeded, int, "%d");
	checkValidPair(a, prflx);

	runUntilCompleted(a);
	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	checkValidPair(a, prflx);
	checkSelectedPair(a, prflx, ICT_HostCandidate, a.peerPort);
}

/*
 * The peer's offer selects a pair whose local address is unknown to the agent, but is the address of a candidate of the
 * peer: ice_add_losing_pair() takes it for a relay added by a proxy server and adds it to the local candidates. The
 * list is full, so there is no candidate to make a pair with: nothing must change. Without the fix the agent
 * dereferences the NULL candidate returned by ice_add_local_candidate().
 */
static void losing_pair_with_missing_relay_and_full_list(void) {
	Agent a;
	if (!agentStart(a, kMaxCandidates, true)) return;
	if (!runUntilCheckInProgress(a)) return;

	int pairs = a.pairCount();
	ice_add_losing_pair(a.cl, ICE_RTP_COMPONENT_ID, AF_INET, kRelayIp, kMissingRelayPort, AF_INET, kLoopback,
	                    a.peerPort);

	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	BC_ASSERT_EQUAL(a.countLocal(kRelayIp, kMissingRelayPort), 0, int, "%d");
	BC_ASSERT_EQUAL(ice_session_nb_losing_pairs(a.ice), 0, int, "%d");
	BC_ASSERT_EQUAL(a.pairCount(), pairs, int, "%d");
}

/*
 * Same as above with one free slot: the relay candidate and its pair are added, and the pair waits for the check in
 * progress with the same remote candidate. Passes with and without the fix.
 */
static void losing_pair_with_missing_relay_and_one_free_slot(void) {
	Agent a;
	if (!agentStart(a, kMaxCandidates - 1, true)) return;
	if (!runUntilCheckInProgress(a)) return;

	int pairs = a.pairCount();
	ice_add_losing_pair(a.cl, ICE_RTP_COMPONENT_ID, AF_INET, kRelayIp, kMissingRelayPort, AF_INET, kLoopback,
	                    a.peerPort);

	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	const IceCandidate *relay = a.lastLocal();
	checkCandidate(relay, ICT_RelayedCandidate, kRelayIp, kMissingRelayPort);
	BC_ASSERT_GREATER((int)strlen(relay->foundation), 1, int, "%d");
	BC_ASSERT_EQUAL(a.pairCount(), pairs + 1, int, "%d");
	const IceCandidatePair *pair = (const IceCandidatePair *)bctbx_list_nth_data(a.cl->pairs, a.pairCount() - 1);
	if (BC_ASSERT_PTR_NOT_NULL(pair)) {
		BC_ASSERT_PTR_EQUAL(pair->local, relay);
		checkCandidate(pair->remote, ICT_HostCandidate, kLoopback, a.peerPort);
	}
	BC_ASSERT_EQUAL(ice_session_nb_losing_pairs(a.ice), 1, int, "%d");
	BC_ASSERT_PTR_EQUAL(bctbx_list_nth_data(a.cl->losing_pairs, 0), pair);
}

/*
 * The agent is controlled and its local candidates list is full. The peer nominates a pair with a check from an address
 * that is not in its candidates (a new NAT mapping): the agent must learn that remote candidate, check it and complete
 * with it. Without the fix the remote candidate is refused because of the size of the local list, the nomination is
 * lost and the check list never completes.
 */
static void nomination_from_new_address_with_full_list(void) {
	Agent a;
	if (!openPeerSocket(a.secondPeerFd, a.secondPeerPort)) return;
	if (!agentStart(a, kMaxCandidates, false, IR_Controlled)) return;
	/* No NAT on the agent's side: this test is not about a local peer reflexive candidate. */
	a.mappedIp = kLoopback;
	a.mappedPort = rtp_session_get_local_port(a.rtp);
	if (!runFirstCheck(a)) return;

	checkValidPair(a, a.host);
	BC_ASSERT_EQUAL(a.remoteCount(), 1, int, "%d");
	BC_ASSERT_EQUAL((int)ice_check_list_state(a.cl), (int)ICL_Running, int, "%d");

	if (!nominateFromSecondSocket(a)) return;
	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	BC_ASSERT_EQUAL(a.remoteCount(), 2, int, "%d");
	if (a.remoteCount() != 2) return;
	const IceCandidate *prflx = a.lastRemote();
	checkCandidate(prflx, ICT_PeerReflexiveCandidate, kLoopback, a.secondPeerPort);
	BC_ASSERT_EQUAL(prflx->priority, kPeerPriority, uint32_t, "%u");
	/* The nomination waits for the agent's own check of the new pair. */
	BC_ASSERT_EQUAL((int)ice_check_list_state(a.cl), (int)ICL_Running, int, "%d");

	uint64_t deadline = bctbx_get_cur_time_ms() + kTimeoutMs;
	int answers = 0;
	while (answers == 0 && bctbx_get_cur_time_ms() < deadline) {
		ice_check_list_process(a.cl, a.rtp);
		answers = peerAnswer(a, a.secondPeerFd, 1);
		if (answers == 0) ms_usleep(kPollIntervalUs);
	}
	BC_ASSERT_EQUAL(answers, 1, int, "%d");
	if (answers != 1) return;

	runUntilCompleted(a);
	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
	BC_ASSERT_EQUAL(a.remoteCount(), 2, int, "%d");
	BC_ASSERT_EQUAL(a.validCount(), 2, int, "%d");
	checkSelectedPair(a, a.host, ICT_PeerReflexiveCandidate, a.secondPeerPort);
}

/*
 * The remote candidates have their own limit, whatever the size of the local list: 160 are kept and the next one is
 * refused. Without the fix they are all refused as soon as the local list is full.
 */
static void remote_candidate_limit_with_full_list(void) {
	Agent a;
	if (!agentStart(a, kMaxCandidates, false)) return;
	BC_ASSERT_EQUAL(a.remoteCount(), 1, int, "%d");

	int refused = 0;
	for (int i = 1; i < kMaxRemoteCandidates; i++) {
		if (ice_add_remote_candidate(a.cl, "prflx", AF_INET, kPeerSrflxIp, 20000 + i, ICE_RTP_COMPONENT_ID,
		                             kPeerPriority, "4", FALSE) == NULL)
			refused++;
	}
	BC_ASSERT_EQUAL(refused, 0, int, "%d");
	BC_ASSERT_EQUAL(a.remoteCount(), kMaxRemoteCandidates, int, "%d");

	BC_ASSERT_PTR_NULL(ice_add_remote_candidate(a.cl, "prflx", AF_INET, kPeerSrflxIp, 20000 + kMaxRemoteCandidates,
	                                            ICE_RTP_COMPONENT_ID, kPeerPriority, "4", FALSE));
	BC_ASSERT_EQUAL(a.remoteCount(), kMaxRemoteCandidates, int, "%d");
	BC_ASSERT_EQUAL(a.localCount(), kMaxCandidates, int, "%d");
}

static int tester_before_all(void) {
	ortp_init();
	return 0;
}

static int tester_after_all(void) {
	ortp_exit();
	return 0;
}

static test_t tests[] = {
    TEST_NO_TAG("Peer reflexive candidate with a full candidate list", peer_reflexive_candidate_with_full_list),
    TEST_NO_TAG("Peer reflexive candidate with one free candidate slot", peer_reflexive_candidate_with_one_free_slot),
    TEST_NO_TAG("Losing pair with a missing relay candidate and a full candidate list",
                losing_pair_with_missing_relay_and_full_list),
    TEST_NO_TAG("Losing pair with a missing relay candidate and one free candidate slot",
                losing_pair_with_missing_relay_and_one_free_slot),
    TEST_NO_TAG("Nomination from a new address with a full candidate list", nomination_from_new_address_with_full_list),
    TEST_NO_TAG("Remote candidate limit with a full candidate list", remote_candidate_limit_with_full_list),
};

test_suite_t ice_test_suite = {"ICE", tester_before_all, tester_after_all, NULL, NULL, sizeof(tests) / sizeof(tests[0]),
                               tests};
