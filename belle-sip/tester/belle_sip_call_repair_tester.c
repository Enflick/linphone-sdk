/*
 * Copyright (c) 2012-2019 Belledonne Communications SARL.
 *
 * This file is part of belle-sip.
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
 * Call-repair timer of the INVITE server transaction.
 * The stack under test plays a phone (UAS) connected over TCP to a proxy. The proxy is a plain TCP socket of this test,
 * listening on 127.0.0.1 on an ephemeral port: it answers OPTIONS with 200, sends the INVITE and counts the responses
 * it reads on each of the connections it accepted. Closing a connection on the proxy side is the connection drop.
 */

#include "belle-sip/belle-sip.h"
#include "belle_sip_tester.h"

#ifndef _WIN32

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PROXY_MAX_CONNS 8
#define PROXY_BUF_SIZE 16384

typedef struct fake_proxy {
	int listen_fd;
	int port;
	int nconns;                       /* number of accepted connections */
	int fds[PROXY_MAX_CONNS];         /* -1 once closed */
	char *bufs[PROXY_MAX_CONNS];      /* received bytes not yet processed */
	size_t lens[PROXY_MAX_CONNS];     /* length of the data in bufs */
	int options[PROXY_MAX_CONNS];     /* OPTIONS received (and answered 200) per connection */
	int ringing[PROXY_MAX_CONNS];     /* 180 received per connection */
	int busy[PROXY_MAX_CONNS];        /* 486 received per connection */
	int unavailable[PROXY_MAX_CONNS]; /* 503 received per connection */
	int total_503;
	int first_503_conn;
	uint64_t first_503_time; /* when the bytes of the first 503 were read */
	uint64_t recv_time;      /* when the bytes being processed were read */
} fake_proxy_t;

typedef struct call_repair_test {
	belle_sip_tester_endpoint_t *phone;
	fake_proxy_t proxy;
	fake_proxy_t other_proxy;                  /* another proxy address, started only by the tests that use it */
	belle_sip_server_transaction_t *invite_tr; /* the INVITE server transaction, ref'd by the test */
	int invites;
	int options_ok;
	int server_io_errors;
	uint64_t last_io_error_time;
} call_repair_test_t;

static void proxy_start(fake_proxy_t *proxy) {
	struct sockaddr_in addr;
	socklen_t slen = sizeof(addr);
	int i, one = 1;

	memset(proxy, 0, sizeof(*proxy));
	for (i = 0; i < PROXY_MAX_CONNS; i++)
		proxy->fds[i] = -1;
	proxy->first_503_conn = -1;
	proxy->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
	BC_ASSERT_TRUE(proxy->listen_fd >= 0);
	setsockopt(proxy->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = 0; /* ephemeral port */
	BC_ASSERT_EQUAL(bind(proxy->listen_fd, (struct sockaddr *)&addr, sizeof(addr)), 0, int, "%d");
	BC_ASSERT_EQUAL(listen(proxy->listen_fd, 8), 0, int, "%d");
	BC_ASSERT_EQUAL(getsockname(proxy->listen_fd, (struct sockaddr *)&addr, &slen), 0, int, "%d");
	proxy->port = ntohs(addr.sin_port);
	fcntl(proxy->listen_fd, F_SETFL, fcntl(proxy->listen_fd, F_GETFL) | O_NONBLOCK);
	belle_sip_message("Fake proxy listening on 127.0.0.1:%i", proxy->port);
}

static void proxy_close_conn(fake_proxy_t *proxy, int conn) {
	if (proxy->fds[conn] != -1) {
		belle_sip_message("Fake proxy: closing connection #%i", conn + 1);
		close(proxy->fds[conn]);
		proxy->fds[conn] = -1;
	}
}

static void proxy_stop(fake_proxy_t *proxy) {
	int i;
	for (i = 0; i < proxy->nconns; i++) {
		proxy_close_conn(proxy, i);
		belle_sip_free(proxy->bufs[i]);
		proxy->bufs[i] = NULL;
	}
	if (proxy->listen_fd >= 0) close(proxy->listen_fd);
	proxy->listen_fd = -1;
}

static void proxy_send(fake_proxy_t *proxy, int conn, const char *data) {
	size_t len = strlen(data);
	ssize_t ret;
	BC_ASSERT_NOT_EQUAL(proxy->fds[conn], -1, int, "%d");
	if (proxy->fds[conn] == -1) return;
	ret = send(proxy->fds[conn], data, len, 0);
	BC_ASSERT_EQUAL((int)ret, (int)len, int, "%d");
}

static void proxy_process_message(fake_proxy_t *proxy, int conn, const char *raw) {
	belle_sip_message_t *msg = belle_sip_message_parse(raw);
	BC_ASSERT_PTR_NOT_NULL(msg);
	if (!msg) return;
	belle_sip_object_ref(msg);
	if (belle_sip_message_is_request(msg)) {
		belle_sip_request_t *req = BELLE_SIP_REQUEST(msg);
		if (strcmp(belle_sip_request_get_method(req), "OPTIONS") == 0) {
			belle_sip_response_t *resp = belle_sip_response_create_from_request(req, 200);
			char *str;
			belle_sip_object_ref(resp);
			str = belle_sip_object_to_string(resp);
			proxy->options[conn]++;
			proxy_send(proxy, conn, str);
			belle_sip_free(str);
			belle_sip_object_unref(resp);
		}
	} else {
		int code = belle_sip_response_get_status_code(BELLE_SIP_RESPONSE(msg));
		belle_sip_message("Fake proxy: received [%i] on connection #%i", code, conn + 1);
		switch (code) {
			case 180:
				proxy->ringing[conn]++;
				break;
			case 486:
				proxy->busy[conn]++;
				break;
			case 503:
				if (proxy->total_503 == 0) {
					proxy->first_503_time = proxy->recv_time;
					proxy->first_503_conn = conn;
				}
				proxy->total_503++;
				proxy->unavailable[conn]++;
				break;
			default:
				break;
		}
	}
	belle_sip_object_unref(msg);
}

/* Splits the received bytes into messages. The messages of this test have no body except if Content-Length says so.*/
static void proxy_process_buffer(fake_proxy_t *proxy, int conn) {
	for (;;) {
		char *buf = proxy->bufs[conn];
		size_t len = proxy->lens[conn], skip = 0, msg_len;
		char *end, *cl;
		int body_len = 0;

		while (skip + 1 < len && buf[skip] == '\r' && buf[skip + 1] == '\n')
			skip += 2; /* keep-alives */
		if (skip) {
			memmove(buf, buf + skip, len - skip);
			len -= skip;
			proxy->lens[conn] = len;
		}
		buf[len] = '\0';
		end = strstr(buf, "\r\n\r\n");
		if (!end) return;
		*end = '\0';
		cl = strstr(buf, "Content-Length:");
		if (cl) body_len = atoi(cl + strlen("Content-Length:"));
		*end = '\r';
		msg_len = (size_t)(end - buf) + 4 + (size_t)body_len;
		if (msg_len > len) return;
		{
			char saved = buf[msg_len];
			buf[msg_len] = '\0';
			proxy_process_message(proxy, conn, buf);
			buf[msg_len] = saved;
		}
		memmove(buf, buf + msg_len, len - msg_len);
		proxy->lens[conn] = len - msg_len;
	}
}

/* Accepts new connections and reads what the phone sent, without blocking.*/
static void proxy_iterate(fake_proxy_t *proxy) {
	int i;
	for (;;) {
		int fd = accept(proxy->listen_fd, NULL, NULL);
		if (fd < 0) break;
		BC_ASSERT_TRUE(proxy->nconns < PROXY_MAX_CONNS);
		if (proxy->nconns >= PROXY_MAX_CONNS) {
			close(fd);
			break;
		}
		fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
		proxy->fds[proxy->nconns] = fd;
		proxy->bufs[proxy->nconns] = belle_sip_malloc0(PROXY_BUF_SIZE + 1);
		proxy->nconns++;
		belle_sip_message("Fake proxy: accepted connection #%i", proxy->nconns);
	}
	for (i = 0; i < proxy->nconns; i++) {
		for (;;) {
			ssize_t ret;
			if (proxy->fds[i] == -1 || proxy->lens[i] >= PROXY_BUF_SIZE) break;
			ret = recv(proxy->fds[i], proxy->bufs[i] + proxy->lens[i], PROXY_BUF_SIZE - proxy->lens[i], 0);
			if (ret > 0) {
				proxy->recv_time = belle_sip_time_ms();
				proxy->lens[i] += (size_t)ret;
				proxy_process_buffer(proxy, i);
			} else {
				if (ret == 0) proxy_close_conn(proxy, i); /* closed by the phone */
				break;
			}
		}
	}
}

/* Iterates the phone's stack and the proxy for timeout_ms, or until *counter >= value when counter is not NULL.*/
static int call_repair_wait_for(call_repair_test_t *test, int *counter, int value, int timeout_ms) {
	uint64_t end = belle_sip_time_ms() + (uint64_t)timeout_ms;
	do {
		belle_sip_stack_sleep(test->phone->stack, 10);
		proxy_iterate(&test->proxy);
		if (test->other_proxy.listen_fd >= 0) proxy_iterate(&test->other_proxy);
		if (counter && *counter >= value) return TRUE;
	} while (belle_sip_time_ms() < end);
	return counter == NULL;
}

static void phone_process_request_event(void *user_ctx, const belle_sip_request_event_t *event) {
	belle_sip_tester_endpoint_t *endpoint = (belle_sip_tester_endpoint_t *)user_ctx;
	call_repair_test_t *test = (call_repair_test_t *)endpoint->test_data;
	belle_sip_request_t *req = belle_sip_request_event_get_request(event);

	if (strcmp(belle_sip_request_get_method(req), "INVITE") != 0) return;
	test->invites++;
	test->invite_tr = belle_sip_provider_create_server_transaction(endpoint->provider, req);
	belle_sip_object_ref(test->invite_tr);
	belle_sip_server_transaction_send_response(test->invite_tr, belle_sip_response_create_from_request(req, 180));
}

static void phone_process_response_event(void *user_ctx, const belle_sip_response_event_t *event) {
	belle_sip_tester_endpoint_t *endpoint = (belle_sip_tester_endpoint_t *)user_ctx;
	call_repair_test_t *test = (call_repair_test_t *)endpoint->test_data;
	if (belle_sip_response_get_status_code(belle_sip_response_event_get_response(event)) == 200) test->options_ok++;
}

static void phone_process_io_error(void *user_ctx, const belle_sip_io_error_event_t *event) {
	belle_sip_tester_endpoint_t *endpoint = (belle_sip_tester_endpoint_t *)user_ctx;
	call_repair_test_t *test = (call_repair_test_t *)endpoint->test_data;
	belle_sip_object_t *source = belle_sip_io_error_event_get_source(event);
	if (source && source == (belle_sip_object_t *)test->invite_tr) {
		test->server_io_errors++;
		test->last_io_error_time = belle_sip_time_ms();
		belle_sip_message("INVITE server transaction [%p] lost its connection (io error #%i)", source,
		                  test->server_io_errors);
	}
}

static int call_repair_timeout_ms(call_repair_test_t *test) {
	return 32 * belle_sip_stack_get_timer_config(test->phone->stack)->T1;
}

static belle_sip_transaction_state_t invite_tr_state(call_repair_test_t *test) {
	return belle_sip_transaction_get_state(BELLE_SIP_TRANSACTION(test->invite_tr));
}

/* The phone answers the INVITE again, on its server transaction.*/
static void phone_send_response(call_repair_test_t *test, int code) {
	belle_sip_request_t *req = belle_sip_transaction_get_request(BELLE_SIP_TRANSACTION(test->invite_tr));
	belle_sip_server_transaction_send_response(test->invite_tr, belle_sip_response_create_from_request(req, code));
}

/* The phone sends an OPTIONS to a proxy, the way it re-registers after a connection loss: this opens a connection
 * if there is none.*/
static void phone_send_options_to(call_repair_test_t *test, fake_proxy_t *proxy) {
	belle_sip_provider_t *prov = test->phone->provider;
	char *uri = belle_sip_strdup_printf("sip:127.0.0.1:%i;transport=tcp", proxy->port);
	belle_sip_request_t *req = belle_sip_request_create(
	    belle_sip_uri_parse(uri), "OPTIONS", belle_sip_provider_create_call_id(prov),
	    belle_sip_header_cseq_create(1, "OPTIONS"),
	    belle_sip_header_from_create2("sip:phone@127.0.0.1", BELLE_SIP_RANDOM_TAG),
	    belle_sip_header_to_create2("sip:phone@127.0.0.1", NULL), belle_sip_header_via_new(), 70);
	belle_sip_client_transaction_t *tr = belle_sip_provider_create_client_transaction(prov, req);
	BC_ASSERT_EQUAL(belle_sip_client_transaction_send_request(tr), 0, int, "%d");
	belle_sip_free(uri);
}

static void phone_send_options(call_repair_test_t *test) {
	phone_send_options_to(test, &test->proxy);
}

/* The proxy sends an INVITE on the given connection. Its Via sent-by is the proxy's listening address, so that
 * responses sent after a drop go to a connection to that address.*/
static void proxy_send_invite(call_repair_test_t *test, int conn) {
	int lp_port = belle_sip_listening_point_get_port(test->phone->lp);
	char *invite = belle_sip_strdup_printf("INVITE sip:phone@127.0.0.1:%i;transport=tcp SIP/2.0\r\n"
	                                       "Via: SIP/2.0/TCP 127.0.0.1:%i;branch=z9hG4bK-call-repair-%p;rport\r\n"
	                                       "From: <sip:caller@127.0.0.1>;tag=proxy-tag\r\n"
	                                       "To: <sip:phone@127.0.0.1>\r\n"
	                                       "Call-ID: call-repair-%p\r\n"
	                                       "CSeq: 1 INVITE\r\n"
	                                       "Contact: <sip:caller@127.0.0.1:%i;transport=tcp>\r\n"
	                                       "Max-Forwards: 70\r\n"
	                                       "Content-Length: 0\r\n"
	                                       "\r\n",
	                                       lp_port, test->proxy.port, test, test, test->proxy.port);
	proxy_send(&test->proxy, conn, invite);
	belle_sip_free(invite);
}

/* Common start: connection #1, INVITE, 180 on connection #1, then the proxy closes connection #1.*/
static void call_repair_test_start(call_repair_test_t *test, belle_sip_listener_callbacks_t *cbs) {
	memset(test, 0, sizeof(*test));
	memset(cbs, 0, sizeof(*cbs));
	test->other_proxy.listen_fd = -1;
	cbs->process_request_event = phone_process_request_event;
	cbs->process_response_event = phone_process_response_event;
	cbs->process_io_error = phone_process_io_error;
	proxy_start(&test->proxy);
	test->phone = belle_sip_tester_create_endpoint("127.0.0.1", BELLE_SIP_LISTENING_POINT_RANDOM_PORT, "tcp", cbs);
	BC_ASSERT_PTR_NOT_NULL(test->phone->lp);
	test->phone->test_data = test;

	phone_send_options(test);
	BC_ASSERT_TRUE(call_repair_wait_for(test, &test->options_ok, 1, 5000));
	BC_ASSERT_EQUAL(test->proxy.nconns, 1, int, "%d");

	proxy_send_invite(test, 0);
	BC_ASSERT_TRUE(call_repair_wait_for(test, &test->proxy.ringing[0], 1, 5000));
	BC_ASSERT_EQUAL(test->invites, 1, int, "%d");
	BC_ASSERT_PTR_NOT_NULL(test->invite_tr);
	if (!test->invite_tr) return;
	BC_ASSERT_EQUAL(invite_tr_state(test), BELLE_SIP_TRANSACTION_PROCEEDING, int, "%d");

	/* The drop: the phone sees connection #1 closed, the INVITE server transaction starts its call-repair timer.*/
	proxy_close_conn(&test->proxy, 0);
	BC_ASSERT_TRUE(call_repair_wait_for(test, &test->server_io_errors, 1, 5000));
}

static void call_repair_test_end(call_repair_test_t *test, int last_conn) {
	if (test->invite_tr) {
		if (invite_tr_state(test) == BELLE_SIP_TRANSACTION_PROCEEDING) {
			phone_send_response(test, 486);
			BC_ASSERT_TRUE(call_repair_wait_for(test, &test->proxy.busy[last_conn], 1, 5000));
		}
		belle_sip_transaction_terminate(BELLE_SIP_TRANSACTION(test->invite_tr));
		belle_sip_object_unref(test->invite_tr);
		test->invite_tr = NULL;
	}
	call_repair_wait_for(test, NULL, 0, 200);
	belle_sip_tester_destroy_endpoint(test->phone);
	proxy_stop(&test->proxy);
	proxy_stop(&test->other_proxy);
}

/* After the drop, keeps the call ringing past 32*T1 (+4 s): no 503 may arrive, on any connection.*/
static void check_no_503_after_recovery(call_repair_test_t *test, uint64_t drop_time) {
	uint64_t deadline = drop_time + (uint64_t)call_repair_timeout_ms(test) + 4000;
	uint64_t now = belle_sip_time_ms();
	if (deadline > now) call_repair_wait_for(test, NULL, 0, (int)(deadline - now));
	belle_sip_message("Call repair test: %i ms after the drop, %i 503 received", (int)(belle_sip_time_ms() - drop_time),
	                  test->proxy.total_503);
	BC_ASSERT_EQUAL(test->proxy.total_503, 0, int, "%d");
	BC_ASSERT_EQUAL(invite_tr_state(test), BELLE_SIP_TRANSACTION_PROCEEDING, int, "%d");
}

/* Waits for the 503 of the call-repair timer and checks it comes 32*T1 after the drop.*/
static void check_503_after_drop(call_repair_test_t *test, uint64_t drop_time, int expected_conn) {
	int repair_ms = call_repair_timeout_ms(test);
	int delay;
	BC_ASSERT_TRUE(call_repair_wait_for(test, &test->proxy.total_503, 1, repair_ms + 5000));
	BC_ASSERT_EQUAL(test->proxy.total_503, 1, int, "%d");
	if (test->proxy.total_503 < 1) return;
	delay = (int)(test->proxy.first_503_time - drop_time);
	belle_sip_message("Call repair test: 503 received on connection #%i, %i ms after the drop (32*T1 = %i ms)",
	                  test->proxy.first_503_conn + 1, delay, repair_ms);
	bc_tester_printf(BELLE_SIP_LOG_MESSAGE, "CALL-REPAIR-503-DELAY-MS=%i", delay);
	BC_ASSERT_EQUAL(test->proxy.first_503_conn, expected_conn, int, "%d");
	BC_ASSERT_GREATER(delay, repair_ms - 1000, int, "%d");
	BC_ASSERT_LOWER(delay, repair_ms + 2000, int, "%d");
	BC_ASSERT_EQUAL(invite_tr_state(test), BELLE_SIP_TRANSACTION_COMPLETED, int, "%d");
}

/* The phone reconnects (OPTIONS on connection #2) then sends a 180 on the INVITE server transaction: it goes on
 * connection #2, which is already up. No 503 may follow.*/
static void ringing_call_recovered_on_new_connection(void) {
	call_repair_test_t test;
	belle_sip_listener_callbacks_t cbs;
	uint64_t drop_time;

	call_repair_test_start(&test, &cbs);
	if (!test.invite_tr) goto end;
	drop_time = test.last_io_error_time;

	phone_send_options(&test);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.options_ok, 2, 5000));
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");
	BC_ASSERT_EQUAL(test.proxy.options[1], 1, int, "%d");

	phone_send_response(&test, 180);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.proxy.ringing[1], 1, 5000));

	check_no_503_after_recovery(&test, drop_time);
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");
end:
	call_repair_test_end(&test, 1);
}

/* The phone sends the 180 with no connection to the proxy: the 180 opens connection #2. No 503 may follow.*/
static void ringing_call_recovered_by_response(void) {
	call_repair_test_t test;
	belle_sip_listener_callbacks_t cbs;
	uint64_t drop_time;

	call_repair_test_start(&test, &cbs);
	if (!test.invite_tr) goto end;
	drop_time = test.last_io_error_time;

	phone_send_response(&test, 180);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.proxy.ringing[1], 1, 5000));
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");

	check_no_503_after_recovery(&test, drop_time);
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");
end:
	call_repair_test_end(&test, 1);
}

/* The phone never reconnects: the call-repair timer answers 503 32*T1 after the drop, on a new connection.*/
static void ringing_call_not_recovered(void) {
	call_repair_test_t test;
	belle_sip_listener_callbacks_t cbs;

	call_repair_test_start(&test, &cbs);
	if (!test.invite_tr) goto end;

	check_503_after_drop(&test, test.last_io_error_time, 1);
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");
end:
	call_repair_test_end(&test, 1);
}

/* The phone reconnects and rings on connection #2, then connection #2 drops too: a new call-repair timer answers 503
 * 32*T1 after the second drop.*/
static void ringing_call_recovered_then_dropped_again(void) {
	call_repair_test_t test;
	belle_sip_listener_callbacks_t cbs;
	uint64_t first_drop_time;

	call_repair_test_start(&test, &cbs);
	if (!test.invite_tr) goto end;
	first_drop_time = test.last_io_error_time;

	phone_send_options(&test);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.options_ok, 2, 5000));
	phone_send_response(&test, 180);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.proxy.ringing[1], 1, 5000));

	call_repair_wait_for(&test, NULL, 0, 4000);
	BC_ASSERT_EQUAL(test.proxy.total_503, 0, int, "%d");
	proxy_close_conn(&test.proxy, 1);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.server_io_errors, 2, 5000));
	belle_sip_message("Call repair test: second drop %i ms after the first one",
	                  (int)(test.last_io_error_time - first_drop_time));

	check_503_after_drop(&test, test.last_io_error_time, 2);
end:
	call_repair_test_end(&test, 2);
}

/* The phone reconnects (OPTIONS on connection #2, like a re-REGISTER) but sends no response before the call-repair
 * timer fires: the timer finds connection #2 to the response's return hop up and keeps the call. The final response
 * then goes on connection #2.*/
static void ringing_call_recovered_by_new_connection_without_response(void) {
	call_repair_test_t test;
	belle_sip_listener_callbacks_t cbs;
	uint64_t drop_time;

	call_repair_test_start(&test, &cbs);
	if (!test.invite_tr) goto end;
	drop_time = test.last_io_error_time;

	phone_send_options(&test);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.options_ok, 2, 5000));
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");
	BC_ASSERT_EQUAL(test.proxy.options[1], 1, int, "%d");

	check_no_503_after_recovery(&test, drop_time);
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");

	phone_send_response(&test, 486);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.proxy.busy[1], 1, 5000));
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");
	BC_ASSERT_EQUAL(test.proxy.total_503, 0, int, "%d");
end:
	call_repair_test_end(&test, 1);
}

/* The phone reconnects, but to another proxy address only: nothing goes to the response's return hop, so the timer
 * answers 503 32*T1 after the drop, on a new connection to the original proxy.*/
static void ringing_call_reconnected_to_another_address_not_recovered(void) {
	call_repair_test_t test;
	belle_sip_listener_callbacks_t cbs;

	call_repair_test_start(&test, &cbs);
	if (!test.invite_tr) goto end;
	proxy_start(&test.other_proxy);

	phone_send_options_to(&test, &test.other_proxy);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.options_ok, 2, 5000));
	BC_ASSERT_EQUAL(test.other_proxy.nconns, 1, int, "%d");
	BC_ASSERT_EQUAL(test.other_proxy.options[0], 1, int, "%d");
	BC_ASSERT_EQUAL(test.proxy.nconns, 1, int, "%d");

	check_503_after_drop(&test, test.last_io_error_time, 1);
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");
	BC_ASSERT_EQUAL(test.other_proxy.nconns, 1, int, "%d");
	BC_ASSERT_EQUAL(test.other_proxy.total_503, 0, int, "%d");
end:
	call_repair_test_end(&test, 1);
}

/* Like the previous case until the call-repair timer has fired and kept connection #2, then connection #2 drops: the
 * transaction uses connection #2, so a new call-repair timer answers 503 32*T1 after the second drop.*/
static void ringing_call_recovered_without_response_then_dropped_again(void) {
	call_repair_test_t test;
	belle_sip_listener_callbacks_t cbs;
	uint64_t first_drop_time, deadline, now;

	call_repair_test_start(&test, &cbs);
	if (!test.invite_tr) goto end;
	first_drop_time = test.last_io_error_time;

	phone_send_options(&test);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.options_ok, 2, 5000));
	BC_ASSERT_EQUAL(test.proxy.nconns, 2, int, "%d");

	deadline = first_drop_time + (uint64_t)call_repair_timeout_ms(&test) + 1000;
	now = belle_sip_time_ms();
	if (deadline > now) call_repair_wait_for(&test, NULL, 0, (int)(deadline - now));
	BC_ASSERT_EQUAL(test.proxy.total_503, 0, int, "%d");
	BC_ASSERT_EQUAL(invite_tr_state(&test), BELLE_SIP_TRANSACTION_PROCEEDING, int, "%d");

	proxy_close_conn(&test.proxy, 1);
	BC_ASSERT_TRUE(call_repair_wait_for(&test, &test.server_io_errors, 2, 5000));
	belle_sip_message("Call repair test: second drop %i ms after the first one",
	                  (int)(test.last_io_error_time - first_drop_time));

	check_503_after_drop(&test, test.last_io_error_time, 2);
	BC_ASSERT_EQUAL(test.proxy.nconns, 3, int, "%d");
end:
	call_repair_test_end(&test, 2);
}

static test_t call_repair_tests[] = {
    TEST_NO_TAG("Ringing call recovered on a new connection", ringing_call_recovered_on_new_connection),
    TEST_NO_TAG("Ringing call recovered by its response", ringing_call_recovered_by_response),
    TEST_NO_TAG("Ringing call not recovered", ringing_call_not_recovered),
    TEST_NO_TAG("Ringing call recovered then dropped again", ringing_call_recovered_then_dropped_again),
    TEST_NO_TAG("Ringing call recovered by a new connection without a response",
                ringing_call_recovered_by_new_connection_without_response),
    TEST_NO_TAG("Ringing call reconnected to another address not recovered",
                ringing_call_reconnected_to_another_address_not_recovered),
    TEST_NO_TAG("Ringing call recovered without a response then dropped again",
                ringing_call_recovered_without_response_then_dropped_again)};

test_suite_t call_repair_test_suite = {"Call repair",
                                       NULL,
                                       NULL,
                                       belle_sip_tester_before_each,
                                       belle_sip_tester_after_each,
                                       sizeof(call_repair_tests) / sizeof(call_repair_tests[0]),
                                       call_repair_tests,
                                       0,
                                       0};

#endif /* _WIN32 */
