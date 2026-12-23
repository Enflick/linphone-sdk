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
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/* Tests of the STUN message parser and of the ICE check list, fed with messages written by the test itself. */

#include "mediastreamer2/ice.h"
#include "mediastreamer2/stun.h"
#include "mediastreamer2_tester.h"
#include "mediastreamer2_tester_private.h"
#include "ortp/ortp.h"

#define PEER_IP "127.0.0.1"
#define PEER_PORT 40000
#define LOCAL_UFRAG "localfrag"
#define LOCAL_PWD "localpassword0123456789"

typedef struct {
	uint8_t data[256];
	size_t size;
} StunBuffer;

static void stun_buffer_update_length(StunBuffer *b) {
	b->data[2] = (uint8_t)((b->size - 20) >> 8);
	b->data[3] = (uint8_t)(b->size - 20);
}

static void stun_buffer_add(StunBuffer *b, const void *data, size_t size) {
	if (size > 0) memcpy(b->data + b->size, data, size);
	b->size += size;
	stun_buffer_update_length(b);
}

static void stun_buffer_init(StunBuffer *b, uint32_t tag) {
	const uint8_t header[16] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xa4, 0x42, 'i', 'c', 'e', 't', 'e', 's', 't', '-'};
	memset(b, 0, sizeof(*b));
	b->size = sizeof(header) + sizeof(tag);
	memcpy(b->data, header, sizeof(header));
	memcpy(b->data + sizeof(header), &tag, sizeof(tag));
}

/* Adds an attribute with the given value, not padded. */
static void stun_buffer_add_attribute(StunBuffer *b, uint16_t type, const void *value, uint16_t length) {
	const uint8_t header[4] = {(uint8_t)(type >> 8), (uint8_t)type, (uint8_t)(length >> 8), (uint8_t)length};
	stun_buffer_add(b, header, sizeof(header));
	stun_buffer_add(b, value, length);
}

/* Parses a copy of the message that has exactly its size, and tells whether it is accepted. */
static bool_t stun_buffer_is_parsed(const StunBuffer *b) {
	uint8_t *copy = ms_malloc(b->size);
	MSStunMessage *msg;
	memcpy(copy, b->data, b->size);
	msg = ms_stun_message_create_from_buffer_parsing(copy, (ssize_t)b->size);
	ms_free(copy);
	if (msg == NULL) return FALSE;
	ms_stun_message_destroy(msg);
	return TRUE;
}

static void stun_message_parsing(void) {
	const uint8_t ipv4[8] = {0, MS_STUN_ADDR_FAMILY_IPV4, 0x12, 0x34, 192, 0, 2, 1};
	const uint8_t ipv6[20] = {0, MS_STUN_ADDR_FAMILY_IPV6, 0x12, 0x34, 0x20, 0x01, 0x0d, 0xb8};
	const uint8_t integrity[MS_STUN_MESSAGE_INTEGRITY_LENGTH] = {0};
	const uint8_t zeros[8] = {0};
	uint8_t address[20];
	StunBuffer b;

	/* Well formed messages. */
	stun_buffer_init(&b, 0);
	BC_ASSERT_TRUE(stun_buffer_is_parsed(&b));
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_USERNAME, "a:b", 3);
	stun_buffer_add(&b, zeros, 1);
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_XOR_MAPPED_ADDRESS, ipv4, sizeof(ipv4));
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_MAPPED_ADDRESS, ipv6, sizeof(ipv6));
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_MESSAGE_INTEGRITY, integrity, sizeof(integrity));
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_FINGERPRINT, zeros, 4);
	BC_ASSERT_TRUE(stun_buffer_is_parsed(&b));

	/* The message ends inside an attribute header. */
	stun_buffer_init(&b, 0);
	stun_buffer_add(&b, zeros, 2);
	BC_ASSERT_FALSE(stun_buffer_is_parsed(&b));

	/* The message ends before the padding of its last attribute. */
	stun_buffer_init(&b, 0);
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_USERNAME, "a:bcd", 5);
	BC_ASSERT_FALSE(stun_buffer_is_parsed(&b));

	/* Address family not matching the length of the attribute, or unknown. */
	memcpy(address, ipv4, sizeof(ipv4));
	address[1] = MS_STUN_ADDR_FAMILY_IPV6;
	stun_buffer_init(&b, 0);
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_XOR_MAPPED_ADDRESS, address, 8);
	BC_ASSERT_FALSE(stun_buffer_is_parsed(&b));
	memcpy(address, ipv6, sizeof(ipv6));
	address[1] = MS_STUN_ADDR_FAMILY_IPV4;
	stun_buffer_init(&b, 0);
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_XOR_MAPPED_ADDRESS, address, 20);
	BC_ASSERT_FALSE(stun_buffer_is_parsed(&b));
	address[1] = 0;
	stun_buffer_init(&b, 0);
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_XOR_MAPPED_ADDRESS, address, 8);
	BC_ASSERT_FALSE(stun_buffer_is_parsed(&b));

	/* MESSAGE-INTEGRITY is always 20 bytes long. */
	stun_buffer_init(&b, 0);
	stun_buffer_add_attribute(&b, MS_STUN_ATTR_MESSAGE_INTEGRITY, integrity, 4);
	BC_ASSERT_FALSE(stun_buffer_is_parsed(&b));
}

typedef struct {
	IceSession *session;
	IceCheckList *cl;
	RtpSession *rtp_session;
	struct sockaddr_storage local_addr;
} IceContext;

static void ice_context_init(IceContext *ctx) {
	struct addrinfo *ai;
	int port;

	ctx->rtp_session = rtp_session_new(RTP_SESSION_SENDRECV);
	rtp_session_set_local_addr(ctx->rtp_session, "127.0.0.1", -1, -1);
	port = rtp_session_get_local_port(ctx->rtp_session);
	ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_DGRAM, "127.0.0.1", port);
	memset(&ctx->local_addr, 0, sizeof(ctx->local_addr));
	memcpy(&ctx->local_addr, ai->ai_addr, ai->ai_addrlen);
	bctbx_freeaddrinfo(ai);

	ctx->session = ice_session_new();
	ctx->cl = ice_check_list_new();
	ice_check_list_set_rtp_session(ctx->cl, ctx->rtp_session);
	ice_session_add_check_list(ctx->session, ctx->cl, 0);
	ice_session_set_local_credentials(ctx->session, LOCAL_UFRAG, LOCAL_PWD);
	ice_session_set_remote_credentials(ctx->session, "remotefrag", "remotepassword0123456789");
	ice_add_local_candidate(ctx->cl, "host", AF_INET, "127.0.0.1", port, 1, NULL);
	ice_add_remote_candidate(ctx->cl, "host", AF_INET, PEER_IP, PEER_PORT, 1, 2130706431u, "1", TRUE);
	ice_session_compute_candidates_foundations(ctx->session);
	ice_session_choose_default_candidates(ctx->session);
	ice_session_start_connectivity_checks(ctx->session);
}

static void ice_context_uninit(IceContext *ctx) {
	ice_session_destroy(ctx->session);
	rtp_session_destroy(ctx->rtp_session);
}

/* Handles the message as if it was received from the given port of the peer. */
static void ice_context_receive(IceContext *ctx, const StunBuffer *b, int port) {
	OrtpEvent *ev = ortp_event_new(ORTP_EVENT_STUN_PACKET_RECEIVED);
	OrtpEventData *data = ortp_event_get_data(ev);
	struct addrinfo *ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_DGRAM, PEER_IP, port);

	data->packet = allocb(b->size, 0);
	memcpy(data->packet->b_wptr, b->data, b->size);
	data->packet->b_wptr += b->size;
	ortp_sockaddr_to_recvaddr((struct sockaddr *)&ctx->local_addr, &data->packet->recv_addr);
	memcpy(&data->source_addr, ai->ai_addr, ai->ai_addrlen);
	data->source_addrlen = (socklen_t)ai->ai_addrlen;
	data->info.socket_type = OrtpRTPSocket;
	bctbx_freeaddrinfo(ai);
	ice_handle_stun_packet(ctx->cl, ctx->rtp_session, data);
	ortp_event_destroy(ev);
}

/* Writes a binding request, whose MESSAGE-INTEGRITY is computed with the password, and returns its place. */
static uint8_t *binding_request_init(StunBuffer *b, uint32_t tag, const char *username, const char *pwd) {
	const uint8_t zeros[MS_STUN_MESSAGE_INTEGRITY_LENGTH] = {0};
	size_t size;
	char *hmac;

	stun_buffer_init(b, tag);
	stun_buffer_add_attribute(b, MS_STUN_ATTR_USERNAME, username, (uint16_t)strlen(username));
	stun_buffer_add(b, zeros, (4 - (strlen(username) % 4)) % 4);
	stun_buffer_add_attribute(b, MS_ICE_ATTR_PRIORITY, zeros, 4);
	stun_buffer_add_attribute(b, MS_ICE_ATTR_ICE_CONTROLLED, zeros, 8);
	size = b->size;
	stun_buffer_add_attribute(b, MS_STUN_ATTR_MESSAGE_INTEGRITY, zeros, sizeof(zeros));
	hmac = ms_stun_calculate_integrity_short_term((const char *)b->data, size, pwd);
	memcpy(b->data + size + 4, hmac, MS_STUN_MESSAGE_INTEGRITY_LENGTH);
	ms_free(hmac);
	stun_buffer_add_attribute(b, MS_STUN_ATTR_FINGERPRINT, zeros, 4);
	return b->data + size + 4;
}

/* Every accepted binding request comes from a new port, hence adds a peer reflexive candidate. */
static void ice_binding_request_credentials(void) {
	IceContext ctx;
	StunBuffer b;
	uint8_t *integrity;
	uint32_t tag;

	ice_context_init(&ctx);
	BC_ASSERT_EQUAL((int)bctbx_list_size(ctx.cl->remote_candidates), 1, int, "%d");

	binding_request_init(&b, 1, LOCAL_UFRAG ":remotefrag", "anotherpassword");
	ice_context_receive(&ctx, &b, PEER_PORT + 1);
	BC_ASSERT_EQUAL((int)bctbx_list_size(ctx.cl->remote_candidates), 1, int, "%d");

	/* The whole MESSAGE-INTEGRITY is compared, even when it has a zero byte. */
	for (tag = 2; tag < 100000; tag++) {
		integrity = binding_request_init(&b, tag, LOCAL_UFRAG ":remotefrag", LOCAL_PWD);
		if (integrity[0] == 0) break;
	}
	BC_ASSERT_EQUAL(integrity[0], 0, int, "%d");
	integrity[1] ^= 0xff;
	ice_context_receive(&ctx, &b, PEER_PORT + 2);
	BC_ASSERT_EQUAL((int)bctbx_list_size(ctx.cl->remote_candidates), 1, int, "%d");

	/* The first part of the username is the whole local ufrag. */
	binding_request_init(&b, 1, ":remotefrag", LOCAL_PWD);
	ice_context_receive(&ctx, &b, PEER_PORT + 3);
	binding_request_init(&b, 1, "local:remotefrag", LOCAL_PWD);
	ice_context_receive(&ctx, &b, PEER_PORT + 4);
	binding_request_init(&b, 1, LOCAL_UFRAG "s:remotefrag", LOCAL_PWD);
	ice_context_receive(&ctx, &b, PEER_PORT + 5);
	BC_ASSERT_EQUAL((int)bctbx_list_size(ctx.cl->remote_candidates), 1, int, "%d");

	/* The right credentials, with the same MESSAGE-INTEGRITY as above. */
	binding_request_init(&b, tag, LOCAL_UFRAG ":remotefrag", LOCAL_PWD);
	ice_context_receive(&ctx, &b, PEER_PORT + 6);
	BC_ASSERT_EQUAL((int)bctbx_list_size(ctx.cl->remote_candidates), 2, int, "%d");

	ice_context_uninit(&ctx);
}

static void ice_unknown_candidate_type(void) {
	IceContext ctx;

	ice_context_init(&ctx);
	BC_ASSERT_PTR_NULL(ice_add_remote_candidate(ctx.cl, "unknown", AF_INET, "192.0.2.1", 5000, 1, 1, "2", FALSE));
	BC_ASSERT_PTR_NULL(ice_add_local_candidate(ctx.cl, "unknown", AF_INET, "192.0.2.1", 5000, 1, NULL));
	BC_ASSERT_EQUAL((int)bctbx_list_size(ctx.cl->remote_candidates), 1, int, "%d");
	BC_ASSERT_EQUAL((int)bctbx_list_size(ctx.cl->local_candidates), 1, int, "%d");
	ice_context_uninit(&ctx);
}

static void ice_remote_credentials_removed(void) {
	IceContext ctx;

	ice_context_init(&ctx);
	BC_ASSERT_FALSE(ice_session_remote_credentials_changed(ctx.session, "remotefrag", "remotepassword0123456789"));
	BC_ASSERT_TRUE(ice_session_remote_credentials_changed(ctx.session, NULL, NULL));
	ice_context_uninit(&ctx);
}

static int ice_tester_before_all(void) {
	ortp_init();
	return 0;
}

static int ice_tester_after_all(void) {
	ortp_exit();
	return 0;
}

static test_t tests[] = {
    TEST_NO_TAG("STUN message parsing", stun_message_parsing),
    TEST_NO_TAG("ICE binding request credentials", ice_binding_request_credentials),
    TEST_NO_TAG("ICE candidate with an unknown type", ice_unknown_candidate_type),
    TEST_NO_TAG("ICE remote credentials removed from the session", ice_remote_credentials_removed),
};

test_suite_t ice_test_suite = {
    "ICE", ice_tester_before_all, ice_tester_after_all, NULL, NULL, sizeof(tests) / sizeof(tests[0]), tests, 0};
