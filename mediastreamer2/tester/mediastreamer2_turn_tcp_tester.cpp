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
 * (the client closes and retries 500 ms later, then backs off) and the port stays reserved. listen() is called later on
 * the same socket to let the client connect.
 */

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include "bctoolbox/crypto.h"
#include "mediastreamer2/ice.h"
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

void clientCreate(Client &c, int port, bool useSsl, MSTurnContextState state = MS_TURN_CONTEXT_STATE_IDLE) {
	c.session = rtp_session_new(RTP_SESSION_SENDRECV);
	c.context = ms_turn_context_new(MS_TURN_CONTEXT_TYPE_RTP, c.session);
	ms_turn_context_set_cn(c.context, "localhost");
	c.serverAddr.sin_family = AF_INET;
	c.serverAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	c.serverAddr.sin_port = htons((uint16_t)port);
	ms_turn_context_set_server_addr(c.context, (struct sockaddr *)&c.serverAddr, sizeof(c.serverAddr));
	/* Before the client starts its reader thread, which reads the state to parse ChannelData messages. */
	if (state != MS_TURN_CONTEXT_STATE_IDLE) ms_turn_context_set_state(c.context, state);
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

	/* The client's attempts back off (0, 0.5, 1.5, 3.5, 7.5 s): the first one after listen() can be 4 s away. */
	int conn = listenAndAccept(listenFd, kReadTimeoutMs + 8000);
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

namespace {

/* Same values as connectRetryInitialDelayMs, connectRetryMaxDelayMs and connectMaxAttempts in turn_tcp.h. */
constexpr int kRetryInitialDelayMs = 500;
constexpr int kRetryMaxDelayMs = 8000;
constexpr int kMaxConnectAttempts = 8;
/* Total wait of the schedule: 500 + 1000 + 2000 + 4000 + 8000 * 3 ms, plus the time of the attempts themselves. */
constexpr int kGiveUpAfterMs = 31500;
/* Longer than the longest wait between two attempts: a client this quiet has stopped. */
constexpr int kQuietMs = 10000;
constexpr int kBackoffTestTimeoutMs = 60000;

/* The client's TLS layer may write on a connection the server has already reset, and turn_tcp.cpp does not use
 * MSG_NOSIGNAL: ignore SIGPIPE during these tests, as applications embedding the SDK do. */
struct SigpipeIgnored {
	struct sigaction mOld{};
	SigpipeIgnored() {
		struct sigaction sa{};
		sa.sa_handler = SIG_IGN;
		sigaction(SIGPIPE, &sa, &mOld);
	}
	~SigpipeIgnored() {
		sigaction(SIGPIPE, &mOld, NULL);
	}
};

/* A TURN server on 127.0.0.1 whose TLS handshake always fails: it accepts each TCP connection, closes it at once and
 * records the time. A TLS client (use_ssl) then fails in the handshake, which for TurnSocket::connect() is the same
 * failure as a rejected (e.g. expired) server certificate, and retries: one accepted connection is one attempt. */
class FailingTlsServer {
public:
	~FailingTlsServer() {
		stop();
	}
	bool start() {
		mFd = reservePort(&mPort);
		if (mFd < 0 || listen(mFd, 16) != 0) return false;
		mRunning = true;
		mThread = std::thread(&FailingTlsServer::run, this);
		return true;
	}
	void stop() {
		if (mThread.joinable()) {
			mRunning = false;
			mThread.join();
		}
		if (mFd >= 0) {
			close(mFd);
			mFd = -1;
		}
	}
	int port() const {
		return mPort;
	}
	std::vector<uint64_t> accepts() {
		std::lock_guard<std::mutex> lk(mLock);
		return mAccepts;
	}
	int count() {
		std::lock_guard<std::mutex> lk(mLock);
		return (int)mAccepts.size();
	}
	/* Number of connections accepted in [from, to). */
	int countBetween(uint64_t from, uint64_t to) {
		std::lock_guard<std::mutex> lk(mLock);
		int n = 0;
		for (uint64_t t : mAccepts)
			if (t >= from && t < to) n++;
		return n;
	}

private:
	void run() {
		while (mRunning) {
			struct pollfd pfd{};
			pfd.fd = mFd;
			pfd.events = POLLIN;
			if (poll(&pfd, 1, 20) != 1) continue;
			int conn = accept(mFd, NULL, NULL);
			if (conn < 0) continue;
			uint64_t now = bctbx_get_cur_time_ms();
			close(conn);
			std::lock_guard<std::mutex> lk(mLock);
			mAccepts.push_back(now);
		}
	}

	int mFd = -1;
	int mPort = 0;
	std::atomic<bool> mRunning{false};
	std::thread mThread;
	std::mutex mLock;
	std::vector<uint64_t> mAccepts;
};

} // namespace

/*
 * Drives the ICE path that orphaned TURN clients: every candidate gathering starts with clear_turn_state() (ice.c),
 * which replaced the context's TCP TURN client without stopping the previous one. The ICE session gathers with TLS
 * TURN against a server whose handshake always fails, re-gathers the way an ICE restart does (ice_session_reset(), as
 * liblinphone's IceService::restartSession(), then ice_session_gather_candidates()), and is destroyed the way
 * liblinphone ends a call (ice_session_destroy()). rtcp-mux is enabled so that only the RTP TURN context gathers: one
 * TURN client per gathering.
 * Without the fix the first client keeps reconnecting every 500 ms: between the second gathering and the teardown both
 * clients connect (about 5 attempts in 1.2 s), and after the teardown the orphan goes on (about 10 attempts in 5 s).
 * With the fix the first client is stopped when it is replaced, so only the second one connects (attempts at 0 and
 * 0.5 s), and nothing connects after the teardown.
 */
static void orphaned_turn_client_stops_reconnecting(void) {
	SigpipeIgnored sigpipe;
	FailingTlsServer server;
	if (!BC_ASSERT_TRUE(server.start())) return;

	struct sockaddr_in serverAddr{};
	serverAddr.sin_family = AF_INET;
	serverAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	serverAddr.sin_port = htons((uint16_t)server.port());

	RtpSession *rtp = rtp_session_new(RTP_SESSION_SENDRECV);
	rtp_session_set_local_addr(rtp, "127.0.0.1", -1, -1);
	rtp_session_enable_rtcp_mux(rtp, TRUE);
	IceSession *ice = ice_session_new();
	IceCheckList *cl = ice_check_list_new();
	ice_check_list_set_rtp_session(cl, rtp);
	ice_session_add_check_list(ice, cl, 0);
	ice_session_enable_turn(ice, TRUE);
	ice_session_set_turn_transport(ice, "tls");
	ice_session_set_turn_cn(ice, "localhost");
	RtpTransport *rtptp = NULL;
	rtp_session_get_transports(rtp, &rtptp, NULL);

	uint64_t firstGathering = bctbx_get_cur_time_ms();
	BC_ASSERT_TRUE(ice_session_gather_candidates(ice, (struct sockaddr *)&serverAddr, sizeof(serverAddr)));
	/* Every gathering sets a new TURN endpoint on the RTP transport and does not free the previous one: freed below,
	 * once nothing uses it, so that the leak checker only sees what this test is about. */
	RtpTransport *firstEndpoint = rtptp ? meta_rtp_transport_get_endpoint(rtptp) : NULL;
	BC_ASSERT_PTR_NOT_NULL(firstEndpoint);
	/* The first client fails at 0 and 0.5 s; at 1.2 s it is waiting before its next attempt. */
	ms_usleep(1200000);

	uint64_t secondGathering = bctbx_get_cur_time_ms();
	ice_session_reset(ice, IR_Controlling);
	BC_ASSERT_TRUE(ice_session_gather_candidates(ice, (struct sockaddr *)&serverAddr, sizeof(serverAddr)));
	ms_usleep(1200000);

	uint64_t teardown = bctbx_get_cur_time_ms();
	/* The order liblinphone uses. ice_session_destroy() detaches the TURN endpoint from the RTP transport
	 * (ice_check_list_deallocate_turn_candidate(): meta_rtp_transport_set_endpoint(rtptp, NULL)) before it frees the
	 * TURN context, so rtp_session_destroy() no longer reaches the endpoint or the context. The other order would make
	 * ice_session_destroy() use the freed RTP session. */
	ice_session_destroy(ice);
	uint64_t teardownEnd = bctbx_get_cur_time_ms();
	if (firstEndpoint) firstEndpoint->t_destroy(firstEndpoint);
	rtp_session_destroy(rtp);

	ms_usleep(5200000);
	uint64_t end = bctbx_get_cur_time_ms();

	int beforeRegathering = server.countBetween(firstGathering, secondGathering);
	int afterRegathering = server.countBetween(secondGathering, teardown);
	/* 200 ms of grace after the teardown for a connection the kernel completed before it but accepted after. */
	int afterTeardown = server.countBetween(teardownEnd + 200, end);
	ms_message("orphaned_turn_client_stops_reconnecting: %d attempts after the first gathering, %d after the second "
	           "one, %d in the 5 s after the teardown (teardown took %llu ms)",
	           beforeRegathering, afterRegathering, afterTeardown, (unsigned long long)(teardownEnd - teardown));
	BC_ASSERT_GREATER(beforeRegathering, 1, int, "%d");
	BC_ASSERT_GREATER(afterRegathering, 1, int, "%d");
	/* One client only after the second gathering: its attempts at 0 and 0.5 s (and 1.5 s if the sleep overran). */
	BC_ASSERT_LOWER(afterRegathering, 3, int, "%d");
	BC_ASSERT_EQUAL(afterTeardown, 0, int, "%d");

	server.stop();
}

/*
 * A TLS client against a server whose handshake always fails: the waits between attempts must double from 500 ms up
 * to 8 s, and after 8 failed attempts the client must give up (no more connections, sendto fails). Without the fix
 * the client retries every 500 ms forever.
 */
static void turn_reconnects_back_off_and_stop(void) {
	SigpipeIgnored sigpipe;
	FailingTlsServer server;
	if (!BC_ASSERT_TRUE(server.start())) return;

	Client c;
	uint64_t start = bctbx_get_cur_time_ms();
	clientCreate(c, server.port(), true);
	/* Wait until no connection came for kQuietMs, at most kBackoffTestTimeoutMs (a client that never gives up). */
	std::vector<uint64_t> accepts;
	uint64_t end = start;
	do {
		ms_usleep(100000);
		end = bctbx_get_cur_time_ms();
		accepts = server.accepts();
	} while (end - start < (uint64_t)kBackoffTestTimeoutMs &&
	         (accepts.empty() || end - start < (uint64_t)kGiveUpAfterMs || end - accepts.back() < (uint64_t)kQuietMs));

	int n = (int)accepts.size();
	ms_message("turn_reconnects_back_off_and_stop: %d connection attempts", n);
	int violations = 0;
	uint64_t previous = 0;
	for (int i = 1; i < n; i++) {
		uint64_t interval = accepts[i] - accepts[i - 1];
		ms_message("turn_reconnects_back_off_and_stop: interval %d = %llu ms", i, (unsigned long long)interval);
		bool ok;
		if (i == 1) ok = interval >= (uint64_t)(kRetryInitialDelayMs * 8 / 10);
		/* Until the ceiling, each wait is twice the previous one: accept 1.5x (minus 150 ms of scheduling noise). */
		else if (previous < (uint64_t)(kRetryMaxDelayMs * 9 / 10)) ok = interval * 2 + 300 >= previous * 3;
		/* Once the ceiling is reached, no interval may be shorter than it. */
		else ok = interval >= (uint64_t)(kRetryMaxDelayMs * 9 / 10);
		if (!ok) {
			ms_error("turn_reconnects_back_off_and_stop: interval %d (%llu ms) is too short after %llu ms", i,
			         (unsigned long long)interval, (unsigned long long)previous);
			violations++;
		}
		previous = interval;
	}
	BC_ASSERT_EQUAL(violations, 0, int, "%d");
	BC_ASSERT_GREATER(n, kMaxConnectAttempts - 1, int, "%d");
	BC_ASSERT_LOWER(n, kMaxConnectAttempts + 1, int, "%d");
	if (n > 0) {
		/* Gave up: no connection for longer than the longest wait, and the last one came after the whole schedule. */
		BC_ASSERT_GREATER((long long)(end - accepts.back()), (long long)kQuietMs, long long, "%lld");
		BC_ASSERT_GREATER((long long)(accepts.back() - accepts.front()), (long long)kGiveUpAfterMs * 9 / 10, long long,
		                  "%lld");
	}
	uint8_t packet[kPacketSize];
	makeAllocate(packet, 0x95);
	BC_ASSERT_EQUAL(clientSend(c, packet, sizeof(packet)), -1, int, "%d");

	uint64_t elapsed = clientDestroy(c);
	BC_ASSERT_LOWER_STRICT((int)elapsed, 1000, int, "%d");
	server.stop();
}

/*
 * The wait between two connection attempts must not delay stop(): the client is destroyed while it waits 4 s after
 * its 4th failed attempt, and the destruction must take less than 1 s. Without the fix the wait is a 500 ms sleep, so
 * this passes too; it guards against a backoff wait that stop() cannot interrupt.
 */
static void destroy_during_backoff_wait_is_prompt(void) {
	SigpipeIgnored sigpipe;
	FailingTlsServer server;
	if (!BC_ASSERT_TRUE(server.start())) return;

	Client c;
	clientCreate(c, server.port(), true);
	/* Attempts at 0, 0.5, 1.5 and 3.5 s; then the client waits 4 s. */
	uint64_t deadline = bctbx_get_cur_time_ms() + 15000;
	while (server.count() < 4 && bctbx_get_cur_time_ms() < deadline)
		ms_usleep(20000);
	BC_ASSERT_GREATER(server.count(), 4, int, "%d");
	/* A failed handshake takes a few ms: 300 ms later the client is in its wait. */
	ms_usleep(300000);

	uint64_t elapsed = clientDestroy(c);
	ms_message("destroy_during_backoff_wait_is_prompt: destruction took %llu ms", (unsigned long long)elapsed);
	BC_ASSERT_LOWER_STRICT((int)elapsed, 1000, int, "%d");
	int attempts = server.count();
	ms_usleep(500000);
	BC_ASSERT_EQUAL(server.count(), attempts, int, "%d");
	server.stop();
}

namespace {

/* A TURN server on 127.0.0.1 for one connection: it accepts it, then sends a 60-byte STUN message every 200 us and
 * discards what the client sends, until stopped or the client closes.
 * 60 bytes because it divides the client's 1500-byte read size: a read then always ends between two messages, so this
 * test does not depend on how the client parses a message split across reads (tested by the split cases below). */
class StreamingServer {
public:
	~StreamingServer() {
		stop();
	}
	bool start() {
		mFd = reservePort(&mPort);
		if (mFd < 0 || listen(mFd, 4) != 0) return false;
		mRunning = true;
		mThread = std::thread(&StreamingServer::run, this);
		return true;
	}
	void stop() {
		if (mThread.joinable()) {
			mRunning = false;
			mThread.join();
		}
		if (mFd >= 0) {
			close(mFd);
			mFd = -1;
		}
	}
	int port() const {
		return mPort;
	}

private:
	/* Sends the whole message or nothing (when the socket buffer is full), so the stream stays message-aligned.
	 * Returns false once the connection is gone. */
	bool sendWhole(int conn, const uint8_t *data, size_t len) {
		ssize_t s = send(conn, data, len, MSG_DONTWAIT);
		if (s < 0) return errno == EAGAIN || errno == EWOULDBLOCK;
		size_t sent = (size_t)s;
		while (sent > 0 && sent < len) {
			struct pollfd pfd{};
			pfd.fd = conn;
			pfd.events = POLLOUT;
			if (poll(&pfd, 1, kReadTimeoutMs) != 1) return false;
			s = send(conn, data + sent, len - sent, MSG_DONTWAIT);
			if (s < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return false;
			if (s > 0) sent += (size_t)s;
		}
		return true;
	}

	void run() {
		struct pollfd pfd{};
		pfd.fd = mFd;
		pfd.events = POLLIN;
		if (poll(&pfd, 1, kReadTimeoutMs) != 1) return;
		int conn = accept(mFd, NULL, NULL);
		if (conn < 0) return;
		/* Binding success response with a 36-byte SOFTWARE attribute: 20 + 4 + 36 = 60 bytes. */
		uint8_t packet[60] = {0x01, 0x01, 0x00, 0x28, 0x21, 0x12, 0xa4, 0x42, 'C', 'A', 'L', 'L', '1', '2', '9', '5'};
		memset(packet + 16, 0x5A, 4);
		packet[20] = 0x80;
		packet[21] = 0x22;
		packet[22] = 0x00;
		packet[23] = 36;
		memset(packet + 24, 'x', 36);
		uint8_t sink[2048];
		while (mRunning) {
			ssize_t r = recv(conn, sink, sizeof(sink), MSG_DONTWAIT);
			if (r == 0) break;
			if (!sendWhole(conn, packet, sizeof(packet))) break;
			ms_usleep(200);
		}
		close(conn);
	}

	int mFd = -1;
	int mPort = 0;
	std::atomic<bool> mRunning{false};
	std::thread mThread;
};

} // namespace

/*
 * A connected client is stopped (ms_turn_tcp_client_stop(), as clear_turn_state() does on ICE re-gathering) while
 * another thread keeps calling sendto and recvfrom on it, like the RTP endpoint on the ticker thread, and the server
 * keeps sending. recvfrom must not use the socket while stop() closes it, and once stop() has returned neither call
 * may succeed (no packet queued into, or read from, a stopped client). The thread checks whether stop() had returned
 * before each call. Run 20 times per case.
 * The functional assertions pass without the fix too, unless a call loses the race exactly. The socket race itself is
 * what ThreadSanitizer reports without the fix: TurnClient::recvfrom() reads mSocket for getsockname() after dropping
 * mReceivingLock, while TurnSocket::close() closes and resets it.
 */
static void stop_while_rtp_thread_sends_and_receives(void) {
	SigpipeIgnored sigpipe;
	int totalReceived = 0;
	int lateSends = 0, lateReceives = 0;
	for (int i = 0; i < 20; i++) {
		StreamingServer server;
		if (!BC_ASSERT_TRUE(server.start())) return;
		Client c;
		clientCreate(c, server.port(), false);

		std::atomic<bool> stopReturned{false}, done{false};
		std::atomic<int> received{0}, sendsAfterStop{0}, receivesAfterStop{0};
		std::thread rtp([&]() {
			uint8_t packet[kPacketSize];
			makeAllocate(packet, 0x3C);
			while (!done) {
				bool after = stopReturned;
				if (clientSend(c, packet, sizeof(packet)) >= 0 && after) sendsAfterStop++;
				mblk_t *m = allocb(1500, 0);
				struct sockaddr_storage from;
				socklen_t fromlen = sizeof(from);
				after = stopReturned;
				int r = ms_turn_tcp_client_recvfrom(c.client, m, 0, (struct sockaddr *)&from, &fromlen);
				freemsg(m);
				if (r > 0) {
					received++;
					if (after) receivesAfterStop++;
				}
			}
		});

		uint64_t deadline = bctbx_get_cur_time_ms() + kReadTimeoutMs;
		while (received < 20 && bctbx_get_cur_time_ms() < deadline)
			ms_usleep(1000);
		BC_ASSERT_GREATER(received.load(), 19, int, "%d");
		ms_turn_tcp_client_stop(c.client);
		stopReturned = true;
		ms_usleep(20000);
		done = true;
		rtp.join();

		totalReceived += received;
		lateSends += sendsAfterStop;
		lateReceives += receivesAfterStop;
		clientDestroy(c);
		server.stop();
	}
	ms_message(
	    "stop_while_rtp_thread_sends_and_receives: %d packets received, %d sends and %d receives succeeded after "
	    "stop()",
	    totalReceived, lateSends, lateReceives);
	BC_ASSERT_EQUAL(lateSends, 0, int, "%d");
	BC_ASSERT_EQUAL(lateReceives, 0, int, "%d");
}

namespace {

/* Same value as MTU_MAX in turn_tcp.cpp: the client reads at most this many bytes at once, into a buffer this size. */
constexpr size_t kReadSize = 1500;
/* Large enough for every message of these tests: ms_turn_tcp_client_recvfrom() truncates to the buffer size. */
constexpr size_t kRecvBufferSize = 4096;
/* Sleep after sending a piece that completes no message, so that the client reads it alone (see runSplitStream()). */
constexpr int kPieceReadDelayMs = 200;
/* How long to wait for packets that must not come. */
constexpr int kNoMorePacketsMs = 300;

/* A message as the TURN server sends it, and the length of what the client must deliver for it (the first bytes). */
struct TurnMessage {
	std::vector<uint8_t> wire;
	size_t deliveredLength;
};

/* A STUN Binding success response of size bytes (a multiple of 4, at least 20), a SOFTWARE attribute filling what
 * follows the header. Its first byte, 0x01, does not have the 0x40 bit: the client parses it as STUN in any state. The
 * tag fills the end of the transaction id and the attribute, so that two messages can be told apart. */
TurnMessage makeStun(size_t size, uint8_t tag) {
	TurnMessage m;
	m.wire.assign(size, tag);
	const uint8_t header[] = {0x01, 0x01, 0x00, 0x00, 0x21, 0x12, 0xa4, 0x42, 'C', 'A', 'L', 'L', '1', '9', '7', '7'};
	memcpy(m.wire.data(), header, sizeof(header));
	m.wire[2] = (uint8_t)((size - 20) >> 8);
	m.wire[3] = (uint8_t)(size - 20);
	if (size >= 24) {
		m.wire[20] = 0x80;
		m.wire[21] = 0x22;
		m.wire[22] = (uint8_t)((size - 24) >> 8);
		m.wire[23] = (uint8_t)(size - 24);
	}
	m.deliveredLength = size;
	return m;
}

/* A ChannelData message on channel 0x4000 with datalen bytes of data. Over TCP it is padded to a multiple of 4 bytes
 * and its length field does not count the padding: the client must deliver the 4 + datalen bytes, without the padding.
 * Its first byte has the 0x40 bit: the client parses it as ChannelData once the context binds a channel or later. */
TurnMessage makeChannelData(size_t datalen, uint8_t tag) {
	TurnMessage m;
	m.deliveredLength = 4 + datalen;
	m.wire.assign((m.deliveredLength + 3) & ~(size_t)3, 0);
	m.wire[0] = 0x40;
	m.wire[1] = 0x00;
	m.wire[2] = (uint8_t)(datalen >> 8);
	m.wire[3] = (uint8_t)datalen;
	for (size_t i = 0; i < datalen; i++)
		m.wire[4 + i] = (uint8_t)(tag + i);
	return m;
}

/* The byte stream a test TURN server sends: messages back to back, cut into pieces that are sent one at a time. */
class SplitStream {
public:
	void addStun(size_t size) {
		add(makeStun(size, mNextTag++));
	}
	void addChannelData(size_t datalen) {
		add(makeChannelData(datalen, mNextTag++));
	}
	/* Adds STUN messages of bytes bytes in total (a multiple of 4, 0 or at least 20). */
	void addFiller(size_t bytes) {
		BC_ASSERT_TRUE(bytes % 4 == 0 && (bytes == 0 || bytes >= 20) && bytes < 65536);
		if (bytes % 4 != 0 || bytes >= 65536) return;
		while (bytes >= 20) {
			size_t size = bytes > 520 ? 500 : bytes;
			addStun(size);
			bytes -= size;
		}
	}
	/* Ends the current piece k bytes into the message added next (k = 0: between the last message and the next). */
	void cut(size_t k) {
		mCuts.push_back(mBytes.size() + k);
	}
	/* Adds STUN messages so that the current piece, ended k bytes into the message added next, is pieceSize bytes. */
	void fillAndCut(size_t pieceSize, size_t k) {
		size_t start = mCuts.empty() ? 0 : mCuts.back();
		addFiller(start + pieceSize - k - mBytes.size());
		cut(k);
	}

	const std::vector<TurnMessage> &messages() const {
		return mMessages;
	}
	const std::vector<uint8_t> &bytes() const {
		return mBytes;
	}
	/* The pieces' end offsets in the stream; the last piece ends at the end of the stream. */
	std::vector<size_t> pieceEnds() const {
		std::vector<size_t> ends = mCuts;
		ends.push_back(mBytes.size());
		return ends;
	}
	/* Number of messages complete in the first end bytes of the stream (padding included). */
	size_t completeMessages(size_t end) const {
		size_t n = 0;
		while (n < mEnds.size() && mEnds[n] <= end)
			n++;
		return n;
	}

private:
	void add(TurnMessage m) {
		mBytes.insert(mBytes.end(), m.wire.begin(), m.wire.end());
		mEnds.push_back(mBytes.size());
		mMessages.push_back(std::move(m));
	}

	std::vector<TurnMessage> mMessages;
	std::vector<uint8_t> mBytes;
	std::vector<size_t> mEnds;
	std::vector<size_t> mCuts;
	uint8_t mNextTag = 1;
};

/* Receives packets from the client until count packets have been received in total or the timeout expires. */
void receivePackets(Client &c, std::vector<std::vector<uint8_t>> &received, size_t count, int timeoutMs) {
	uint64_t deadline = bctbx_get_cur_time_ms() + (uint64_t)timeoutMs;
	while (received.size() < count && bctbx_get_cur_time_ms() < deadline) {
		mblk_t *m = allocb(kRecvBufferSize, 0);
		struct sockaddr_storage from;
		socklen_t fromlen = sizeof(from);
		int r = ms_turn_tcp_client_recvfrom(c.client, m, 0, (struct sockaddr *)&from, &fromlen);
		if (r > 0) received.emplace_back(m->b_rptr, m->b_rptr + r);
		freemsg(m);
		if (r <= 0) ms_usleep(1000);
	}
}

bool sendAll(int fd, const uint8_t *data, size_t len) {
	while (len > 0) {
		ssize_t s = send(fd, data, len, 0);
		if (s <= 0) return false;
		data += s;
		len -= (size_t)s;
	}
	return true;
}

/*
 * Plays the TURN server for a new client whose context is in the given state: sends the stream on one connection, one
 * piece at a time, and checks that the client delivers every message intact (bytes and length), in order, and nothing
 * else.
 * Each piece is sent with one send() on a TCP_NODELAY socket, so on loopback it reaches the client in one segment, and
 * the client reads it with one read (of at most kReadSize bytes) once it has read everything before it. When a piece
 * completes messages, the test waits until the client delivers them: the client has then read and parsed the read that
 * held the end of the piece, so the next piece starts a new read. A piece that completes no message (the middle of a
 * message split across 3 reads or more) is followed by a kPieceReadDelayMs sleep instead: the client's reader thread
 * waits in poll() on the socket and reads the piece within a few ms of its arrival, so 200 ms leaves a wide margin even
 * on a loaded machine under sanitizers.
 */
void runSplitStream(const SplitStream &s, MSTurnContextState state) {
	int port = 0;
	int listenFd = reservePort(&port);
	if (!BC_ASSERT_TRUE(listenFd >= 0)) return;
	if (!BC_ASSERT_TRUE(listen(listenFd, 4) == 0)) {
		close(listenFd);
		return;
	}
	Client c;
	clientCreate(c, port, false, state);
	struct pollfd pfd{};
	pfd.fd = listenFd;
	pfd.events = POLLIN;
	int conn = poll(&pfd, 1, kReadTimeoutMs) == 1 ? accept(listenFd, NULL, NULL) : -1;
	BC_ASSERT_GREATER(conn, 0, int, "%d");

	const std::vector<TurnMessage> &messages = s.messages();
	std::vector<std::vector<uint8_t>> received;
	if (conn >= 0) {
		int one = 1;
		BC_ASSERT_EQUAL(setsockopt(conn, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)), 0, int, "%d");
		size_t start = 0;
		for (size_t end : s.pieceEnds()) {
			if (!BC_ASSERT_TRUE(end > start && sendAll(conn, s.bytes().data() + start, end - start))) break;
			size_t complete = s.completeMessages(end);
			if (complete > s.completeMessages(start)) receivePackets(c, received, complete, kReadTimeoutMs);
			else ms_usleep(kPieceReadDelayMs * 1000);
			start = end;
		}
		/* Then anything that should not be there. */
		receivePackets(c, received, SIZE_MAX, kNoMorePacketsMs);
	}

	BC_ASSERT_EQUAL((int)received.size(), (int)messages.size(), int, "%d");
	int bad = 0;
	for (size_t i = 0; i < std::min(received.size(), messages.size()); i++) {
		const TurnMessage &m = messages[i];
		if (received[i].size() != m.deliveredLength ||
		    memcmp(received[i].data(), m.wire.data(), m.deliveredLength) != 0) {
			if (bad == 0)
				ms_error("runSplitStream: message %zu of %zu: received %zu bytes, expected %zu", i, messages.size(),
				         received[i].size(), m.deliveredLength);
			bad++;
		}
	}
	BC_ASSERT_EQUAL(bad, 0, int, "%d");

	clientDestroy(c);
	if (conn >= 0) close(conn);
	close(listenFd);
}

/* Starts the stream so that the next piece can end 1 to 3 bytes into a header at the end of a full read: messages are a
 * multiple of 4 bytes on the wire, so a read that starts between two messages cannot. A 28-byte STUN message and the
 * beginning of a 200-byte one are sent first, the piece ending k bytes past the 4-byte alignment; the next read
 * completes the 200-byte message (a body split, Continuation), and the client parses the rest of that read on. */
void startOffAlignment(SplitStream &s, size_t k) {
	s.addStun(28);
	s.cut(20 + 8 + k);
	s.addStun(200);
}

} // namespace

/*
 * A read ends inside a STUN header: the first piece is a full read (1500 bytes) that ends k bytes into the 20-byte
 * header of a STUN message, for k = 4, 8, 12 and 16, and six messages follow it in the next read.
 * Without the fix the parser reads the length and steps over the whole header anyway: it passes the end of the read,
 * the size left wraps around, and it copies 20 + length bytes from the header, past the end of the 1500-byte read
 * buffer (an ASan heap-buffer-overflow), and delivers them as a message. The rest of the header, in the next read, is
 * then parsed as a new header, so the messages after it are lost or garbled.
 */
static void stun_header_split_across_reads(void) {
	for (size_t k = 4; k < 20; k += 4) {
		SplitStream s;
		s.fillAndCut(kReadSize, k);
		s.addStun(28);
		s.addStun(60);
		s.addStun(20);
		s.addStun(100);
		s.addStun(28);
		s.addStun(44);
		s.addStun(28);
		runSplitStream(s, MS_TURN_CONTEXT_STATE_IDLE);
	}
}

/*
 * A read ends inside a ChannelData header: the context has a bound channel and the stream mixes ChannelData messages,
 * with and without padding, and STUN messages. A full read ends after the channel number of a ChannelData message
 * (2 bytes of its 4-byte header) whose data length, 37, is not a multiple of 4; ChannelData and STUN messages follow.
 * Without the fix the parser reads the length field past the end of the 1500-byte read buffer (an ASan
 * heap-buffer-overflow), then copies 4 + that length bytes from there; the stream is misaligned from then on.
 */
static void channel_data_header_split_across_reads(void) {
	SplitStream s;
	startOffAlignment(s, 2);
	s.addChannelData(161);
	s.addStun(60);
	s.addChannelData(3);
	s.addChannelData(100);
	s.fillAndCut(kReadSize, 2);
	s.addChannelData(37);
	s.addStun(28);
	s.addChannelData(1);
	s.addChannelData(0);
	s.addStun(44);
	s.addChannelData(250);
	s.addChannelData(6);
	runSplitStream(s, MS_TURN_CONTEXT_STATE_CHANNEL_BOUND);
}

/*
 * A read ends inside the 4-byte prefix of a header that holds the length field: 1, 2 or 3 bytes of a STUN header, then
 * of a ChannelData header, are left at the end of a full read (the context has a bound channel; the STUN message's
 * first byte has no 0x40 bit, so it is still parsed as STUN). Without the fix the parser reads the length field partly
 * or wholly past the end of the 1500-byte read buffer (an ASan heap-buffer-overflow).
 */
static void length_field_split_across_reads(void) {
	for (size_t k = 1; k < 4; k++) {
		for (bool channelData : {false, true}) {
			SplitStream s;
			startOffAlignment(s, k);
			s.addChannelData(10);
			s.fillAndCut(kReadSize, k);
			if (channelData) s.addChannelData(45);
			else s.addStun(48);
			s.addChannelData(7);
			s.addStun(28);
			s.addChannelData(64);
			s.addStun(32);
			runSplitStream(s, MS_TURN_CONTEXT_STATE_CHANNEL_BOUND);
		}
	}
}

/*
 * One header split across three reads, and a body split right after a split header (the context has a bound channel):
 * - a STUN header, then a ChannelData header, read as 1 byte, 2 bytes and the rest;
 * - a 600-byte STUN message read as 4 bytes, 8 bytes, the last 8 header bytes with 100 bytes of the body, and the rest;
 * - a ChannelData message with 601 bytes of data (3 bytes of padding) read as 1 byte, 2 bytes, the last header byte
 *   with 100 bytes of the data, and the rest.
 * The first piece of each split header ends a full read. Without the fix that read is over-read as in the cases above.
 */
static void header_split_across_three_reads(void) {
	for (bool channelData : {false, true}) {
		SplitStream s;
		startOffAlignment(s, 1);
		s.fillAndCut(kReadSize, 1);
		s.cut(3);
		if (channelData) s.addChannelData(45);
		else s.addStun(48);
		s.addStun(28);
		s.addChannelData(5);
		s.addStun(60);
		runSplitStream(s, MS_TURN_CONTEXT_STATE_CHANNEL_BOUND);
	}
	{
		SplitStream s;
		s.fillAndCut(kReadSize, 4);
		s.cut(12);
		s.cut(20 + 100);
		s.addStun(600);
		s.addStun(28);
		s.addChannelData(9);
		s.addStun(44);
		runSplitStream(s, MS_TURN_CONTEXT_STATE_CHANNEL_BOUND);
	}
	{
		SplitStream s;
		startOffAlignment(s, 1);
		s.fillAndCut(kReadSize, 1);
		s.cut(3);
		s.cut(4 + 100);
		s.addChannelData(601);
		s.addStun(28);
		s.addChannelData(9);
		s.addStun(44);
		runSplitStream(s, MS_TURN_CONTEXT_STATE_CHANNEL_BOUND);
	}
}

/*
 * A read ends inside the body of a ChannelData message whose data length is not a multiple of 4, so 1 to 3 bytes of
 * padding follow its data on TCP (the context has a bound channel). The body is split inside the data (37 bytes of
 * data, 3 bytes of padding), inside the padding (41 bytes, the read ends after 1 of its 3 padding bytes), between the
 * data and the padding (38 bytes, 2) and across three reads (401 bytes, 3); STUN and ChannelData messages follow each
 * one. Each must be delivered as 4 + data length bytes, without the padding, like a ChannelData message that is not
 * split: with the padding, the 1 to 3 extra bytes stay at the end of the RTP or RTCP packet and fail its SRTP
 * authentication. Without the fix every split message is delivered with its padding.
 */
static void channel_data_body_split_across_reads(void) {
	SplitStream s;
	s.addStun(28);
	s.cut(4 + 10);
	s.addChannelData(37);
	s.addStun(28);
	s.cut(4 + 41 + 1);
	s.addChannelData(41);
	s.addChannelData(5);
	s.cut(4 + 38);
	s.addChannelData(38);
	s.addStun(44);
	s.cut(4 + 100);
	s.cut(4 + 300);
	s.addChannelData(401);
	s.addStun(44);
	s.addChannelData(3);
	runSplitStream(s, MS_TURN_CONTEXT_STATE_CHANNEL_BOUND);
}

/*
 * The reproduction of the bug report: 54 back-to-back 28-byte STUN messages in one write (1512 bytes, one loopback
 * segment). The client's first read takes 1500 bytes, 53 messages and 16 bytes of the 54th message's header, and the
 * second one the last 12 bytes. Without the fix the first read is over-read (an ASan heap-buffer-overflow) and the 54th
 * message is not delivered intact.
 */
static void many_messages_in_one_write(void) {
	SplitStream s;
	for (int i = 0; i < 54; i++)
		s.addStun(28);
	runSplitStream(s, MS_TURN_CONTEXT_STATE_IDLE);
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
    TEST_NO_TAG("Orphaned TURN client stops reconnecting", orphaned_turn_client_stops_reconnecting),
    TEST_NO_TAG("TURN reconnects back off and stop", turn_reconnects_back_off_and_stop),
    TEST_NO_TAG("Destroy during backoff wait returns promptly", destroy_during_backoff_wait_is_prompt),
    TEST_NO_TAG("TURN client stopped while the RTP thread uses it", stop_while_rtp_thread_sends_and_receives),
    TEST_NO_TAG("TCP TURN message split inside a STUN header", stun_header_split_across_reads),
    TEST_NO_TAG("TCP TURN message split inside a ChannelData header", channel_data_header_split_across_reads),
    TEST_NO_TAG("TCP TURN message split inside the length field", length_field_split_across_reads),
    TEST_NO_TAG("TCP TURN message header split across three reads", header_split_across_three_reads),
    TEST_NO_TAG("TCP TURN messages of one write larger than a read", many_messages_in_one_write),
    TEST_NO_TAG("TCP TURN ChannelData body split across reads is delivered without padding",
                channel_data_body_split_across_reads),
};

test_suite_t turn_tcp_test_suite = {
    "TURN TCP client", tester_before_all, tester_after_all, NULL, NULL, sizeof(tests) / sizeof(tests[0]), tests};
