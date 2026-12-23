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

/* Tests of the STUN message parser fed with messages written by the test itself. */

#include "mediastreamer2/stun.h"
#include "mediastreamer2_tester.h"
#include "mediastreamer2_tester_private.h"
#include "ortp/ortp.h"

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
};

test_suite_t ice_test_suite = {
    "ICE", ice_tester_before_all, ice_tester_after_all, NULL, NULL, sizeof(tests) / sizeof(tests[0]), tests, 0};
