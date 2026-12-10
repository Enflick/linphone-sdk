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
 * Tests of the TCP/TLS TURN client (src/voip/turn_tcp.cpp) through the public API of mediastreamer2/stun.h.
 * The test itself plays the TURN server with plain sockets on 127.0.0.1, so that it controls exactly when the
 * client's connection can complete.
 *
 * To hold the connection back, a TCP socket is bound to a port without listen(): connections to it are refused
 * (the client closes and retries every 500 ms) and the port stays reserved. listen() is called later on the same
 * socket to let the client connect.
 */

#include <cerrno>
#include <cstring>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "bctoolbox/crypto.h"
#include "mediastreamer2/stun.h"
#include "mediastreamer2_tester.h"
#include "mediastreamer2_tester_private.h"
#include "ortp/ortp.h"
#include "ortp/rtpsession.h"

namespace {

constexpr size_t kPacketSize = 28;
constexpr int kReadTimeoutMs = 3000;
/* Same value as flowControlMaxTime in turn_tcp.cpp: queued packets older than this are purged. */
constexpr int kFlowControlMaxTimeMs = 3000;

/* A STUN Allocate request with a REQUESTED-TRANSPORT attribute, 28 bytes (already 4-byte aligned, so the client's
 * padding doesn't change it). The transaction id carries a tag so that two packets can be told apart. */
void makeAllocate(uint8_t out[kPacketSize], uint8_t tag) {
	const uint8_t header[] = {0x00, 0x03, 0x00, 0x08, 0x21, 0x12, 0xa4, 0x42, 'C', 'A', 'L', 'L', '1', '9', '7', '4'};
	memcpy(out, header, sizeof(header));
	memset(out + 16, tag, 4);
	const uint8_t attribute[] = {0x00, 0x19, 0x00, 0x04, 0x11, 0x00, 0x00, 0x00};
	memcpy(out + 20, attribute, sizeof(attribute));
}

/* Binds a TCP socket on 127.0.0.1 without listening: connections to it are refused until listenAndAccept(). */
int reservePort(int *port) {
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) return -1;
	struct sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = 0;
	socklen_t len = sizeof(addr);
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
		close(fd);
		return -1;
	}
	*port = ntohs(addr.sin_port);
	return fd;
}

int listenAndAccept(int fd, int timeoutMs) {
	if (listen(fd, 4) != 0) return -1;
	struct pollfd pfd{};
	pfd.fd = fd;
	pfd.events = POLLIN;
	if (poll(&pfd, 1, timeoutMs) != 1) return -1;
	return accept(fd, NULL, NULL);
}

/* Reads exactly len bytes, or returns the number of bytes read when the timeout expires or the peer closes. */
size_t readExact(int fd, uint8_t *buf, size_t len, int timeoutMs) {
	size_t got = 0;
	uint64_t deadline = bctbx_get_cur_time_ms() + (uint64_t)timeoutMs;
	while (got < len) {
		uint64_t now = bctbx_get_cur_time_ms();
		if (now >= deadline) break;
		struct pollfd pfd{};
		pfd.fd = fd;
		pfd.events = POLLIN;
		if (poll(&pfd, 1, (int)(deadline - now)) != 1) break;
		ssize_t r = recv(fd, buf + got, len - got, 0);
		if (r <= 0) break;
		got += (size_t)r;
	}
	return got;
}

struct Client {
	RtpSession *session = nullptr;
	MSTurnContext *context = nullptr;
	MSTurnTCPClient *client = nullptr;
	struct sockaddr_in serverAddr{};
};

void clientCreate(Client &c, int port, bool useSsl) {
	c.session = rtp_session_new(RTP_SESSION_SENDRECV);
	c.context = ms_turn_context_new(MS_TURN_CONTEXT_TYPE_RTP, c.session);
	ms_turn_context_set_cn(c.context, "localhost");
	c.serverAddr.sin_family = AF_INET;
	c.serverAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	c.serverAddr.sin_port = htons((uint16_t)port);
	ms_turn_context_set_server_addr(c.context, (struct sockaddr *)&c.serverAddr, sizeof(c.serverAddr));
	/* NULL root certificate path: the TLS client does not verify the server certificate. */
	c.client = ms_turn_tcp_client_new(c.context, useSsl, NULL);
	ms_turn_tcp_client_connect(c.client);
}

int clientSend(Client &c, const uint8_t *data, size_t len) {
	mblk_t *m = allocb(len, 0);
	memcpy(m->b_wptr, data, len);
	m->b_wptr += len;
	int ret = ms_turn_tcp_client_sendto(c.client, m, 0, (struct sockaddr *)&c.serverAddr, sizeof(c.serverAddr));
	freemsg(m);
	return ret;
}

/* Returns the time the client destruction took, in ms. */
uint64_t clientDestroy(Client &c) {
	uint64_t start = bctbx_get_cur_time_ms();
	if (c.client) ms_turn_tcp_client_destroy(c.client);
	uint64_t elapsed = bctbx_get_cur_time_ms() - start;
	if (c.context) ms_turn_context_destroy(c.context);
	if (c.session) rtp_session_destroy(c.session);
	c = Client();
	return elapsed;
}

} // namespace

/*
 * The client is created for a port that refuses connections, so its first connect() fails and it waits 500 ms before
 * retrying. The packet is queued right after ms_turn_tcp_client_connect(), like ICE queues its first Allocate. No
 * listener exists until after the packet was queued and 300 ms have passed, so the connection cannot be ready when the
 * packet is queued: without the fix the send thread pops the packet at once and discards it because mReady is false,
 * and nothing ever reaches the server. The packet is younger than flowControlMaxTime when the connection completes,
 * so with the fix it must arrive intact.
 */
static void packet_queued_before_connect_is_sent(void) {
	int port = 0;
	int listenFd = reservePort(&port);
	if (!BC_ASSERT_TRUE(listenFd >= 0)) return;

	Client c;
	clientCreate(c, port, false);
	uint8_t packet[kPacketSize];
	makeAllocate(packet, 0xA1);
	BC_ASSERT_EQUAL(clientSend(c, packet, sizeof(packet)), (int)kPacketSize, int, "%d");

	ms_usleep(300000);

	int conn = listenAndAccept(listenFd, kReadTimeoutMs);
	BC_ASSERT_GREATER(conn, 0, int, "%d");
	if (conn >= 0) {
		uint8_t received[kPacketSize] = {0};
		size_t got = readExact(conn, received, sizeof(received), kReadTimeoutMs);
		BC_ASSERT_EQUAL((int)got, (int)kPacketSize, int, "%d");
		BC_ASSERT_TRUE(memcmp(received, packet, kPacketSize) == 0);
	}

	clientDestroy(c);
	if (conn >= 0) close(conn);
	close(listenFd);
}

/*
 * Packet A is queued while the port refuses connections, and the port keeps refusing for longer than
 * flowControlMaxTime: A must be purged by its age, not sent late. Once the client is connected and has drained its
 * queue, packet B is queued: B must be the first thing the server receives. Passes with and without the fix (without
 * it, A is discarded when queued); it guards the age purge.
 */
static void packet_queued_too_long_is_purged(void) {
	int port = 0;
	int listenFd = reservePort(&port);
	if (!BC_ASSERT_TRUE(listenFd >= 0)) return;

	Client c;
	clientCreate(c, port, false);
	uint8_t packetA[kPacketSize], packetB[kPacketSize];
	makeAllocate(packetA, 0xAA);
	makeAllocate(packetB, 0xBB);
	BC_ASSERT_EQUAL(clientSend(c, packetA, sizeof(packetA)), (int)kPacketSize, int, "%d");

	ms_usleep((kFlowControlMaxTimeMs + 500) * 1000);

	int conn = listenAndAccept(listenFd, kReadTimeoutMs);
	BC_ASSERT_GREATER(conn, 0, int, "%d");
	if (conn >= 0) {
		/* Let the client finish connecting and purge A before B is queued (a purge drains the whole queue). */
		ms_usleep(1000000);
		BC_ASSERT_EQUAL(clientSend(c, packetB, sizeof(packetB)), (int)kPacketSize, int, "%d");
		uint8_t received[kPacketSize] = {0};
		size_t got = readExact(conn, received, sizeof(received), kReadTimeoutMs);
		BC_ASSERT_EQUAL((int)got, (int)kPacketSize, int, "%d");
		BC_ASSERT_TRUE(memcmp(received, packetB, kPacketSize) == 0);
		BC_ASSERT_FALSE(memcmp(received, packetA, kPacketSize) == 0);
		/* Nothing else must follow. */
		uint8_t extra[kPacketSize];
		BC_ASSERT_EQUAL((int)readExact(conn, extra, sizeof(extra), 300), 0, int, "%d");
	}

	clientDestroy(c);
	if (conn >= 0) close(conn);
	close(listenFd);
}

/*
 * The client is destroyed while it is not connected and has a packet queued, so its send thread is waiting for the
 * connection. Destruction must not hang (stop() must wake or not strand the waiting send thread) and must not leak or
 * touch freed memory. The delay before destroying varies from 0 to 600 ms so that some iterations destroy right after
 * connect and others while the client sleeps between two connection attempts.
 */
static void destroy_while_not_connected(void) {
	int port = 0;
	int listenFd = reservePort(&port);
	if (!BC_ASSERT_TRUE(listenFd >= 0)) return;

	uint8_t packet[kPacketSize];
	makeAllocate(packet, 0xDD);
	uint64_t maxElapsed = 0;
	for (int i = 0; i < 50; i++) {
		Client c;
		clientCreate(c, port, false);
		BC_ASSERT_EQUAL(clientSend(c, packet, sizeof(packet)), (int)kPacketSize, int, "%d");
		int delayMs = (i % 5) * 150;
		if (delayMs > 0) ms_usleep(delayMs * 1000);
		uint64_t elapsed = clientDestroy(c);
		if (elapsed > maxElapsed) maxElapsed = elapsed;
		BC_ASSERT_LOWER((int)elapsed, 2000, int, "%d");
	}
	ms_message("destroy_while_not_connected: longest destruction took %llu ms", (unsigned long long)maxElapsed);
	close(listenFd);
}

static int tlsServerSend(void *ctx, const unsigned char *buf, size_t len) {
	ssize_t r = send(*(int *)ctx, buf, len, 0);
	return r < 0 ? BCTBX_ERROR_NET_CONN_RESET : (int)r;
}

static int tlsServerRecv(void *ctx, unsigned char *buf, size_t len) {
	/* The socket has a receive timeout, so a stalled handshake or read ends with an error instead of blocking. */
	ssize_t r = recv(*(int *)ctx, buf, len, 0);
	return r < 0 ? BCTBX_ERROR_NET_CONN_RESET : (int)r;
}

static int tlsServerRng(void *ctx, unsigned char *buf, size_t len) {
	return bctbx_rng_get((bctbx_rng_context_t *)ctx, buf, len) == 0 ? 0 : -1;
}

/*
 * TLS: the TCP connection completes at once, but the server delays its side of the TLS handshake by 300 ms. The
 * packet is queued after the TCP connection is accepted and before the server starts the handshake, so the client
 * cannot have finished the handshake (and set mReady) when it is queued: without the fix the packet is discarded.
 * With the fix it is sent once the handshake completes and the server must decrypt the exact bytes.
 */
static void packet_queued_during_tls_handshake_is_sent(void) {
	bctbx_x509_certificate_t *cert = bctbx_x509_certificate_new();
	bctbx_signing_key_t *key = bctbx_signing_key_new();
	int ret = bctbx_x509_certificate_generate_selfsigned("localhost", cert, key, NULL, 0);
	if (!BC_ASSERT_TRUE(ret == 0)) {
		bctbx_x509_certificate_free(cert);
		bctbx_signing_key_free(key);
		return;
	}

	int port = 0;
	int listenFd = reservePort(&port);
	BC_ASSERT_GREATER(listenFd, 0, int, "%d");
	if (listenFd >= 0 && BC_ASSERT_TRUE(listen(listenFd, 4) == 0)) {
		Client c;
		clientCreate(c, port, true);

		struct pollfd pfd{};
		pfd.fd = listenFd;
		pfd.events = POLLIN;
		int conn = poll(&pfd, 1, kReadTimeoutMs) == 1 ? accept(listenFd, NULL, NULL) : -1;
		BC_ASSERT_GREATER(conn, 0, int, "%d");

		uint8_t packet[kPacketSize];
		makeAllocate(packet, 0x7E);
		BC_ASSERT_EQUAL(clientSend(c, packet, sizeof(packet)), (int)kPacketSize, int, "%d");

		ms_usleep(300000);

		if (conn >= 0) {
			struct timeval tv{};
			tv.tv_sec = kReadTimeoutMs / 1000;
			setsockopt(conn, SOL_SOCKET, SO_RCVTIMEO, (char *)&tv, sizeof(tv));

			bctbx_rng_context_t *rng = bctbx_rng_context_new();
			bctbx_ssl_config_t *config = bctbx_ssl_config_new();
			bctbx_ssl_context_t *ssl = bctbx_ssl_context_new();
			bctbx_ssl_config_defaults(config, BCTBX_SSL_IS_SERVER, BCTBX_SSL_TRANSPORT_STREAM);
			bctbx_ssl_config_set_authmode(config, BCTBX_SSL_VERIFY_NONE);
			bctbx_ssl_config_set_rng(config, tlsServerRng, rng);
			bctbx_ssl_config_set_own_cert(config, cert, key);
			bctbx_ssl_context_setup(ssl, config);
			bctbx_ssl_set_io_callbacks(ssl, &conn, tlsServerSend, tlsServerRecv);

			uint64_t deadline = bctbx_get_cur_time_ms() + kReadTimeoutMs;
			do {
				ret = bctbx_ssl_handshake(ssl);
			} while ((ret == BCTBX_ERROR_NET_WANT_READ || ret == BCTBX_ERROR_NET_WANT_WRITE) &&
			         bctbx_get_cur_time_ms() < deadline);
			BC_ASSERT_EQUAL(ret, 0, int, "%d");

			if (ret == 0) {
				uint8_t received[kPacketSize] = {0};
				size_t got = 0;
				while (got < kPacketSize && bctbx_get_cur_time_ms() < deadline + kReadTimeoutMs) {
					int r = bctbx_ssl_read(ssl, received + got, kPacketSize - got);
					if (r == BCTBX_ERROR_NET_WANT_READ || r == BCTBX_ERROR_NET_WANT_WRITE) continue;
					if (r <= 0) break;
					got += (size_t)r;
				}
				BC_ASSERT_EQUAL((int)got, (int)kPacketSize, int, "%d");
				BC_ASSERT_TRUE(memcmp(received, packet, kPacketSize) == 0);
			}

			clientDestroy(c);
			bctbx_ssl_context_free(ssl);
			bctbx_ssl_config_free(config);
			bctbx_rng_context_free(rng);
			close(conn);
		} else {
			clientDestroy(c);
		}
	}
	if (listenFd >= 0) close(listenFd);
	bctbx_x509_certificate_free(cert);
	bctbx_signing_key_free(key);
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
    TEST_NO_TAG("TCP TURN packet queued before connect is sent once connected", packet_queued_before_connect_is_sent),
    TEST_NO_TAG("TCP TURN packet queued too long is purged", packet_queued_too_long_is_purged),
    TEST_NO_TAG("TCP TURN client destroyed while not connected", destroy_while_not_connected),
    TEST_NO_TAG("TLS TURN packet queued during handshake is sent once connected",
                packet_queued_during_tls_handshake_is_sent),
};

test_suite_t turn_tcp_test_suite = {
    "TURN TCP client", tester_before_all, tester_after_all, NULL, NULL, sizeof(tests) / sizeof(tests[0]), tests};
