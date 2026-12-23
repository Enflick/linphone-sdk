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

#include "bctoolbox/tester.h"
#include "belle-sip/belle-sip.h"
#include "belle_sip_internal.h"
#include "belle_sip_tester.h"
#include "dns_last_good.h"
#include "fake_dns_server.h"

#define IPV4_SIP_DOMAIN "sip.linphone.org"
#define IPV4_SIP_IP "51.89.71.129"
#define IPV4_CNAME "stun.linphone.org"
#define IPV4_CNAME_IP "51.89.71.129"
#define IPV4_SIP_BAD_DOMAIN "dummy.linphone.org"
#define IPV4_MULTIRES_DOMAIN "yahoo.fr"

/* sip2.linphone.org has an IPv6 and an IPv4 IP*/
#define IPV6_SIP_DOMAIN "sip2.linphone.org"
#define IPV6_SIP_IP "2001:41d0:2:14b0::1"
#define IPV6_SIP_IPV4 "88.191.250.2"

#define SRV_DOMAIN "linphone.org"
#define SIP_PORT 5060

typedef struct resolver_endpoint {
	belle_sip_stack_t *stack;
	belle_sip_resolver_context_t *resolver_ctx;
	int resolve_done;
	int resolve_ko;
	bctbx_list_t *srv_list;
	belle_sip_resolver_results_t *results;
	const struct addrinfo *ai_list;
} resolver_endpoint_t;

static unsigned int wait_for(belle_sip_stack_t *stack, int *current_value, int expected_value, int timeout) {
#define ITER 1
	uint64_t begin, end;
	begin = belle_sip_time_ms();
	end = begin + timeout;
	while ((*current_value != expected_value) && (belle_sip_time_ms() < end)) {
		if (stack) belle_sip_stack_sleep(stack, ITER);
	}
	if (*current_value != expected_value) return FALSE;
	else return TRUE;
}

static void destroy_endpoint_stack(resolver_endpoint_t *endpoint) {
	if (endpoint->stack != NULL) {
		belle_sip_stack_sleep(endpoint->stack, 1);
		belle_sip_object_unref(endpoint->stack);
		endpoint->stack = NULL;
	}
}

static void init_endpoint_stack(resolver_endpoint_t *endpoint) {
	destroy_endpoint_stack(endpoint);
	endpoint->stack = belle_sip_stack_new(NULL);
}

static resolver_endpoint_t *create_endpoint(void) {
	resolver_endpoint_t *endpoint;
	endpoint = belle_sip_new0(resolver_endpoint_t);
	init_endpoint_stack(endpoint);
	return endpoint;
}

static void reset_endpoint(resolver_endpoint_t *endpoint) {
	endpoint->resolver_ctx = 0;
	endpoint->resolve_done = 0;
	endpoint->resolve_ko = 0;
	if (endpoint->results) {
		belle_sip_object_unref(endpoint->results);
		endpoint->results = NULL;
	}
	endpoint->ai_list = NULL;
	if (endpoint->srv_list) {
		bctbx_list_free_with_data(endpoint->srv_list, belle_sip_object_unref);
		endpoint->srv_list = NULL;
	}
}

static void destroy_endpoint(resolver_endpoint_t *endpoint) {
	reset_endpoint(endpoint);
	destroy_endpoint_stack(endpoint);
	belle_sip_free(endpoint);
	belle_sip_uninit_sockets();
}

static void a_resolve_done(void *data, belle_sip_resolver_results_t *results) {
	resolver_endpoint_t *client = (resolver_endpoint_t *)data;

	client->resolve_done = 1;
	belle_sip_object_ref(results);
	client->results = results;
	if (belle_sip_resolver_results_get_addrinfos(results)) {
		client->ai_list = belle_sip_resolver_results_get_addrinfos(results);
		client->resolve_done = 1;
	} else {
		client->resolve_ko = 1;
	}
}

static void srv_resolve_done(void *data, const char *name, belle_sip_list_t *srv_list, uint32_t ttl) {
	resolver_endpoint_t *client = (resolver_endpoint_t *)data;
	BELLESIP_UNUSED(name);
	client->resolve_done = 1;
	if (srv_list) {
		client->srv_list = srv_list;
		client->resolve_done = 1;
	} else client->resolve_ko = 1;
}

/* Successful IPv4 A query */
static void ipv4_a_query_engine(unsigned char dns_engine) {
	struct addrinfo *ai;
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_STREAM, IPV4_SIP_IP, SIP_PORT);
		if (ai) {
			BC_ASSERT_EQUAL(sock_in->sin_addr.s_addr, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, int, "%d");
			bctbx_freeaddrinfo(ai);
		}
	}

	destroy_endpoint(client);
}
static void ipv4_a_query(void) {
	ipv4_a_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_a_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* Cancel A query */
static void a_query_cancelled_engine(unsigned char dns_engine, bool_t destroy_stack) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();
	int i, dummy = 0;

	/* First run a successfull query, to the result is in the system cache */
	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);

	/* Then run 50 times a query and cancel it(just to try some race conditions) */
	for (i = 0; i < 50; i++) {
		reset_endpoint(client);
		client->resolver_ctx =
		    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
		BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
		/* cancel the query (do it immediately otherwise the result might arrive before the cancel) */
		belle_sip_resolver_context_cancel(client->resolver_ctx);
		BC_ASSERT_PTR_NULL(client->ai_list);
		if (destroy_stack == TRUE) {
			destroy_endpoint_stack(client);
			bctbx_sleep_ms(50);
			init_endpoint_stack(client);
			belle_sip_stack_set_dns_engine(client->stack, dns_engine);
		} else {
			/* wait a little (query result is already in the system cache so it shall be fast) to give the time a to
			 * potential answer to reach cancelled request */
			wait_for(client->stack, &dummy, 1, 50);
		}

		BC_ASSERT_TRUE(client->resolve_done == 0);
		BC_ASSERT_PTR_NULL(client->ai_list);
	}

	destroy_endpoint(client);
}

static void a_query_cancelled(void) {
	a_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, FALSE);
	a_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, TRUE);
#ifdef HAVE_DNS_SERVICE
	belle_sip_object_inhibit_leak_detector(TRUE); // leak detector is not thread safe
	a_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, FALSE);
	a_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, TRUE);
	belle_sip_object_inhibit_leak_detector(FALSE);
#endif /* HAVE_DNS_SERVICE */
}

/* Cancel a SRV query */
static void srv_query_cancelled_engine(unsigned char dns_engine, bool_t destroy_stack) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();
	int i, dummy = 0;

	/* First run a successfull query, to the result is in the system cache */
	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_srv(client->stack, "sip", "udp", SRV_DOMAIN, srv_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->srv_list);
	BC_ASSERT_NOT_EQUAL((unsigned int)belle_sip_list_size(client->srv_list), 0, unsigned int, "%u");
	if (client->srv_list && (belle_sip_list_size(client->srv_list) > 0)) {
		belle_sip_dns_srv_t *result_srv = belle_sip_list_nth_data(client->srv_list, 0);
		BC_ASSERT_EQUAL(belle_sip_dns_srv_get_port(result_srv), SIP_PORT, int, "%d");
	}

	/* Then run 50 times a query and cancel it(just to try some race conditions) */
	for (i = 0; i < 50; i++) {
		reset_endpoint(client);
		client->resolver_ctx =
		    belle_sip_stack_resolve_srv(client->stack, "sip", "udp", SRV_DOMAIN, srv_resolve_done, client);
		BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
		/* cancel the query (do it immediately otherwise the result might arrive before the cancel) */
		belle_sip_resolver_context_cancel(client->resolver_ctx);
		BC_ASSERT_TRUE(client->resolve_done == 0);
		BC_ASSERT_PTR_NULL(client->srv_list);

		if (destroy_stack == TRUE) {
			destroy_endpoint_stack(client);
			bctbx_sleep_ms(50);
			init_endpoint_stack(client);
			belle_sip_stack_set_dns_engine(client->stack, dns_engine);
		} else {
			/* wait a little (query result is already in the system cache so it shall be fast) to give the time a to
			 * potential answer to reach cancelled request */
			wait_for(client->stack, &dummy, 1, 50);
		}
		BC_ASSERT_EQUAL((unsigned int)belle_sip_list_size(client->srv_list), 0, unsigned int, "%u");
	}

	destroy_endpoint(client);
}
static void srv_query_cancelled(void) {
	srv_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, FALSE);
	srv_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, TRUE);
#ifdef HAVE_DNS_SERVICE
	belle_sip_object_inhibit_leak_detector(TRUE); // leak detector is not thread safe
	srv_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, FALSE);
	srv_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, TRUE);
	belle_sip_object_inhibit_leak_detector(FALSE);
#endif /* HAVE_DNS_SERVICE */
}

/* Cancel a SRV + A or AAAA query */
static void srv_a_query_cancelled_engine(unsigned char dns_engine, bool_t destroy_stack) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();
	int i, dummy = 0;

	/* First run a successfull query, to the result is in the system cache */
	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve(client->stack, "sip", "udp", SRV_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);

	/* Then run 50 times a query and cancel it(just to try some race conditions) */
	for (i = 0; i < 50; i++) {
		reset_endpoint(client);
		client->resolver_ctx =
		    belle_sip_stack_resolve(client->stack, "sip", "udp", SRV_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
		BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
		/* cancel the query (do it immediately otherwise the result might arrive before the cancel) */
		belle_sip_resolver_context_cancel(client->resolver_ctx);
		BC_ASSERT_TRUE(client->resolve_done == 0);
		BC_ASSERT_PTR_NULL(client->ai_list);

		/* wait a little (query result is already in the system cache so it shall be fast) to give the time a to
		 * potential answer to reach cancelled request */
		if (destroy_stack == TRUE) {
			destroy_endpoint_stack(client);
			bctbx_sleep_ms(50);
			init_endpoint_stack(client);
			belle_sip_stack_set_dns_engine(client->stack, dns_engine);
		} else {
			/* wait a little (query result is already in the system cache so it shall be fast) to give the time a to
			 * potential answer to reach cancelled request */
			wait_for(client->stack, &dummy, 1, 50);
		}
		BC_ASSERT_PTR_NULL(client->ai_list);
	}

	destroy_endpoint(client);
}
static void srv_a_query_cancelled(void) {
	srv_a_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, FALSE);
	srv_a_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, TRUE);
#ifdef HAVE_DNS_SERVICE
	belle_sip_object_inhibit_leak_detector(TRUE); // leak detector is not thread safe
	srv_a_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, FALSE);
	srv_a_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, TRUE);
	belle_sip_object_inhibit_leak_detector(FALSE);
#endif /* HAVE_DNS_SERVICE */
}

/* Cancel A+AAAA query */
static void aaaa_query_cancelled_engine(unsigned char dns_engine, bool_t destroy_stack) {
	int timeout;
	resolver_endpoint_t *client;
	int i, dummy = 0;

	if (!belle_sip_tester_ipv6_available()) {
		belle_sip_warning("Test skipped, IPv6 connectivity not available.");
		return;
	}
	client = create_endpoint();

	/* First run a successfull query, to the result is in the system cache */
	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV6_SIP_DOMAIN, SIP_PORT, AF_INET6, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);

	/* Then run 50 times a query and cancel it(just to try some race conditions) */
	for (i = 0; i < 50; i++) {
		reset_endpoint(client);
		client->resolver_ctx =
		    belle_sip_stack_resolve_a(client->stack, IPV6_SIP_DOMAIN, SIP_PORT, AF_INET6, a_resolve_done, client);
		BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
		/* cancel the query (do it immediately otherwise the result might arrive before the cancel) */
		belle_sip_resolver_context_cancel(client->resolver_ctx);
		BC_ASSERT_TRUE(client->resolve_done == 0);
		BC_ASSERT_PTR_NULL(client->ai_list);

		if (destroy_stack == TRUE) {
			destroy_endpoint_stack(client);
			bctbx_sleep_ms(50);
			init_endpoint_stack(client);
			belle_sip_stack_set_dns_engine(client->stack, dns_engine);
		} else {
			/* wait a little (query result is already in the system cache so it shall be fast) to give the time a to
			 * potential answer to reach cancelled request */
			wait_for(client->stack, &dummy, 1, 50);
		}
		BC_ASSERT_PTR_NULL(client->ai_list);
	}

	destroy_endpoint(client);
}
static void aaaa_query_cancelled(void) {
	aaaa_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, FALSE);
	aaaa_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, TRUE);
#ifdef HAVE_DNS_SERVICE
	belle_sip_object_inhibit_leak_detector(TRUE); // leak detector is not thread safe
	aaaa_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, FALSE);
	aaaa_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, TRUE);
	belle_sip_object_inhibit_leak_detector(FALSE);
#endif /* HAVE_DNS_SERVICE */
}

/* Cancel A query during timeout*/
static void timeout_query_cancelled_engine(unsigned char dns_engine, bool_t destroy_stack) {
	resolver_endpoint_t *client = create_endpoint();
	int i, dummy = 0;

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	belle_sip_stack_set_dns_timeout(client->stack, 0);
	/* Then run 50 times a query and cancel it(just to try some race conditions) */
	for (i = 0; i < 50; i++) {
		client->resolver_ctx =
		    belle_sip_stack_resolve_a(client->stack, "toto.com", SIP_PORT, AF_INET, a_resolve_done, client);
		BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
		/* cancel the query (do it immediately otherwise the result might arrive before the cancel) */
		belle_sip_resolver_context_cancel(client->resolver_ctx);
		BC_ASSERT_TRUE(client->resolve_done == 0);
		BC_ASSERT_PTR_NULL(client->ai_list);

		if (destroy_stack == TRUE) {
			destroy_endpoint_stack(client);
			bctbx_sleep_ms(50);
			init_endpoint_stack(client);
			belle_sip_stack_set_dns_engine(client->stack, dns_engine);
		} else {
			/* wait a little (query result is already in the system cache so it shall be fast) to give the time a to
			 * potential answer to reach cancelled request */
			wait_for(client->stack, &dummy, 1, 50);
		}
		BC_ASSERT_PTR_NULL(client->ai_list);
		reset_endpoint(client);
	}

	destroy_endpoint(client);
}
static void timeout_query_cancelled(void) {
	timeout_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, FALSE);
	timeout_query_cancelled_engine(BELLE_SIP_DNS_DNS_C, TRUE);
#ifdef HAVE_DNS_SERVICE
	belle_sip_object_inhibit_leak_detector(TRUE); // leak detector is not thread safe
	timeout_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, FALSE);
	timeout_query_cancelled_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE, TRUE);
	belle_sip_object_inhibit_leak_detector(FALSE);
#endif /* HAVE_DNS_SERVICE */
}

/* Successful IPv4 A query to a CNAME*/
/*This tests the recursion of dns.c*/
static void ipv4_cname_a_query_engine(unsigned char dns_engine) {
	struct addrinfo *ai;
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_CNAME, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_STREAM, IPV4_SIP_IP, SIP_PORT);
		if (ai) {
			BC_ASSERT_EQUAL(sock_in->sin_addr.s_addr, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, int, "%d");
			bctbx_freeaddrinfo(ai);
		}
	}

	destroy_endpoint(client);
}

static void ipv4_cname_a_query(void) {
	ipv4_cname_a_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_cname_a_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void local_query_engine(unsigned char dns_engine) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, "localhost", SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
	}
	destroy_endpoint(client);
}

static void local_query(void) {
	local_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	local_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* Successful IPv4 A query with no result */
static void ipv4_a_query_no_result_engine(unsigned char dns_engine) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_BAD_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_EQUAL(client->ai_list, NULL);

	destroy_endpoint(client);
}
static void ipv4_a_query_no_result(void) {
	ipv4_a_query_no_result_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_a_query_no_result_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* IPv4 A query send failure */
static void ipv4_a_query_send_failure_engine(unsigned char dns_engine) {
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	belle_sip_stack_set_resolver_send_error(client->stack, -1);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NULL(client->resolver_ctx);
	belle_sip_stack_set_resolver_send_error(client->stack, 0);

	destroy_endpoint(client);
}
static void ipv4_a_query_send_failure(void) {
	ipv4_a_query_send_failure_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_a_query_send_failure_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* IPv4 A query timeout */
static void ipv4_a_query_timeout_engine(unsigned char dns_engine) {

	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	belle_sip_stack_set_dns_timeout(client->stack, 0);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, "toto.com", SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, 2000));
	BC_ASSERT_PTR_EQUAL(client->ai_list, NULL);
	BC_ASSERT_EQUAL(client->resolve_ko, 1, int, "%d");
	destroy_endpoint(client);
}
static void ipv4_a_query_timeout(void) {
	ipv4_a_query_timeout_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_a_query_timeout_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* Successful IPv4 A query with multiple results */
static void ipv4_a_query_multiple_results_engine(unsigned char dns_engine) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_MULTIRES_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		BC_ASSERT_PTR_NOT_NULL(client->ai_list->ai_next);
	}

	destroy_endpoint(client);
}
static void ipv4_a_query_multiple_results(void) {
	ipv4_a_query_multiple_results_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_a_query_multiple_results_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void ipv4_a_query_with_v4mapped_results_engine(unsigned char dns_engine) {
	int timeout;
	resolver_endpoint_t *client;

	if (!belle_sip_tester_ipv6_available()) {
		belle_sip_warning("Test skipped, IPv6 connectivity not available.");
		return;
	}

	client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET6, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);

	destroy_endpoint(client);
}
static void ipv4_a_query_with_v4mapped_results(void) {
	ipv4_a_query_with_v4mapped_results_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_a_query_with_v4mapped_results_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* Successful IPv6 AAAA query */
static void ipv6_aaaa_query_engine(unsigned char dns_engine) {
	struct addrinfo *ai;
	int timeout;
	resolver_endpoint_t *client;

	if (!belle_sip_tester_ipv6_available()) {
		belle_sip_warning("Test skipped, IPv6 connectivity not available.");
		return;
	}

	client = create_endpoint();
	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV6_SIP_DOMAIN, SIP_PORT, AF_INET6, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		struct addrinfo *next;
		struct sockaddr_in6 *sock_in6 = (struct sockaddr_in6 *)client->ai_list->ai_addr;
		int ntohsi = ntohs(sock_in6->sin6_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		/*the IPv6 address shall return first, and must be a real ipv6 address*/
		BC_ASSERT_EQUAL(client->ai_list->ai_family, AF_INET6, int, "%d");
		BC_ASSERT_FALSE(IN6_IS_ADDR_V4MAPPED(&sock_in6->sin6_addr));
		ai = bctbx_ip_address_to_addrinfo(AF_INET6, SOCK_STREAM, IPV6_SIP_IP, SIP_PORT);
		BC_ASSERT_PTR_NOT_NULL(ai);
		if (ai) {
			struct in6_addr *ipv6_address = &((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr;
			int i;
			for (i = 0; i < 8; i++) {
				BC_ASSERT_EQUAL(sock_in6->sin6_addr.s6_addr[i], ipv6_address->s6_addr[i], int, "%d");
			}
			bctbx_freeaddrinfo(ai);
		}
		next = client->ai_list->ai_next;
		BC_ASSERT_PTR_NOT_NULL(next);
		if (next) {
			int ntohsi = ntohs(sock_in6->sin6_port);
			sock_in6 = (struct sockaddr_in6 *)next->ai_addr;
			BC_ASSERT_EQUAL(next->ai_family, AF_INET6, int, "%d");
			BC_ASSERT_TRUE(IN6_IS_ADDR_V4MAPPED(&sock_in6->sin6_addr));
			BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
			ai = bctbx_ip_address_to_addrinfo(AF_INET6, SOCK_STREAM, IPV6_SIP_IPV4, SIP_PORT);
			BC_ASSERT_PTR_NOT_NULL(ai);
			if (ai) {
				struct in6_addr *ipv6_address = &((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr;
				int i;
				for (i = 0; i < 8; i++) {
					BC_ASSERT_EQUAL(sock_in6->sin6_addr.s6_addr[i], ipv6_address->s6_addr[i], int, "%d");
				}
				bctbx_freeaddrinfo(ai);
			}
		}
	}
	destroy_endpoint(client);
}
static void ipv6_aaaa_query(void) {
	ipv6_aaaa_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv6_aaaa_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* Successful SRV query */
static void srv_query_engine(unsigned char dns_engine) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve_srv(client->stack, "sip", "udp", SRV_DOMAIN, srv_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->srv_list);
	BC_ASSERT_NOT_EQUAL((unsigned int)belle_sip_list_size(client->srv_list), 0, unsigned int, "%u");
	if (client->srv_list && (belle_sip_list_size(client->srv_list) > 0)) {
		belle_sip_dns_srv_t *result_srv = belle_sip_list_nth_data(client->srv_list, 0);
		BC_ASSERT_EQUAL(belle_sip_dns_srv_get_port(result_srv), SIP_PORT, int, "%d");
	}

	destroy_endpoint(client);
}
static void srv_query(void) {
	srv_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	srv_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* Successful SRV + A or AAAA queries */
static void srv_a_query_engine(unsigned char dns_engine) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve(client->stack, "sip", "udp", SRV_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);

	destroy_endpoint(client);
}
static void srv_a_query(void) {
	srv_a_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	srv_a_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* Successful SRV query with no result + A query */
static void srv_a_query_no_srv_result_engine(unsigned char dns_engine) {
	struct addrinfo *ai;
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve(client->stack, "sip", "udp", IPV4_CNAME, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_STREAM, IPV4_SIP_IP, SIP_PORT);
		if (ai) {
			BC_ASSERT_EQUAL(sock_in->sin_addr.s_addr, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, int, "%d");
			bctbx_freeaddrinfo(ai);
		}
	}

	destroy_endpoint(client);
}
static void srv_a_query_no_srv_result(void) {
	srv_a_query_no_srv_result_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	srv_a_query_no_srv_result_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void non_working_srv_a_query_engine(unsigned char dns_engine) {
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	belle_sip_stack_simulate_non_working_srv(client->stack, TRUE);
	client->resolver_ctx =
	    belle_sip_stack_resolve(client->stack, "sip", "udp", SRV_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	/* the results should arrive before the normal timeout (10s).*/
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, 5000));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);

	destroy_endpoint(client);
}

static void non_working_srv_a_query(void) {
	non_working_srv_a_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	non_working_srv_a_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void local_full_query_engine(unsigned char dns_engine) {
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	client->resolver_ctx =
	    belle_sip_stack_resolve(client->stack, "sip", "tcp", "localhost", SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
	}
	destroy_endpoint(client);
}
static void local_full_query(void) {
	local_full_query_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	local_full_query_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

/* No query needed because already resolved */
static void no_query_needed_engine(unsigned char dns_engine) {
	struct addrinfo *ai;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	client->resolver_ctx =
	    belle_sip_stack_resolve(client->stack, "sip", "udp", IPV4_SIP_IP, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(client->resolve_done);
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_STREAM, IPV4_SIP_IP, SIP_PORT);
		if (ai) {
			BC_ASSERT_EQUAL(sock_in->sin_addr.s_addr, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, int, "%d");
			bctbx_freeaddrinfo(ai);
		}
	}

	destroy_endpoint(client);
}
static void no_query_needed(void) {
	no_query_needed_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	no_query_needed_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void set_custom_resolv_conf(belle_sip_stack_t *stack, const char *ns[]) {
	char *resolv_file = bc_tester_file("tmp_resolv.conf");
	FILE *f = fopen(resolv_file, "w");
	BC_ASSERT_PTR_NOT_NULL(f);
	if (f) {
		int i;
		for (i = 0; i < 3; ++i) {
			if (ns[i] != NULL) {
				fprintf(f, "nameserver %s\n", ns[i]);
			} else break;
		}
		fclose(f);
	}
	belle_sip_stack_set_dns_resolv_conf_file(stack, resolv_file);
	free(resolv_file);
}

static void _dns_fallback(const char *nameservers[], unsigned char dns_engine) {
	struct addrinfo *ai;
	int timeout;
	resolver_endpoint_t *client = create_endpoint();

	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	set_custom_resolv_conf(client->stack, nameservers);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_STREAM, IPV4_SIP_IP, SIP_PORT);
		if (ai) {
			BC_ASSERT_EQUAL(sock_in->sin_addr.s_addr, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, int, "%d");
			bctbx_freeaddrinfo(ai);
		}
	}

	destroy_endpoint(client);
}

static void dns_fallback(void) {
	const char *nameservers[] = {"94.23.19.176", /*linphone.org ; this is not a name server, it will not respond*/
	                             "8.8.8.8",      /* public nameserver, should work*/
	                             NULL};
	_dns_fallback(nameservers, BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	_dns_fallback(nameservers, BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void dns_fallback_because_of_server_refused(void) {
	const char *nameservers[] = {"212.245.255.2", "8.8.8.8", /* public nameserver, should work*/
	                             NULL};
	_dns_fallback(nameservers, BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	_dns_fallback(nameservers, BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void dns_fallback_because_of_scope_link_ipv6(void) {
	const char *nameservers[] = {
	    "fe80::fdc5:99ef:ac05:5c55%enp0s25", /* Scope link IPv6 name server that will not respond */
	    "8.8.8.8",                           /* public nameserver, should work*/
	    NULL};
	_dns_fallback(nameservers, BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	_dns_fallback(nameservers, BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void dns_fallback_because_of_invalid_ipv6(void) {
	const char *nameservers[] = {"fe80::ba26:6cff:feb9:145c", /* Invalid IPv6 name server */
	                             "8.8.8.8",                   /* public nameserver, should work*/
	                             NULL};
	_dns_fallback(nameservers, BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	_dns_fallback(nameservers, BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void ipv6_dns_server_engine(unsigned char dns_engine) {
	struct addrinfo *ai;
	int timeout;
	resolver_endpoint_t *client;
	const char *nameservers[] = {"2001:4860:4860::8888", NULL};

	if (!belle_sip_tester_ipv6_available()) {
		belle_sip_warning("Test skipped, IPv6 connectivity not available.");
		return;
	}

	client = create_endpoint();
	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	set_custom_resolv_conf(client->stack, nameservers);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_STREAM, IPV4_SIP_IP, SIP_PORT);
		if (ai) {
			BC_ASSERT_EQUAL(sock_in->sin_addr.s_addr, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, int, "%d");
			bctbx_freeaddrinfo(ai);
		}
	}

	destroy_endpoint(client);
}
static void ipv6_dns_server(void) {
	ipv6_dns_server_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv6_dns_server_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

static void ipv4_and_ipv6_dns_server_engine(unsigned char dns_engine) {
	struct addrinfo *ai;
	int timeout;
	resolver_endpoint_t *client;
	const char *nameservers[] = {"8.8.8.8", "2a01:e00::2", NULL};

	if (!belle_sip_tester_ipv6_available()) {
		belle_sip_warning("Test skipped, IPv6 connectivity not available.");
		return;
	}
	client = create_endpoint();
	if (!BC_ASSERT_PTR_NOT_NULL(client)) return;
	belle_sip_stack_set_dns_engine(client->stack, dns_engine);
	timeout = belle_sip_stack_get_dns_timeout(client->stack);
	set_custom_resolv_conf(client->stack, nameservers);
	client->resolver_ctx =
	    belle_sip_stack_resolve_a(client->stack, IPV4_SIP_DOMAIN, SIP_PORT, AF_INET, a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, timeout));
	BC_ASSERT_PTR_NOT_EQUAL(client->ai_list, NULL);
	if (client->ai_list) {
		struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
		int ntohsi = (int)ntohs(sock_in->sin_port);
		BC_ASSERT_EQUAL(ntohsi, SIP_PORT, int, "%d");
		ai = bctbx_ip_address_to_addrinfo(AF_INET, SOCK_STREAM, IPV4_SIP_IP, SIP_PORT);
		if (ai) {
			BC_ASSERT_EQUAL(sock_in->sin_addr.s_addr, ((struct sockaddr_in *)ai->ai_addr)->sin_addr.s_addr, int, "%d");
			bctbx_freeaddrinfo(ai);
		}
	}

	destroy_endpoint(client);
}
static void ipv4_and_ipv6_dns_server(void) {
	ipv4_and_ipv6_dns_server_engine(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	ipv4_and_ipv6_dns_server_engine(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
#endif /* HAVE_DNS_SERVICE */
}

#ifdef HAVE_MDNS
static void mdns_register_callback(void *data, int error) {
	int *register_error = (int *)data;
	*register_error = error;
}

static void mdns_query_ipv4_or_ipv6(int family) {
	belle_sip_mdns_register_t *reg;
	resolver_endpoint_t *client;
	int register_error = -1;

	client = create_endpoint();

	reg = belle_sip_mdns_register("sip", "tcp", "test.linphone.local", NULL, 5060, 10, 100, 3600,
	                              mdns_register_callback, &register_error);
	BC_ASSERT_PTR_NOT_NULL(reg);
	BC_ASSERT_TRUE(wait_for(client->stack, &register_error, 0, 5000));

	client->resolver_ctx = belle_sip_stack_resolve(client->stack, "sip", "tcp", "test.linphone.local", 5060, family,
	                                               a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, 10000));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);

	belle_sip_mdns_unregister(reg);
	destroy_endpoint(client);
}

static void mdns_query(void) {
	mdns_query_ipv4_or_ipv6(AF_INET);
}

static void mdns_query_ipv6(void) {
	if (!belle_sip_tester_ipv6_available()) {
		belle_sip_warning("Test skipped, IPv6 connectivity not available.");
		return;
	}

	mdns_query_ipv4_or_ipv6(AF_INET6);
}

static void mdns_query_no_result(void) {
	resolver_endpoint_t *client;

	client = create_endpoint();

	/* Wait some time to be sure that the services from last test are stopped */
	wait_for(client->stack, &client->resolve_done, 1, 1000);

	client->resolver_ctx = belle_sip_stack_resolve(client->stack, "sip", "tcp", "test.linphone.local", 5060, AF_INET,
	                                               a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, 10000));
	BC_ASSERT_PTR_NULL(client->ai_list);

	destroy_endpoint(client);
}

static void mdns_query_multiple_result(void) {
	belle_sip_mdns_register_t *reg1, *reg2;
	resolver_endpoint_t *client;
	int register_error = -1;

	client = create_endpoint();

	reg1 = belle_sip_mdns_register("sip", "tcp", "test.linphone.local", "Register1", 5060, 20, 100, 3600,
	                               mdns_register_callback, &register_error);
	BC_ASSERT_PTR_NOT_NULL(reg1);
	BC_ASSERT_TRUE(wait_for(client->stack, &register_error, 0, 5000));

	register_error = -1;
	reg2 = belle_sip_mdns_register("sip", "tcp", "test.linphone.local", "Register2", 5070, 10, 100, 3600,
	                               mdns_register_callback, &register_error);
	BC_ASSERT_PTR_NOT_NULL(reg2);
	BC_ASSERT_TRUE(wait_for(client->stack, &register_error, 0, 5000));

	client->resolver_ctx = belle_sip_stack_resolve(client->stack, "sip", "tcp", "test.linphone.local", 5060, AF_INET,
	                                               a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, 10000));

	BC_ASSERT_PTR_NOT_NULL(client->ai_list);
	if (client->ai_list) {
		/* We need to know if we have two results, if ai_list is != NULL then we have one so we check ai_next */
		BC_ASSERT_PTR_NOT_NULL(client->ai_list->ai_next);

		/* The first adress should be the one registered on port 5070 since it has higher priority */
		if (client->ai_list->ai_addr->sa_family == AF_INET) {
			struct sockaddr_in *sock_in = (struct sockaddr_in *)client->ai_list->ai_addr;
			int ntohsi = (int)ntohs(sock_in->sin_port);
			BC_ASSERT_EQUAL(ntohsi, 5070, int, "%d");
		} else {
			struct sockaddr_in6 *sock_in = (struct sockaddr_in6 *)client->ai_list->ai_addr;
			int ntohsi = (int)ntohs(sock_in->sin6_port);
			BC_ASSERT_EQUAL(ntohsi, 5070, int, "%d");
		}
	}

	belle_sip_mdns_unregister(reg1);
	belle_sip_mdns_unregister(reg2);
	destroy_endpoint(client);
}

static void mdns_queries(void) {
	belle_sip_mdns_register_t *reg;
	resolver_endpoint_t *client;
	int register_error = -1;

	client = create_endpoint();

	/* Wait some time to be sure that the services from last test are stopped */
	wait_for(client->stack, &client->resolve_done, 1, 1000);

	reg = belle_sip_mdns_register("sip", "tcp", "test.linphone.local", NULL, 5060, 10, 100, 3600,
	                              mdns_register_callback, &register_error);
	BC_ASSERT_PTR_NOT_NULL(reg);
	BC_ASSERT_TRUE(wait_for(client->stack, &register_error, 0, 5000));

	client->resolver_ctx = belle_sip_stack_resolve(client->stack, "sip", "tcp", "test.linphone.local", 5060, AF_INET,
	                                               a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, 10000));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);

	reset_endpoint(client);
	wait_for(client->stack, &client->resolve_done, 1, 5000); // Wait 5 seconds

	client->resolver_ctx = belle_sip_stack_resolve(client->stack, "sip", "tcp", "test.linphone.local", 5060, AF_INET,
	                                               a_resolve_done, client);
	BC_ASSERT_PTR_NOT_NULL(client->resolver_ctx);
	BC_ASSERT_TRUE(wait_for(client->stack, &client->resolve_done, 1, 10000));
	BC_ASSERT_PTR_NOT_NULL(client->ai_list);

	belle_sip_mdns_unregister(reg);
	destroy_endpoint(client);
}
#endif

/*
 * Last good addresses (CALL-1296).
 *
 * With dns.c, a scripted DNS server on 127.0.0.1 gives every answer. Apple's DNS Service ignores the servers given to
 * the stack, so its cases use a name of the ".invalid" domain, that always fails (RFC 6761), and "localhost".
 */
#define LAST_GOOD_HOST "sip.last-good.example.org"
#define LAST_GOOD_INVALID_HOST "sip.last-good.invalid"
#define LAST_GOOD_SRV "_sip._tcp." LAST_GOOD_HOST
#define LAST_GOOD_TURN_SRV "_turn._udp." LAST_GOOD_HOST
#define LAST_GOOD_SRV_TARGET "target.last-good.example.org"
#define LAST_GOOD_SRV_TARGET2 "target2.last-good.example.org"
#define LAST_GOOD_HEADER "belle-sip-dns-last-good 1\n"
#define LAST_GOOD_PORT 5061
/* A lookup that waits for DNS until the default limit of 3 s. The lower limit proves the wait. The upper one is large
 * for a loaded machine, and still less than the limits of the resolver itself, 15 s by default. */
#define ASSERT_WAITED_3S(t)                                                                                            \
	BC_ASSERT_GREATER((t)->elapsed_ms, 2990, int, "%d");                                                               \
	BC_ASSERT_LOWER((t)->elapsed_ms, 8000, int, "%d")

#ifdef HAVE_DNS_SERVICE
/* Not in a header: only used to make answers that DNS Service can't be told to give. */
belle_sip_resolver_results_t *
belle_sip_resolver_results_create(const char *name, struct addrinfo *ai_list, belle_sip_list_t *srv_list, int ttl);
#endif

typedef struct last_good_tester {
	belle_sip_stack_t *stack;
	fake_dns_server_t *dns;
	unsigned char dns_engine;
	const char *host; /* the host whose lookups fail after break_dns() */
	const char *service, *transport; /* of the lookups with SRV */
	char *file;
	belle_sip_resolver_context_t *resolver_ctx;
	belle_sip_resolver_results_t *results;
	uint64_t start_ms;
	int elapsed_ms;
	int callback_count;
	bctbx_log_handler_t *log_handler;
	int log_count;
	char log_line[256];
} last_good_tester_t;

static void last_good_on_log(void *info, const char *domain, BctbxLogLevel level, const char *format, va_list args) {
	last_good_tester_t *t = (last_good_tester_t *)info;
	if (strncmp(format, "DNS last good fallback:", strlen("DNS last good fallback:")) != 0) return;
	t->log_count++;
	vsnprintf(t->log_line, sizeof(t->log_line), format, args);
	BC_ASSERT_EQUAL(level, BCTBX_LOG_ERROR, int, "%d");
	BC_ASSERT_STRING_EQUAL(domain, "belle-sip");
}

static void last_good_on_log_handler_destroy(bctbx_log_handler_t *handler) {
	bctbx_free(handler);
}

static void last_good_new_stack(last_good_tester_t *t, int max_age_s, int wait_ms) {
	bctbx_list_t *servers = bctbx_list_append(NULL, (void *)fake_dns_server_get_address(t->dns));
	if (t->stack) belle_sip_object_unref(t->stack);
	t->stack = belle_sip_stack_new(NULL);
	belle_sip_stack_set_dns_engine(t->stack, t->dns_engine);
	belle_sip_stack_set_dns_servers(t->stack, servers);
	bctbx_list_free(servers);
	belle_sip_stack_set_dns_last_good_fallback(t->stack, TRUE, t->file, max_age_s, wait_ms);
}

static last_good_tester_t *last_good_tester_new(unsigned char dns_engine) {
	last_good_tester_t *t = belle_sip_new0(last_good_tester_t);
	t->dns = fake_dns_server_new();
	t->dns_engine = dns_engine;
	t->host = dns_engine == BELLE_SIP_DNS_DNS_C ? LAST_GOOD_HOST : LAST_GOOD_INVALID_HOST;
	t->service = "sip";
	t->transport = "tcp";
	t->file = bc_tester_file("dns-last-good-test.txt");
	remove(t->file);
	t->log_handler = bctbx_create_log_handler(last_good_on_log, last_good_on_log_handler_destroy, t);
	bctbx_add_log_handler(t->log_handler);
	last_good_new_stack(t, 0, 0);
	return t;
}

static void last_good_tester_reset(last_good_tester_t *t) {
	if (t->results) belle_sip_object_unref(t->results);
	t->results = NULL;
	t->resolver_ctx = NULL;
	t->callback_count = 0;
	t->elapsed_ms = 0;
	t->log_count = 0;
	t->log_line[0] = '\0';
}

static void last_good_tester_destroy(last_good_tester_t *t) {
	last_good_tester_reset(t);
	belle_sip_stack_sleep(t->stack, 1);
	belle_sip_object_unref(t->stack);
	fake_dns_server_destroy(t->dns);
	bctbx_remove_log_handler(t->log_handler);
	remove(t->file);
	bc_free(t->file);
	belle_sip_free(t);
}

static void last_good_on_results(void *data, belle_sip_resolver_results_t *results) {
	last_good_tester_t *t = (last_good_tester_t *)data;
	t->callback_count++;
	t->elapsed_ms = (int)(belle_sip_time_ms() - t->start_ms);
	if (t->results) belle_sip_object_unref(t->results);
	t->results = (belle_sip_resolver_results_t *)belle_sip_object_ref(results);
}

static void last_good_start(last_good_tester_t *t, const char *host, int port, int family, bool_t with_srv) {
	last_good_tester_reset(t);
	t->start_ms = belle_sip_time_ms();
	if (with_srv) {
		t->resolver_ctx =
		    belle_sip_stack_resolve(t->stack, t->service, t->transport, host, port, family, last_good_on_results, t);
	} else {
		t->resolver_ctx = belle_sip_stack_resolve_a(t->stack, host, port, family, last_good_on_results, t);
	}
}

static void last_good_resolve(last_good_tester_t *t, const char *host, int port, int family, bool_t with_srv) {
	last_good_start(t, host, port, family, with_srv);
	wait_for(t->stack, &t->callback_count, 1, 20000);
	/* Whatever is left of the lookup must not notify again. */
	belle_sip_stack_sleep(t->stack, 50);
	BC_ASSERT_EQUAL(t->callback_count, 1, int, "%d");
}

static void last_good_break_dns(last_good_tester_t *t, fake_dns_failure_t failure) {
	fake_dns_server_fail(t->dns, LAST_GOOD_HOST, FakeDnsA, failure);
	fake_dns_server_fail(t->dns, LAST_GOOD_HOST, FakeDnsAAAA, failure);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV, FakeDnsSRV, failure);
	fake_dns_server_fail(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, failure);
}

/* Checks the addresses with their order, and that each has the port and the family. */
static void last_good_check_addresses(last_good_tester_t *t, const char *expected, int port, int family) {
	char addresses[512] = "";
	const struct addrinfo *ai;
	if (!BC_ASSERT_PTR_NOT_NULL(t->results)) return;
	for (ai = belle_sip_resolver_results_get_addrinfos(t->results); ai != NULL; ai = ai->ai_next) {
		char ip[INET6_ADDRSTRLEN] = "";
		int ai_port;
		if (ai->ai_family == AF_INET6) {
			struct sockaddr_in6 *addr = (struct sockaddr_in6 *)ai->ai_addr;
			inet_ntop(AF_INET6, &addr->sin6_addr, ip, sizeof(ip));
			ai_port = ntohs(addr->sin6_port);
		} else {
			struct sockaddr_in *addr = (struct sockaddr_in *)ai->ai_addr;
			inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip));
			ai_port = ntohs(addr->sin_port);
		}
		if (addresses[0]) strncat(addresses, ",", sizeof(addresses) - strlen(addresses) - 1);
		strncat(addresses, ip, sizeof(addresses) - strlen(addresses) - 1);
		BC_ASSERT_EQUAL(ai->ai_family, family, int, "%d");
		BC_ASSERT_EQUAL(ai_port, port, int, "%d");
	}
	BC_ASSERT_STRING_EQUAL(addresses, expected);
}

static void last_good_check_fresh(last_good_tester_t *t, const char *expected, int port, int family) {
	last_good_check_addresses(t, expected, port, family);
	if (t->results) BC_ASSERT_FALSE(belle_sip_resolver_results_is_remembered(t->results));
	BC_ASSERT_EQUAL(t->log_count, 0, int, "%d");
}

static void
last_good_check_remembered(last_good_tester_t *t, const char *expected, int port, int family, const char *status) {
	char prefix[256];
	int age = -1;
	last_good_check_addresses(t, expected, port, family);
	if (!t->results) return;
	BC_ASSERT_TRUE(belle_sip_resolver_results_is_remembered(t->results));
	BC_ASSERT_EQUAL(belle_sip_resolver_results_get_ttl(t->results), 30, int, "%d");
	BC_ASSERT_PTR_NULL(belle_sip_resolver_results_get_srv_records(t->results));
	/* One line for each use, whose text is stable. */
	BC_ASSERT_EQUAL(t->log_count, 1, int, "%d");
	snprintf(prefix, sizeof(prefix), "DNS last good fallback: using the remembered address of [%s], age [",
	         belle_sip_resolver_results_get_name(t->results));
	if (BC_ASSERT_TRUE(strncmp(t->log_line, prefix, strlen(prefix)) == 0)) {
		char suffix[64] = "";
		sscanf(t->log_line + strlen(prefix), "%d%63[^\n]", &age, suffix);
		snprintf(prefix, sizeof(prefix), "] s, lookup [%s]", status);
		BC_ASSERT_STRING_EQUAL(suffix, prefix);
	}
	BC_ASSERT_GREATER(age, 0, int, "%d");
}

/* Checks the age in the log line. It can be more than expected on a loaded machine. */
static void last_good_check_age(last_good_tester_t *t, int expected) {
	const char *field = strstr(t->log_line, "age [");
	int age = field ? atoi(field + strlen("age [")) : -1;
	BC_ASSERT_GREATER(age, expected, int, "%d");
	BC_ASSERT_LOWER(age, expected + 20, int, "%d");
}

static void last_good_check_failed(last_good_tester_t *t) {
	last_good_check_fresh(t, "", 0, 0);
}

/* Remembers these addresses, from a real lookup when the engine can give them. */
static void last_good_confirm(last_good_tester_t *t, const char *addresses, int family, int connected) {
	const struct addrinfo *ai;
	if (t->dns_engine == BELLE_SIP_DNS_DNS_C) {
		char expected[256] = "";
		fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, addresses);
		if (family == AF_INET) snprintf(expected, sizeof(expected), "%s", addresses);
		last_good_resolve(t, t->host, LAST_GOOD_PORT, family, FALSE);
		if (family == AF_INET) last_good_check_fresh(t, expected, LAST_GOOD_PORT, family);
	} else {
#ifdef HAVE_DNS_SERVICE
		char list[256];
		char *ip = list, *next;
		struct addrinfo *ai_list = NULL, **last = &ai_list;
		snprintf(list, sizeof(list), "%s", addresses);
		for (; ip; ip = next) {
			next = strchr(ip, ',');
			if (next) *next++ = '\0';
			*last =
			    bctbx_ip_address_to_addrinfo(family == AF_INET ? AF_INET : AF_INET6, SOCK_STREAM, ip, LAST_GOOD_PORT);
			last = &(*last)->ai_next;
		}
		last_good_tester_reset(t);
		t->results = belle_sip_resolver_results_create(t->host, ai_list, NULL, 60);
#endif
	}
	if (!BC_ASSERT_PTR_NOT_NULL(t->results)) return;
	ai = belle_sip_resolver_results_get_addrinfos(t->results);
	for (; connected > 0 && ai; --connected)
		ai = ai->ai_next;
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, ai, FALSE);
}

static void last_good_write_file(const last_good_tester_t *t, const char *content) {
	FILE *f = fopen(t->file, "wb");
	if (!BC_ASSERT_PTR_NOT_NULL(f)) return;
	fputs(content, f);
	fclose(f);
}

static void last_good_check_file(const last_good_tester_t *t, const char *expected) {
	char content[4096] = "";
	FILE *f = fopen(t->file, "rb");
	if (f) {
		content[fread(content, 1, sizeof(content) - 1, f)] = '\0';
		fclose(f);
	}
	BC_ASSERT_STRING_EQUAL(content, expected);
}

static bool_t last_good_file_exists(const char *path) {
	return bctbx_file_exist(path) == 0;
}

/* Reads the only host of the file. Returns its time, or 0. */
static long long
last_good_read_file_of(const last_good_tester_t *t, const char *expected_host, const char *expected_addresses) {
	char header[64] = "", host[256] = "", addresses[256] = "";
	long long confirmed = 0;
	int fields = 0;
	FILE *f = fopen(t->file, "rb");
	if (f) {
		BC_ASSERT_PTR_NOT_NULL(fgets(header, sizeof(header), f));
		fields = fscanf(f, "%255s %lld %255s", host, &confirmed, addresses);
		BC_ASSERT_EQUAL(fgetc(f), '\n', int, "%d");
		BC_ASSERT_EQUAL(fgetc(f), EOF, int, "%d");
		fclose(f);
	}
	BC_ASSERT_EQUAL(fields, 3, int, "%d");
	BC_ASSERT_STRING_EQUAL(header, LAST_GOOD_HEADER);
	BC_ASSERT_STRING_EQUAL(host, expected_host);
	BC_ASSERT_STRING_EQUAL(addresses, expected_addresses);
	return confirmed;
}

static long long last_good_read_file(const last_good_tester_t *t, const char *expected_addresses) {
	return last_good_read_file_of(t, t->host, expected_addresses);
}

/* Confirms the last answer like a TLS handshake with one of its addresses. */
static void last_good_confirm_by_handshake(last_good_tester_t *t, int connected) {
	const struct addrinfo *ai;
	if (!BC_ASSERT_PTR_NOT_NULL(t->results)) return;
	ai = belle_sip_resolver_results_get_addrinfos(t->results);
	for (; connected > 0 && ai; --connected)
		ai = ai->ai_next;
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, ai, TRUE);
}

static void last_good_run(void (*test)(unsigned char dns_engine)) {
	test(BELLE_SIP_DNS_DNS_C);
#ifdef HAVE_DNS_SERVICE
	belle_sip_object_inhibit_leak_detector(TRUE); // leak detector is not thread safe
	test(BELLE_SIP_DNS_APPLE_DNS_SERVICE);
	belle_sip_object_inhibit_leak_detector(FALSE);
#endif /* HAVE_DNS_SERVICE */
}

static void last_good_failed_lookup_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);

	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_check_age(t, 0);
	BC_ASSERT_LOWER(t->elapsed_ms, 1500, int, "%d"); /* at once, not after the wait */

	/* The combined lookup fails when both its SRV and its address queries fail. */
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	BC_ASSERT_LOWER(t->elapsed_ms, 1500, int, "%d");
	last_good_tester_destroy(t);
}

static void last_good_failed_lookup(void) {
	last_good_run(last_good_failed_lookup_engine);
}

static void last_good_refused_lookup(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsRefused);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	BC_ASSERT_LOWER(t->elapsed_ms, 2900, int, "%d");
	last_good_tester_destroy(t);
}

/* The lookup can't even start: the answer is given before the function returns, as without the fallback.
 * Only with dns.c: with DNS Service, the simulated error releases a timer that was never resumed, which aborts. */
static void last_good_send_failure(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	belle_sip_stack_set_resolver_send_error(t->stack, -1);
	last_good_start(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	BC_ASSERT_PTR_NULL(t->resolver_ctx);
	BC_ASSERT_EQUAL(t->callback_count, 1, int, "%d");
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	belle_sip_stack_sleep(t->stack, 3500);
	BC_ASSERT_EQUAL(t->callback_count, 1, int, "%d");
	last_good_tester_destroy(t);
}

static void last_good_empty_answer(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsEmpty);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	BC_ASSERT_LOWER(t->elapsed_ms, 1500, int, "%d");
	last_good_tester_destroy(t);
}

#ifdef HAVE_DNS_SERVICE
/* Suspends the queue that gives the answers of DNS Service, as soon as the next lookup has started its queries. Each
 * query starts from this queue, so it can't be suspended before. Suspending it after the start is too late: the answer
 * can already be there. So this waits in the queue, which makes a query wait behind it, and then queues the next step
 * right behind that query. */
static void last_good_suspend_queue_after(dispatch_queue_t queue, int queries) {
	dispatch_async(queue, ^{
	  bctbx_sleep_ms(100);
	  if (queries > 1) {
		  last_good_suspend_queue_after(queue, queries - 1);
	  } else {
		  dispatch_async(queue, ^{
			dispatch_suspend(queue);
		  });
	  }
	});
}
#endif

/* Starts a lookup that gets no answer from DNS. */
static void last_good_resolve_without_answer(last_good_tester_t *t, int family, bool_t with_srv) {
	last_good_break_dns(t, FakeDnsDrop);
#ifdef HAVE_DNS_SERVICE
	if (t->dns_engine == BELLE_SIP_DNS_APPLE_DNS_SERVICE) {
		/* DNS Service can't be told not to answer, but its answers come through this queue. */
		last_good_suspend_queue_after(t->stack->dns_service_queue, (with_srv ? 1 : 0) + (family == AF_INET ? 1 : 2));
		last_good_start(t, t->host, LAST_GOOD_PORT, family, with_srv);
		wait_for(t->stack, &t->callback_count, 1, 20000);
		dispatch_resume(t->stack->dns_service_queue);
		/* The answer to the cancelled query arrives now. */
		belle_sip_stack_sleep(t->stack, 200);
		BC_ASSERT_EQUAL(t->callback_count, 1, int, "%d");
		return;
	}
#endif
	last_good_resolve(t, t->host, LAST_GOOD_PORT, family, with_srv);
}

static void last_good_timed_out_lookup_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_resolve_without_answer(t, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "timeout");
	ASSERT_WAITED_3S(t);

	/* With the A and AAAA queries */
	last_good_resolve_without_answer(t, AF_INET6, FALSE);
	last_good_check_remembered(t, "::ffff:192.0.2.1", LAST_GOOD_PORT, AF_INET6, "timeout");
	ASSERT_WAITED_3S(t);
	last_good_tester_destroy(t);
}

static void last_good_timed_out_lookup(void) {
	last_good_run(last_good_timed_out_lookup_engine);
}

static void last_good_timed_out_lookup_with_srv_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_resolve_without_answer(t, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "timeout");
	ASSERT_WAITED_3S(t);
	last_good_tester_destroy(t);
}

static void last_good_timed_out_lookup_with_srv(void) {
	last_good_run(last_good_timed_out_lookup_with_srv_engine);
}

static void last_good_fresh_answer_wins(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);

	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_fresh(t, "198.51.100.1", LAST_GOOD_PORT, AF_INET);
	BC_ASSERT_EQUAL(belle_sip_resolver_results_get_ttl(t->results), 60, int, "%d");

	/* A slow answer, but before the limit */
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 1800);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_fresh(t, "198.51.100.1", LAST_GOOD_PORT, AF_INET);
	BC_ASSERT_GREATER(t->elapsed_ms, 1790, int, "%d");
	BC_ASSERT_LOWER(t->elapsed_ms, 2900, int, "%d");
	last_good_tester_destroy(t);
}

/* The address arrives after 1 s and the SRV answer never does. Without the 3 s limit, the resolver gives SRV 3 s more
 * after the address, so 4 s in all. */
static void last_good_fresh_address_before_slow_srv(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);

	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 1000);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_fresh(t, "198.51.100.1", LAST_GOOD_PORT, AF_INET);
	BC_ASSERT_EQUAL(belle_sip_resolver_results_get_ttl(t->results), 60, int, "%d");
	ASSERT_WAITED_3S(t);
	BC_ASSERT_LOWER(t->elapsed_ms, 3900, int, "%d");

	/* Same with neither the SRV nor the AAAA answer */
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, TRUE);
	last_good_check_fresh(t, "::ffff:198.51.100.1", LAST_GOOD_PORT, AF_INET6);
	ASSERT_WAITED_3S(t);
	BC_ASSERT_LOWER(t->elapsed_ms, 3900, int, "%d");
	last_good_tester_destroy(t);
}

static void last_good_fresh_address_before_slow_aaaa(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);

	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1,198.51.100.2");
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 1000);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_check_fresh(t, "::ffff:198.51.100.1,::ffff:198.51.100.2", LAST_GOOD_PORT, AF_INET6);
	ASSERT_WAITED_3S(t);
	BC_ASSERT_LOWER(t->elapsed_ms, 3900, int, "%d"); /* without the 3 s limit, AAAA gets 3 s more after the address */

	/* The other way round: IPv6 may not work on this network, so the remembered IPv4 address comes first. */
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsAAAA, 60, "2001:db8::1");
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 5000);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_check_remembered(t, "::ffff:192.0.2.1,2001:db8::1", LAST_GOOD_PORT, AF_INET6, "timeout");
	last_good_check_age(t, 5003); /* the wait included */
	ASSERT_WAITED_3S(t);

	/* A handshake with the fresh IPv6 address tells nothing about the remembered one. */
	last_good_confirm_by_handshake(t, 1);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_check_remembered(t, "::ffff:192.0.2.1", LAST_GOOD_PORT, AF_INET6, "failed");
	last_good_check_age(t, 5003);

	/* One with the remembered address renews it, and doesn't save the IPv6 one. */
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsAAAA, 60, "2001:db8::1");
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_confirm_by_handshake(t, 0);
	last_good_read_file(t, "192.0.2.1");
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_check_remembered(t, "::ffff:192.0.2.1", LAST_GOOD_PORT, AF_INET6, "failed");
	last_good_check_age(t, 0);
	last_good_tester_destroy(t);
}

/* The A answer of the host waits for AAAA when the SRV answer arrives and cancels the lookup of the host. The target
 * then gives no address, so the one of the host is used. */
static void last_good_fresh_address_before_srv_target_without_answer(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);

	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	fake_dns_server_answer(t->dns, LAST_GOOD_SRV, FakeDnsSRV, 60, "5070 " LAST_GOOD_SRV_TARGET);
	fake_dns_server_set_delay(t->dns, LAST_GOOD_SRV, FakeDnsSRV, 1000);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsDrop);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsAAAA, FakeDnsDrop);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, TRUE);
	last_good_check_fresh(t, "::ffff:198.51.100.1", LAST_GOOD_PORT, AF_INET6);
	ASSERT_WAITED_3S(t);
	BC_ASSERT_GREATER(fake_dns_server_get_query_count(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA), 1, int, "%d");

	/* Same if the lookup of the target fails, which ends the whole lookup */
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsNxDomain);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsAAAA, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, TRUE);
	last_good_check_fresh(t, "::ffff:198.51.100.1", LAST_GOOD_PORT, AF_INET6);
	BC_ASSERT_LOWER(t->elapsed_ms, 2900, int, "%d");
	last_good_tester_destroy(t);
}

static void last_good_srv_target(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);

	/* The lookup of the target fails, so the whole lookup does: the address is the one of the host, with its port. */
	last_good_break_dns(t, FakeDnsNxDomain);
	fake_dns_server_answer(t->dns, LAST_GOOD_SRV, FakeDnsSRV, 60, "5070 " LAST_GOOD_SRV_TARGET);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	BC_ASSERT_EQUAL(fake_dns_server_get_query_count(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA), 1, int, "%d");

	/* Same if DNS doesn't answer for the target */
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsDrop);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "timeout");
	ASSERT_WAITED_3S(t);

	/* A SIP address that comes from SRV is given, but never remembered, neither for the host nor for the target. */
	fake_dns_server_answer(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, 60, "203.0.113.1");
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_fresh(t, "203.0.113.1", 5070, AF_INET);
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, belle_sip_resolver_results_get_addrinfos(t->results),
	                                      TRUE);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsNxDomain);
	last_good_resolve(t, LAST_GOOD_SRV_TARGET, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	last_good_read_file(t, "192.0.2.1");
	last_good_tester_destroy(t);
}

/* The lookup of an SRV target must not give what the stack remembers for the name of this target. */
static void last_good_srv_target_with_remembered_address(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	char content[256];
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 203.0.113.9\n", LAST_GOOD_SRV_TARGET,
	         (long long)time(NULL));
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);

	last_good_break_dns(t, FakeDnsNxDomain);
	fake_dns_server_answer(t->dns, LAST_GOOD_SRV, FakeDnsSRV, 60, "5070 " LAST_GOOD_SRV_TARGET);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsNxDomain);
	last_good_resolve(t, LAST_GOOD_SRV_TARGET, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "203.0.113.9", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_failed(t);
	last_good_tester_destroy(t);
}

static void last_good_changed_address_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	last_good_read_file(t, "192.0.2.1,192.0.2.2");
	last_good_confirm(t, "198.51.100.1", AF_INET, 0);
	last_good_read_file(t, "198.51.100.1");
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "198.51.100.1", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_tester_destroy(t);
}

static void last_good_changed_address(void) {
	last_good_run(last_good_changed_address_engine);
}

static void last_good_several_addresses_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1,192.0.2.2,192.0.2.3", AF_INET, 1);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.2,192.0.2.1,192.0.2.3", LAST_GOOD_PORT, AF_INET, "failed");

	/* No more than 8 are remembered. */
	last_good_confirm(t,
	                  "192.0.2.1,192.0.2.2,192.0.2.3,192.0.2.4,192.0.2.5,192.0.2.6,192.0.2.7,192.0.2.8,192.0.2.9,"
	                  "192.0.2.10",
	                  AF_INET, 8);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.9,192.0.2.1,192.0.2.2,192.0.2.3,192.0.2.4,192.0.2.5,192.0.2.6,192.0.2.7",
	                           LAST_GOOD_PORT, AF_INET, "failed");
	last_good_tester_destroy(t);
}

static void last_good_several_addresses(void) {
	last_good_run(last_good_several_addresses_engine);
}

static void last_good_ipv4_with_ipv6_on_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	const char *mapped = "::ffff:192.0.2.1,::ffff:192.0.2.2";

	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsAAAA, 60, "2001:db8::1");
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET6, 0);
	if (dns_engine == BELLE_SIP_DNS_DNS_C) {
		last_good_check_fresh(t, "2001:db8::1,::ffff:192.0.2.1,::ffff:192.0.2.2", LAST_GOOD_PORT, AF_INET6);
	}
	last_good_read_file(t, "192.0.2.1,192.0.2.2");

	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_check_remembered(t, mapped, LAST_GOOD_PORT, AF_INET6, "failed");
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_UNSPEC, FALSE);
	last_good_check_remembered(t, mapped, LAST_GOOD_PORT, AF_INET6, "failed");
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, TRUE);
	last_good_check_remembered(t, mapped, LAST_GOOD_PORT, AF_INET6, "failed");
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_tester_destroy(t);
}

static void last_good_ipv4_with_ipv6_on(void) {
	last_good_run(last_good_ipv4_with_ipv6_on_engine);
}

static void last_good_another_port_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0); /* with port 5061 */
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, 443, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "failed");
	last_good_resolve(t, t->host, 443, AF_INET6, FALSE);
	last_good_check_remembered(t, "::ffff:192.0.2.1", 443, AF_INET6, "failed");
	last_good_tester_destroy(t);
}

static void last_good_another_port(void) {
	last_good_run(last_good_another_port_engine);
}

/* 10 s on each side of the limit, so that a slow machine doesn't matter. */
static void last_good_max_age_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);

	/* The default is one day. */
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 86400 - 10);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 86400 + 10);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);

	/* Another value */
	belle_sip_stack_set_dns_last_good_fallback(t->stack, TRUE, t->file, 100, 0);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 0);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 100 - 10);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 100 + 10);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	last_good_tester_destroy(t);
}

static void last_good_max_age(void) {
	last_good_run(last_good_max_age_engine);
}

static void last_good_clock_moved_back_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, -60);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);

	/* A new confirmation replaces the time in the future, in the file too. */
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	BC_ASSERT_LOWER((long)(last_good_read_file(t, "192.0.2.1") - (long long)time(NULL)), -59L, long, "%ld");
	last_good_tester_destroy(t);
}

static void last_good_clock_moved_back(void) {
	last_good_run(last_good_clock_moved_back_engine);
}

static void last_good_cancelled_lookup_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	int with_srv, family_index;
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsDrop);

	/* At once, for all the kinds of lookup */
	for (with_srv = FALSE; with_srv <= TRUE; ++with_srv) {
		for (family_index = 0; family_index < 2; ++family_index) {
			last_good_start(t, t->host, LAST_GOOD_PORT, family_index ? AF_INET6 : AF_INET, (bool_t)with_srv);
			if (!BC_ASSERT_PTR_NOT_NULL(t->resolver_ctx)) continue;
			belle_sip_object_ref(t->resolver_ctx);
			BC_ASSERT_EQUAL(belle_sip_resolver_context_cancel(t->resolver_ctx), 0, int, "%d");
			BC_ASSERT_EQUAL(belle_sip_resolver_context_cancel(t->resolver_ctx), -1, int, "%d");
			belle_sip_object_unref(t->resolver_ctx);
			BC_ASSERT_EQUAL(t->callback_count, 0, int, "%d");
		}
	}

	if (dns_engine == BELLE_SIP_DNS_DNS_C) {
		/* Just before the limit, while a fresh address waits for the SRV answer */
		fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
		last_good_start(t, t->host, LAST_GOOD_PORT, AF_INET6, TRUE);
		belle_sip_object_ref(t->resolver_ctx);
		belle_sip_stack_sleep(t->stack, 2800);
		BC_ASSERT_EQUAL(belle_sip_resolver_context_cancel(t->resolver_ctx), 0, int, "%d");
		belle_sip_object_unref(t->resolver_ctx);
	}

	/* No callback ever */
	belle_sip_stack_sleep(t->stack, 6000);
	BC_ASSERT_EQUAL(t->callback_count, 0, int, "%d");
	BC_ASSERT_EQUAL(t->log_count, 0, int, "%d");

	/* After the answer, it does nothing. */
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_start(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	if (t->resolver_ctx) { /* NULL if the answer has come at once: nothing to cancel then */
		belle_sip_object_ref(t->resolver_ctx);
		BC_ASSERT_TRUE(wait_for(t->stack, &t->callback_count, 1, 2000));
		BC_ASSERT_EQUAL(belle_sip_resolver_context_cancel(t->resolver_ctx), -1, int, "%d");
		belle_sip_object_unref(t->resolver_ctx);
	}
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	belle_sip_stack_sleep(t->stack, 3500);
	BC_ASSERT_EQUAL(t->callback_count, 1, int, "%d");
	last_good_tester_destroy(t);
}

static void last_good_cancelled_lookup(void) {
	last_good_run(last_good_cancelled_lookup_engine);
}

static void last_good_remembered_answer_never_confirms_itself_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);

	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 50000);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_check_age(t, 50000);
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, belle_sip_resolver_results_get_addrinfos(t->results),
	                                      FALSE);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 60000);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_check_age(t, 60000);

	/* But a TLS handshake confirms it. */
	if (belle_sip_resolver_results_get_addrinfos(t->results)) {
		belle_sip_stack_dns_last_good_confirm(t->stack, t->results,
		                                      belle_sip_resolver_results_get_addrinfos(t->results)->ai_next, TRUE);
	}
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 60000 + 86400 - 5);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.2,192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 60000 + 86400 + 5);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	last_good_tester_destroy(t);
}

static void last_good_remembered_answer_never_confirms_itself(void) {
	last_good_run(last_good_remembered_answer_never_confirms_itself_engine);
}

static void last_good_no_remembered_address(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_break_dns(t, FakeDnsDrop);
	belle_sip_stack_set_dns_timeout(t->stack, 5000);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	/* The resolver checks its own limit every second. */
	BC_ASSERT_GREATER(t->elapsed_ms, 4990, int, "%d");
	BC_ASSERT_LOWER(t->elapsed_ms, 6500, int, "%d");
	last_good_tester_destroy(t);
}

/* The address is still usable when the lookup starts, but not when the wait ends: it expires between 4 and 5 s after
 * its confirmation, and the wait is 6 s. So the lookup can start up to 4 s late. */
static void last_good_expired_during_the_wait(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_new_stack(t, 0, 6000);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsDrop);
	belle_sip_stack_set_dns_timeout(t->stack, 7000);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 86400 - 4);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	BC_ASSERT_GREATER(t->elapsed_ms, 6990, int, "%d");
	BC_ASSERT_LOWER(t->elapsed_ms, 12000, int, "%d");

	/* A fresh IPv6 address is then used alone, at the end of the wait. */
	belle_sip_stack_set_dns_timeout(t->stack, 15000);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 0);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsAAAA, 60, "2001:db8::1");
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 86400 - 4);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_check_fresh(t, "2001:db8::1", LAST_GOOD_PORT, AF_INET6);
	BC_ASSERT_GREATER(t->elapsed_ms, 5990, int, "%d");
	BC_ASSERT_LOWER(t->elapsed_ms, 9000, int, "%d");
	last_good_tester_destroy(t);
}

static void last_good_another_wait(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsDrop);
	belle_sip_stack_set_dns_last_good_fallback(t->stack, TRUE, t->file, 86400, 1000);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "timeout");
	BC_ASSERT_GREATER(t->elapsed_ms, 990, int, "%d");
	BC_ASSERT_LOWER(t->elapsed_ms, 1500, int, "%d");

	/* Values that aren't positive mean the default ones. */
	belle_sip_stack_set_dns_last_good_fallback(t->stack, TRUE, t->file, -1, -1);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "timeout");
	ASSERT_WAITED_3S(t);
	last_good_tester_destroy(t);
}

static void last_good_fallback_off_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	char content[256];
	/* Even with a file from a previous run */
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.1\n", t->host, (long long)time(NULL));
	last_good_write_file(t, content);
	belle_sip_stack_set_dns_last_good_fallback(t->stack, FALSE, t->file, 0, 0);

	last_good_confirm(t, "192.0.2.2", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, TRUE);
	last_good_check_failed(t);
	last_good_check_file(t, content);

	remove(t->file);
	last_good_confirm(t, "192.0.2.2", AF_INET, 0);
	BC_ASSERT_FALSE(last_good_file_exists(t->file));

	if (dns_engine == BELLE_SIP_DNS_DNS_C) {
		last_good_break_dns(t, FakeDnsDrop);
		belle_sip_stack_set_dns_timeout(t->stack, 5000);
		last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
		last_good_check_failed(t);
		BC_ASSERT_GREATER(t->elapsed_ms, 4990, int, "%d");
	}
	last_good_tester_destroy(t);
}

static void last_good_fallback_off(void) {
	last_good_run(last_good_fallback_off_engine);
}

static void last_good_host_names(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	char content[4096] = LAST_GOOD_HEADER;
	int i;

	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, "SIP.Last-Good.Example.Org", LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");

	/* An IP address isn't looked up, so there is nothing to remember. */
	last_good_resolve(t, "198.51.100.1", LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_fresh(t, "198.51.100.1", LAST_GOOD_PORT, AF_INET);
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, NULL, FALSE);
	last_good_read_file(t, "192.0.2.1");

	/* With 32 hosts, a new one takes the place of the one confirmed the longest ago, here the third. */
	for (i = 0; i < 32; ++i) {
		size_t length = strlen(content);
		snprintf(content + length, sizeof(content) - length, "host%d.example.org %lld 192.0.2.%d\n", i,
		         (long long)time(NULL) - (i == 2 ? 200 : 100), 100 + i);
	}
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_resolve(t, "host2.example.org", LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	last_good_resolve(t, "host31.example.org", LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.131", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_check_age(t, 100);
	last_good_tester_destroy(t);
}

static void last_good_restart_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	char content[256];
	long long confirmed;

	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 1);
	confirmed = last_good_read_file(t, "192.0.2.2,192.0.2.1");
	BC_ASSERT_GREATER((long)confirmed, (long)time(NULL) - 5, long, "%ld");
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.2,192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");

	/* The age is the one of the saved time, and the maximum applies to it. */
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.7\n", t->host, (long long)time(NULL) - 7200);
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.7", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_check_age(t, 7200);
	last_good_new_stack(t, 7000, 0);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_failed(t);
	last_good_check_file(t, content);
	last_good_tester_destroy(t);
}

static void last_good_restart(void) {
	last_good_run(last_good_restart_engine);
}

static void last_good_damaged_file_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	long long now = (long long)time(NULL);
	char good[256], content[8192];
	size_t i;
	const char *bad_ends[] = {
	    "other.example.org\n",                                /* missing fields */
	    "other.example.org 1700000000\n",                     /* no address */
	    "other.example.org 1700000000 \n",                    /* empty address */
	    "other.example.org 1700000000 192.0.2\n",             /* bad address */
	    "other.example.org 1700000000 192.0.2.1,\n",          /* bad list */
	    "other.example.org 1700000000 2001:db8::1\n",         /* not IPv4 */
	    "other.example.org 17x 192.0.2.1\n",                  /* bad time */
	    "other.example.org -5 192.0.2.1\n",                   /* bad time */
	    "other.example.org 99999999999999999999 192.0.2.1\n", /* bad time */
	    "other.example.org 1700000000 192.0.2.1 x\n",         /* extra field */
	    " 1700000000 192.0.2.1\n",                            /* no host */
	    "other.example.org 1700000000 "
	    "192.0.2.1,192.0.2.2,192.0.2.3,192.0.2.4,192.0.2.5,192.0.2.6,192.0.2.7,192.0.2.8,192.0.2.9\n",
	    "other.example.org 1700000000 192.0.2.1:\n",                     /* bad port */
	    "other.example.org 1700000000 192.0.2.1:0\n",                    /* bad port */
	    "other.example.org 1700000000 192.0.2.1:65536\n",                /* bad port */
	    "other.example.org 1700000000 192.0.2.1:99999999999999999999\n", /* bad port */
	    "other.example.org 1700000000 192.0.2.1:-1\n",                   /* bad port */
	    "other.example.org 1700000000 192.0.2.1:44x\n",                  /* bad port */
	    "other.example.org 1700000000 192.0.2.1:443:1\n",                /* bad port */
	    "other.example.org 1700000000 :443\n",                           /* no address */
	    "\n",
	    "other.example.org 1700000000 192.0.2.1", /* truncated */
	    "\x01\x02\xff\xfe",
	};

	snprintf(good, sizeof(good), "%s %lld 192.0.2.1\n", t->host, now);
	last_good_break_dns(t, FakeDnsNxDomain);

	/* The good line alone works, so what follows fails because of the damage. */
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s", good);
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");

#define CHECK_DAMAGED_FILE()                                                                                           \
	last_good_write_file(t, content);                                                                                  \
	last_good_new_stack(t, 0, 0);                                                                                      \
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);                                                     \
	last_good_check_failed(t)

	for (i = 0; i < sizeof(bad_ends) / sizeof(bad_ends[0]); ++i) {
		snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s%s", good, bad_ends[i]);
		CHECK_DAMAGED_FILE();
	}
	/* The same host twice */
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s%s", good, good);
	CHECK_DAMAGED_FILE();
	/* No header, another version, an empty file */
	snprintf(content, sizeof(content), "%s", good);
	CHECK_DAMAGED_FILE();
	snprintf(content, sizeof(content), "belle-sip-dns-last-good 2\n%s", good);
	CHECK_DAMAGED_FILE();
	content[0] = '\0';
	CHECK_DAMAGED_FILE();
	/* A line that is too long */
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s%02000d 1700000000 192.0.2.1\n", good, 1);
	CHECK_DAMAGED_FILE();
	/* Too many hosts */
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s", good);
	for (i = 0; i < 32; ++i) {
		size_t length = strlen(content);
		snprintf(content + length, sizeof(content) - length, "host%d.example.org %lld 192.0.2.1\n", (int)i, now);
	}
	CHECK_DAMAGED_FILE();
#undef CHECK_DAMAGED_FILE

	/* The next good address replaces the damaged file. */
	last_good_confirm(t, "192.0.2.3", AF_INET, 0);
	last_good_read_file(t, "192.0.2.3");
	last_good_tester_destroy(t);
}

static void last_good_damaged_file(void) {
	last_good_run(last_good_damaged_file_engine);
}

static void last_good_unwritable_folder_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	char *folder = bc_tester_file("dns-last-good-missing");
	char *tmp_file;

	/* A folder that doesn't exist can't be written, even by root. */
	bc_free(t->file);
	t->file = bctbx_strdup_printf("%s/dns-last-good-test.txt", folder);
	last_good_new_stack(t, 0, 0);
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	BC_ASSERT_FALSE(last_good_file_exists(folder));
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");

	/* The rename fails when a folder has the name of the file: the temporary file isn't left behind. */
	bctbx_mkdir(folder);
	bctbx_mkdir(t->file);
	tmp_file = bctbx_strdup_printf("%s.tmp", t->file);
	last_good_confirm(t, "192.0.2.2", AF_INET, 0);
	BC_ASSERT_FALSE(last_good_file_exists(tmp_file));
	bctbx_rmdir(t->file, FALSE);

	/* The changed address isn't saved yet, so the next confirmation saves it. */
	last_good_confirm(t, "192.0.2.2", AF_INET, 0);
	last_good_read_file(t, "192.0.2.2");
	bctbx_free(tmp_file);
	remove(t->file);
	bctbx_rmdir(folder, FALSE);
	bc_free(folder);
	last_good_tester_destroy(t);
}

static void last_good_unwritable_folder(void) {
	last_good_run(last_good_unwritable_folder_engine);
}

static void last_good_file_writes_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	long long confirmed;

	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	confirmed = last_good_read_file(t, "192.0.2.1,192.0.2.2");
	BC_ASSERT_GREATER((long)confirmed, (long)time(NULL) - 5, long, "%ld");

	/* Same addresses, 10 minutes later: the file isn't written, wherever they are in the answer. */
	remove(t->file);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 600);
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	last_good_confirm(t, "192.0.2.2,192.0.2.1", AF_INET, 0);
	BC_ASSERT_FALSE(last_good_file_exists(t->file));

	/* 61 minutes later, the saved time is too old. */
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 3660);
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	BC_ASSERT_GREATER((long)(last_good_read_file(t, "192.0.2.1,192.0.2.2") - confirmed), 3660L, long, "%ld");

	/* The hour starts again from this write. */
	remove(t->file);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 3660 + 600);
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	BC_ASSERT_FALSE(last_good_file_exists(t->file));

	/* A changed address is written at once. */
	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	last_good_read_file(t, "192.0.2.1");
	last_good_tester_destroy(t);
}

static void last_good_file_writes(void) {
	last_good_run(last_good_file_writes_engine);
}

/* The file must have the address that connected first, but DNS that rotates its answers must not cause writes. */
static void last_good_file_after_failover_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	last_good_read_file(t, "192.0.2.1,192.0.2.2");

	/* Fresh answers in another order, then in the first one again, each with a handshake: no write. */
	remove(t->file);
	last_good_confirm(t, "192.0.2.2,192.0.2.1", AF_INET, 0);
	last_good_confirm_by_handshake(t, 0);
	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	last_good_confirm_by_handshake(t, 0);
	BC_ASSERT_FALSE(last_good_file_exists(t->file));

	/* DNS is down, and only the second remembered address connects: a restart tries it first. */
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_confirm_by_handshake(t, 1);
	last_good_read_file(t, "192.0.2.2,192.0.2.1");
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.2,192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");

	/* It connects again: the file already has it first. */
	remove(t->file);
	last_good_confirm_by_handshake(t, 0);
	BC_ASSERT_FALSE(last_good_file_exists(t->file));

	/* The failover happens on a fresh answer, which doesn't write. The next handshake while DNS is down does. */
	last_good_confirm(t, "192.0.2.2,192.0.2.1", AF_INET, 1);
	BC_ASSERT_FALSE(last_good_file_exists(t->file));
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_confirm_by_handshake(t, 0);
	last_good_read_file(t, "192.0.2.1,192.0.2.2");
	last_good_tester_destroy(t);
}

static void last_good_file_after_failover(void) {
	last_good_run(last_good_file_after_failover_engine);
}

/* The only case with a fresh answer from DNS Service itself. */
static void last_good_localhost_engine(unsigned char dns_engine) {
	last_good_tester_t *t = last_good_tester_new(dns_engine);
	char content[256];
	t->host = "localhost";
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_fresh(t, "127.0.0.1", LAST_GOOD_PORT, AF_INET);
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, NULL, FALSE);
	last_good_read_file(t, "127.0.0.1");

	/* Now that it's remembered, a fresh answer still wins. */
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_fresh(t, "127.0.0.1", LAST_GOOD_PORT, AF_INET);

	/* And the lookup can fail. */
	if (dns_engine == BELLE_SIP_DNS_DNS_C) {
		belle_sip_stack_set_resolver_send_error(t->stack, -1);
		last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
		last_good_check_remembered(t, "127.0.0.1", LAST_GOOD_PORT, AF_INET, "failed");
	} else {
		last_good_resolve_without_answer(t, AF_INET, FALSE);
		last_good_check_remembered(t, "127.0.0.1", LAST_GOOD_PORT, AF_INET, "timeout");

		/* localhost has no SRV records. DNS Service gives the same error for a failed query, so for TURN, the address
		 * that came from SRV is used, not the fresh one of the host. */
		snprintf(content, sizeof(content), LAST_GOOD_HEADER "_turn._udp.localhost %lld 192.0.2.1:443\n",
		         (long long)time(NULL));
		last_good_write_file(t, content);
		last_good_new_stack(t, 0, 0);
		t->service = "turn";
		t->transport = "udp";
		last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
		last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "failed");
	}
	last_good_tester_destroy(t);
}

static void last_good_localhost(void) {
	last_good_run(last_good_localhost_engine);
}

/* A TURN server found through SRV, on another port than the caller's */
static void last_good_turn_srv(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	long long confirmed;

	t->service = "turn";
	t->transport = "udp";
	last_good_break_dns(t, FakeDnsNxDomain);
	fake_dns_server_answer(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, 60,
	                       "443 " LAST_GOOD_SRV_TARGET ",443 " LAST_GOOD_SRV_TARGET2);
	fake_dns_server_answer(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, 60, "192.0.2.1");
	fake_dns_server_answer(t->dns, LAST_GOOD_SRV_TARGET2, FakeDnsA, 60, "192.0.2.2");
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_fresh(t, "192.0.2.1,192.0.2.2", 443, AF_INET);
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, NULL, FALSE);
	confirmed = last_good_read_file_of(t, LAST_GOOD_TURN_SRV, "192.0.2.1:443,192.0.2.2:443");

	/* The log and the results have the name of the host, not the one of the SRV query. */
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", 443, AF_INET, "failed");
	if (t->results) BC_ASSERT_STRING_EQUAL(belle_sip_resolver_results_get_name(t->results), t->host);
	last_good_resolve(t, t->host, 3478, AF_INET6, TRUE);
	last_good_check_remembered(t, "::ffff:192.0.2.1,::ffff:192.0.2.2", 443, AF_INET6, "failed");

	last_good_resolve_without_answer(t, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", 443, AF_INET, "timeout");
	ASSERT_WAITED_3S(t);

	/* Such an answer doesn't confirm itself either. */
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 7200);
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, NULL, FALSE);
	BC_ASSERT_TRUE(last_good_read_file_of(t, LAST_GOOD_TURN_SRV, "192.0.2.1:443,192.0.2.2:443") == confirmed);

	/* Nothing for the host alone, nor for another service or transport */
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, 3478, AF_INET, FALSE);
	last_good_check_failed(t);
	t->transport = "tls";
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_failed(t);
	t->service = "sip";
	t->transport = "udp";
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_failed(t);

	/* The ports survive a restart. */
	t->service = "turn";
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1,192.0.2.2", 443, AF_INET, "failed");

	/* A fresh answer wins. Another port alone is a change, which is saved at once. */
	fake_dns_server_answer(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, 60,
	                       "444 " LAST_GOOD_SRV_TARGET ",443 " LAST_GOOD_SRV_TARGET2);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	if (t->results) BC_ASSERT_FALSE(belle_sip_resolver_results_is_remembered(t->results));
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, NULL, FALSE);
	last_good_read_file_of(t, LAST_GOOD_TURN_SRV, "192.0.2.1:444,192.0.2.2:443");
	last_good_tester_destroy(t);
}

/* Restarts with a remembered address for the host of a TURN server, and one that came from its SRV records. */
static void last_good_remember_turn(last_good_tester_t *t, int wait_ms) {
	long long now = (long long)time(NULL);
	char content[512];
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.9\n%s %lld 192.0.2.1:443\n", t->host, now,
	         LAST_GOOD_TURN_SRV, now);
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, wait_ms);
}

/* The host itself has a remembered address too. The one of the SRV records is used if there is any, even when it's
 * older: its port is the right one. */
static void last_good_turn_srv_and_host(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	long long now = (long long)time(NULL);
	char content[512];

	t->service = "turn";
	t->transport = "udp";
	last_good_break_dns(t, FakeDnsNxDomain);
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.9\n%s %lld 192.0.2.1:443\n", t->host,
	         now - 200, LAST_GOOD_TURN_SRV, now - 100);
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "failed");
	last_good_check_age(t, 100);
	last_good_resolve(t, t->host, 3478, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.9", 3478, AF_INET, "failed");

	/* On another network, DNS gives the address of the host but no SRV records: the name of the SRV query doesn't
	 * exist, or it has no such record. This answer is confirmed, as NatPolicy does at once, but it must not displace
	 * the one that came from SRV. */
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "192.0.2.8");
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_fresh(t, "192.0.2.8", 3478, AF_INET);
	fake_dns_server_fail(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, FakeDnsEmpty);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_fresh(t, "192.0.2.8", 3478, AF_INET);
	belle_sip_stack_dns_last_good_confirm(t->stack, t->results, NULL, FALSE);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "failed");
	last_good_check_age(t, 100);
	last_good_resolve(t, t->host, 3478, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.8", 3478, AF_INET, "failed");
	last_good_check_age(t, 0);

	/* The one of the host is used when the one that came from SRV is too old. */
	now = (long long)time(NULL);
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.9\n%s %lld 192.0.2.1:443\n", t->host,
	         now - 100, LAST_GOOD_TURN_SRV, now - 86400 - 100);
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.9", 3478, AF_INET, "failed");
	last_good_check_age(t, 100);

	/* When the SRV answer is missing, a fresh address of the host is better than its remembered one... */
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 1000);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_fresh(t, "198.51.100.1", 3478, AF_INET);
	ASSERT_WAITED_3S(t);

	/* ...but not than the one that came from SRV, if it can still be used. The address of the host arrives at once, so
	 * the resolver's own limit for SRV ends just after the wait, when the lookup is already cancelled. */
	last_good_remember_turn(t, 0);
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 0);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "timeout");
	ASSERT_WAITED_3S(t);
	belle_sip_stack_sleep(t->stack, 500);
	last_good_tester_destroy(t);
}

/* The SRV query, or the lookup of its target, is still in progress at the end of the 3 s wait. */
static void last_good_slow_turn_srv(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);

	t->service = "turn";
	t->transport = "udp";
	last_good_remember_turn(t, 0);

	/* The address of the host arrives at once, then the SRV answer, but never the address of the target. */
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	fake_dns_server_answer(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, 60, "444 " LAST_GOOD_SRV_TARGET);
	fake_dns_server_set_delay(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, 1000);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsDrop);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "timeout");
	ASSERT_WAITED_3S(t);
	BC_ASSERT_GREATER(fake_dns_server_get_query_count(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA), 1, int, "%d");

	/* Only the IPv6 address of the host arrives. Its port is wrong too, so it isn't added. */
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsAAAA, 60, "2001:db8::1");
	last_good_resolve(t, t->host, 3478, AF_INET6, TRUE);
	last_good_check_remembered(t, "::ffff:192.0.2.1", 443, AF_INET6, "timeout");
	ASSERT_WAITED_3S(t);

	/* DNS says that there are no SRV records, and only AAAA is missing: the fresh address of the host is
	 * right. */
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_fail(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, FakeDnsNxDomain);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 1000);
	last_good_resolve(t, t->host, 3478, AF_INET6, TRUE);
	last_good_check_fresh(t, "::ffff:198.51.100.1", 3478, AF_INET6);
	ASSERT_WAITED_3S(t);
	last_good_tester_destroy(t);
}

/* The lookup ends by itself with the address of the host, before the end of a wait of 10 s. */
static void last_good_turn_srv_without_address(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);

	t->service = "turn";
	t->transport = "udp";
	last_good_remember_turn(t, 10000);

	/* The resolver gives up SRV 3 s after the address of the host. */
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "failed");
	ASSERT_WAITED_3S(t);

	/* The SRV answer arrives after the address of the host, but the lookup of its target fails. */
	fake_dns_server_answer(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, 60, "444 " LAST_GOOD_SRV_TARGET);
	fake_dns_server_set_delay(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, 1000);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, FakeDnsNxDomain);
	fake_dns_server_fail(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsAAAA, FakeDnsNxDomain);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "failed");
	BC_ASSERT_LOWER(t->elapsed_ms, 2900, int, "%d");

	/* Same when the lookup of the host still waits for AAAA */
	last_good_resolve(t, t->host, 3478, AF_INET6, TRUE);
	last_good_check_remembered(t, "::ffff:192.0.2.1", 443, AF_INET6, "failed");
	BC_ASSERT_LOWER(t->elapsed_ms, 2900, int, "%d");

	/* A fresh address from SRV wins. */
	fake_dns_server_answer(t->dns, LAST_GOOD_SRV_TARGET, FakeDnsA, 60, "203.0.113.1");
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_fresh(t, "203.0.113.1", 444, AF_INET);
	last_good_tester_destroy(t);
}

/* The SRV query fails at once: DNS hasn't said that there are no SRV records. The address of the host arrives. */
static void last_good_failed_turn_srv(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	const fake_dns_failure_t failures[] = {FakeDnsServFail, FakeDnsRefused};
	long long now = (long long)time(NULL);
	char content[512];
	int i;

	t->service = "turn";
	t->transport = "udp";
	last_good_remember_turn(t, 0);
	last_good_break_dns(t, FakeDnsDrop);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "198.51.100.1");
	for (i = 0; i < 2; ++i) {
		fake_dns_server_fail(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, failures[i]);
		last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
		last_good_check_remembered(t, "192.0.2.1", 443, AF_INET, "failed");
		BC_ASSERT_LOWER(t->elapsed_ms, 2900, int, "%d"); /* when the lookup ends, not after the wait */
	}

	/* The lookup of the host still waits for AAAA at the end of the 3 s wait. */
	fake_dns_server_fail(t->dns, LAST_GOOD_TURN_SRV, FakeDnsSRV, FakeDnsServFail);
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 1000);
	last_good_resolve(t, t->host, 3478, AF_INET6, TRUE);
	last_good_check_remembered(t, "::ffff:192.0.2.1", 443, AF_INET6, "timeout");
	ASSERT_WAITED_3S(t);
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 0);

	/* The fresh address of the host is used if the one that came from SRV is too old, or if there is none. */
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.9\n%s %lld 192.0.2.1:443\n", t->host, now,
	         LAST_GOOD_TURN_SRV, now - 86400 - 100);
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_fresh(t, "198.51.100.1", 3478, AF_INET);
	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.9\n", t->host, now);
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_resolve(t, t->host, 3478, AF_INET, TRUE);
	last_good_check_fresh(t, "198.51.100.1", 3478, AF_INET);
	last_good_tester_destroy(t);
}

/* On an IPv6-only network, iOS connects with the NAT64 form of a remembered IPv4 address, which it gives first. */
static void last_good_nat64(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	const char *connected[] = {"64:ff9b::198.51.100.1", "64:ff9b::192.0.2.2"};
	int i;

	last_good_confirm(t, "192.0.2.1,192.0.2.2", AF_INET, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 5000);
	for (i = 0; i < 2; ++i) {
		struct addrinfo *ai = bctbx_ip_address_to_addrinfo(AF_INET6, SOCK_STREAM, connected[i], LAST_GOOD_PORT);
		last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
		last_good_check_remembered(t, "::ffff:192.0.2.1,::ffff:192.0.2.2", LAST_GOOD_PORT, AF_INET6, "failed");
		/* The handshake with another address, which DNS64 has just given, tells nothing about the remembered ones. */
		last_good_check_age(t, 5000);
		if (!BC_ASSERT_PTR_NOT_NULL(ai)) break;
		belle_sip_stack_dns_last_good_confirm(t->stack, t->results, ai, TRUE);
		bctbx_freeaddrinfo(ai);
	}
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET6, FALSE);
	last_good_check_remembered(t, "::ffff:192.0.2.2,::ffff:192.0.2.1", LAST_GOOD_PORT, AF_INET6, "failed");
	last_good_check_age(t, 0);
	last_good_tester_destroy(t);
}

/* The longest valid line isn't taken for a damaged one. */
static void last_good_longest_line(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	char content[1024];
	size_t length;
	int i;

	snprintf(content, sizeof(content), LAST_GOOD_HEADER "%s %lld 192.0.2.1\n%0255d 9223372036854775807", t->host,
	         (long long)time(NULL), 1);
	for (i = 0; i < 8; ++i) {
		length = strlen(content);
		snprintf(content + length, sizeof(content) - length, "%c255.255.255.%d:65535", i == 0 ? ' ' : ',', 240 + i);
	}
	length = strlen(content);
	snprintf(content + length, sizeof(content) - length, "\n");
	last_good_write_file(t, content);
	last_good_new_stack(t, 0, 0);
	last_good_break_dns(t, FakeDnsNxDomain);
	last_good_resolve(t, t->host, LAST_GOOD_PORT, AF_INET, FALSE);
	last_good_check_remembered(t, "192.0.2.1", LAST_GOOD_PORT, AF_INET, "failed");
	last_good_tester_destroy(t);
}

/* A socket on a free port of 127.0.0.1. A TCP one refuses the connections until listen() is called. */
static bctbx_socket_t last_good_bind(int type, int *port) {
	struct sockaddr_in addr;
	socklen_t addrlen = sizeof(addr);
	bctbx_socket_t sock = bctbx_socket(AF_INET, type, 0);

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	BC_ASSERT_EQUAL(bctbx_bind(sock, (struct sockaddr *)&addr, sizeof(addr)), 0, int, "%d");
	BC_ASSERT_EQUAL(bctbx_getsockname(sock, (struct sockaddr *)&addr, &addrlen), 0, int, "%d");
	*port = ntohs(addr.sin_port);
	return sock;
}

/* Returns a new SIP channel to the host, which has started its lookup. */
static belle_sip_channel_t *
last_good_open_channel(last_good_tester_t *t, belle_sip_provider_t *provider, const char *transport, int port) {
	belle_sip_hop_t *hop = belle_sip_hop_new(transport, NULL, t->host, port);
	belle_sip_channel_t *channel;

	belle_sip_object_ref(hop);
	hop->port_is_explicit = TRUE; /* no SRV */
	belle_sip_provider_clean_channels(provider);
	channel = belle_sip_provider_get_channel(provider, hop);
	belle_sip_object_ref(channel);
	belle_sip_object_unref(hop);
	belle_sip_channel_prepare(channel);
	return channel;
}

static void
last_good_wait_for_state(last_good_tester_t *t, belle_sip_channel_t *channel, belle_sip_channel_state_t state) {
	uint64_t end = belle_sip_time_ms() + 10000;
	while (belle_sip_channel_get_state(channel) != state && belle_sip_time_ms() < end)
		belle_sip_stack_sleep(t->stack, 1);
	BC_ASSERT_STRING_EQUAL(belle_sip_channel_state_to_string(belle_sip_channel_get_state(channel)),
	                       belle_sip_channel_state_to_string(state));
}

/* Same as the end of the DNS TTL timer, without the wait. */
static void last_good_expire_dns_ttl(belle_sip_channel_t *channel) {
	if (channel->dns_ttl_timer) belle_sip_main_loop_remove_source(channel->stack->ml, channel->dns_ttl_timer);
	channel->dns_ttl_timedout = TRUE;
}

/* An address that DNS gives is remembered only once a connection with it is established. */
static void last_good_tcp_channel(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	belle_sip_provider_t *provider = belle_sip_stack_create_provider(
	    t->stack,
	    belle_sip_stack_create_listening_point(t->stack, "127.0.0.1", BELLE_SIP_LISTENING_POINT_DONT_BIND, "TCP"));
	belle_sip_channel_t *channel;
	long long confirmed;
	int port = 0;
	bctbx_socket_t server = last_good_bind(SOCK_STREAM, &port);

	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "127.0.0.1");
	channel = last_good_open_channel(t, provider, "TCP", port);
	last_good_wait_for_state(t, channel, BELLE_SIP_CHANNEL_ERROR);
	last_good_read_file(t, "192.0.2.1");
	belle_sip_stack_sleep(t->stack, 50); /* the channel notifies its error later */
	belle_sip_object_unref(channel);

	BC_ASSERT_EQUAL(listen(server, 5), 0, int, "%d");
	channel = last_good_open_channel(t, provider, "TCP", port);
	last_good_wait_for_state(t, channel, BELLE_SIP_CHANNEL_READY);
	confirmed = last_good_read_file(t, "127.0.0.1");
	belle_sip_object_unref(channel);

	/* A new connection with the remembered address doesn't renew it. */
	belle_sip_stack_set_dns_last_good_time_offset(t->stack, 7200);
	last_good_break_dns(t, FakeDnsNxDomain);
	channel = last_good_open_channel(t, provider, "TCP", port);
	last_good_wait_for_state(t, channel, BELLE_SIP_CHANNEL_READY);
	BC_ASSERT_TRUE(belle_sip_resolver_results_is_remembered(channel->resolver_results));
	BC_ASSERT_TRUE(last_good_read_file(t, "127.0.0.1") == confirmed);
	belle_sip_object_unref(channel);

	belle_sip_object_unref(provider);
	bctbx_socket_close(server);
	last_good_tester_destroy(t);
}

/* Over UDP there is no connection: a SIP response tells that the address works. */
static void last_good_udp_channel(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	belle_sip_listening_point_t *lp =
	    belle_sip_stack_create_listening_point(t->stack, "127.0.0.1", BELLE_SIP_LISTENING_POINT_RANDOM_PORT, "UDP");
	belle_sip_provider_t *provider = belle_sip_stack_create_provider(t->stack, lp);
	belle_sip_channel_t *channel;
	struct sockaddr_in to;
	char response[512];
	int port = 0, i;
	bctbx_socket_t server = last_good_bind(SOCK_DGRAM, &port);

	last_good_confirm(t, "192.0.2.1", AF_INET, 0);
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "127.0.0.1");
	channel = last_good_open_channel(t, provider, "UDP", port);
	last_good_wait_for_state(t, channel, BELLE_SIP_CHANNEL_READY);
	belle_sip_stack_sleep(t->stack, 100);
	last_good_read_file(t, "192.0.2.1");

	snprintf(response, sizeof(response),
	         "SIP/2.0 200 OK\r\n"
	         "Via: SIP/2.0/UDP 127.0.0.1:%d;branch=z9hG4bK.lastgood\r\n"
	         "From: <sip:marie@last-good.example.org>;tag=1\r\n"
	         "To: <sip:marie@last-good.example.org>;tag=2\r\n"
	         "Call-ID: lastgood\r\n"
	         "CSeq: 20 OPTIONS\r\n"
	         "Content-Length: 0\r\n\r\n",
	         belle_sip_listening_point_get_port(lp));
	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	to.sin_port = htons((uint16_t)belle_sip_listening_point_get_port(lp));
	BC_ASSERT_EQUAL((int)bctbx_sendto(server, response, strlen(response), 0, (struct sockaddr *)&to, sizeof(to)),
	                (int)strlen(response), int, "%d");
	belle_sip_stack_sleep(t->stack, 200);
	last_good_read_file(t, "127.0.0.1");

	/* The channel moves to another address, which never answers. The response of the first one doesn't count for it,
	 * even when DNS gives it a second time. */
	fake_dns_server_answer(t->dns, LAST_GOOD_HOST, FakeDnsA, 60, "127.0.0.2");
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 200); /* or it could end before the state is checked */
	for (i = 0; i < 2; ++i) {
		last_good_expire_dns_ttl(channel);
		belle_sip_channel_check_dns_reusability(channel);
		BC_ASSERT_EQUAL(belle_sip_channel_get_state(channel), BELLE_SIP_CHANNEL_RES_IN_PROGRESS, int, "%d");
		last_good_wait_for_state(t, channel, BELLE_SIP_CHANNEL_READY);
		last_good_read_file(t, "127.0.0.1");
	}
	belle_sip_object_unref(channel);

	belle_sip_object_unref(provider);
	bctbx_socket_close(server);
	last_good_tester_destroy(t);
}

/* A remembered answer can end its short life while the channel still tries to connect with it. A new lookup would then
 * make the channel ready without a connection. */
static void last_good_lookup_while_connecting(void) {
	last_good_tester_t *t = last_good_tester_new(BELLE_SIP_DNS_DNS_C);
	belle_sip_provider_t *provider = belle_sip_stack_create_provider(
	    t->stack,
	    belle_sip_stack_create_listening_point(t->stack, "127.0.0.1", BELLE_SIP_LISTENING_POINT_DONT_BIND, "TCP"));
	belle_sip_channel_t *channel;
	struct timeval timeout = {1, 0};
	fd_set set;
	int port = 0, queries;
	bctbx_socket_t server = last_good_bind(SOCK_STREAM, &port);

	BC_ASSERT_EQUAL(listen(server, 5), 0, int, "%d");
	last_good_confirm(t, "127.0.0.1", AF_INET, 0);

	/* The lookup fails at once, so the channel is connecting before the main loop runs. */
	belle_sip_stack_set_resolver_send_error(t->stack, -1);
	channel = last_good_open_channel(t, provider, "TCP", port);
	belle_sip_stack_set_resolver_send_error(t->stack, 0);
	BC_ASSERT_EQUAL(belle_sip_channel_get_state(channel), BELLE_SIP_CHANNEL_CONNECTING, int, "%d");
	BC_ASSERT_TRUE(belle_sip_resolver_results_is_remembered(channel->resolver_results));

	queries = fake_dns_server_get_query_count(t->dns, LAST_GOOD_HOST, FakeDnsA);
	last_good_expire_dns_ttl(channel);
	belle_sip_channel_check_dns_reusability(channel);
	BC_ASSERT_EQUAL(belle_sip_channel_get_state(channel), BELLE_SIP_CHANNEL_CONNECTING, int, "%d");
	last_good_wait_for_state(t, channel, BELLE_SIP_CHANNEL_READY);
	belle_sip_stack_sleep(t->stack, 200);
	BC_ASSERT_EQUAL(fake_dns_server_get_query_count(t->dns, LAST_GOOD_HOST, FakeDnsA), queries, int, "%d");
	FD_ZERO(&set);
	FD_SET(server, &set);
	BC_ASSERT_EQUAL(select((int)server + 1, &set, NULL, NULL, &timeout), 1, int, "%d");

	/* Once it's connected, the next check looks the host up. */
	fake_dns_server_set_delay(t->dns, LAST_GOOD_HOST, FakeDnsA, 200); /* or it could end before the state is checked */
	belle_sip_channel_check_dns_reusability(channel);
	BC_ASSERT_EQUAL(belle_sip_channel_get_state(channel), BELLE_SIP_CHANNEL_RES_IN_PROGRESS, int, "%d");
	last_good_wait_for_state(t, channel, BELLE_SIP_CHANNEL_READY);
	BC_ASSERT_GREATER(fake_dns_server_get_query_count(t->dns, LAST_GOOD_HOST, FakeDnsA), queries + 1, int, "%d");
	BC_ASSERT_FALSE(belle_sip_resolver_results_is_remembered(channel->resolver_results));
	belle_sip_object_unref(channel);

	belle_sip_object_unref(provider);
	bctbx_socket_close(server);
	last_good_tester_destroy(t);
}

static test_t resolver_tests[] = {
    TEST_NO_TAG("A query (IPv4)", ipv4_a_query),
    TEST_NO_TAG("A query (IPv4) with CNAME", ipv4_cname_a_query),
    TEST_NO_TAG("A query (IPv4) with no result", ipv4_a_query_no_result),
    TEST_NO_TAG("A query (IPv4) with send failure", ipv4_a_query_send_failure),
    TEST_NO_TAG("A query (IPv4) with timeout", ipv4_a_query_timeout),
    TEST_NO_TAG("A query (IPv4) with multiple results", ipv4_a_query_multiple_results),
    TEST_NO_TAG("A query (IPv4) with AI_V4MAPPED results", ipv4_a_query_with_v4mapped_results),
    TEST_NO_TAG("Local query", local_query),
    TEST_NO_TAG("AAAA query (IPv6)", ipv6_aaaa_query),
    TEST_NO_TAG("SRV query", srv_query),
    TEST_NO_TAG("SRV + A query", srv_a_query),
    TEST_NO_TAG("SRV + A query with no SRV result", srv_a_query_no_srv_result),
    TEST_NO_TAG("Non working SRV + A query", non_working_srv_a_query),
    TEST_NO_TAG("Local SRV+A query", local_full_query),
    TEST_NO_TAG("No query needed", no_query_needed),
    TEST_NO_TAG("DNS fallback", dns_fallback),
    TEST_NO_TAG("DNS fallback because of server refused", dns_fallback_because_of_server_refused),
    TEST_NO_TAG("DNS fallback because of scope link IPv6", dns_fallback_because_of_scope_link_ipv6),
    TEST_NO_TAG("DNS fallback because of invalid IPv6", dns_fallback_because_of_invalid_ipv6),
    TEST_NO_TAG("IPv6 DNS server", ipv6_dns_server),
    TEST_NO_TAG("IPv4 and v6 DNS servers", ipv4_and_ipv6_dns_server),
    TEST_NO_TAG("A query (IPv4) cancelled", a_query_cancelled),
    TEST_NO_TAG("SRV query cancelled", srv_query_cancelled),
    TEST_NO_TAG("SRV + A query cancelled", srv_a_query_cancelled),
    TEST_NO_TAG("AAAA query cancelled", aaaa_query_cancelled),
    TEST_NO_TAG("A query in time out cancelled", timeout_query_cancelled),
    TEST_NO_TAG("DNS last good: failed lookup", last_good_failed_lookup),
    TEST_NO_TAG("DNS last good: refused lookup", last_good_refused_lookup),
    TEST_NO_TAG("DNS last good: lookup that cannot start", last_good_send_failure),
    TEST_NO_TAG("DNS last good: empty answer", last_good_empty_answer),
    TEST_NO_TAG("DNS last good: timed-out lookup", last_good_timed_out_lookup),
    TEST_NO_TAG("DNS last good: timed-out lookup with SRV", last_good_timed_out_lookup_with_srv),
    TEST_NO_TAG("DNS last good: fresh answer wins", last_good_fresh_answer_wins),
    TEST_NO_TAG("DNS last good: fresh address before a slow SRV answer", last_good_fresh_address_before_slow_srv),
    TEST_NO_TAG("DNS last good: fresh address before a slow AAAA answer", last_good_fresh_address_before_slow_aaaa),
    TEST_NO_TAG("DNS last good: fresh address before an SRV target without answer",
                last_good_fresh_address_before_srv_target_without_answer),
    TEST_NO_TAG("DNS last good: SRV target", last_good_srv_target),
    TEST_NO_TAG("DNS last good: SRV target with a remembered address", last_good_srv_target_with_remembered_address),
    TEST_NO_TAG("DNS last good: changed address", last_good_changed_address),
    TEST_NO_TAG("DNS last good: several addresses", last_good_several_addresses),
    TEST_NO_TAG("DNS last good: IPv4 with IPv6 on", last_good_ipv4_with_ipv6_on),
    TEST_NO_TAG("DNS last good: another port", last_good_another_port),
    TEST_NO_TAG("DNS last good: maximum age", last_good_max_age),
    TEST_NO_TAG("DNS last good: clock moved back", last_good_clock_moved_back),
    TEST_NO_TAG("DNS last good: cancelled lookup", last_good_cancelled_lookup),
    TEST_NO_TAG("DNS last good: remembered answer never confirms itself",
                last_good_remembered_answer_never_confirms_itself),
    TEST_NO_TAG("DNS last good: no remembered address", last_good_no_remembered_address),
    TEST_NO_TAG("DNS last good: address expired during the wait", last_good_expired_during_the_wait),
    TEST_NO_TAG("DNS last good: another wait", last_good_another_wait),
    TEST_NO_TAG("DNS last good: fallback off", last_good_fallback_off),
    TEST_NO_TAG("DNS last good: host names", last_good_host_names),
    TEST_NO_TAG("DNS last good: restart", last_good_restart),
    TEST_NO_TAG("DNS last good: damaged file", last_good_damaged_file),
    TEST_NO_TAG("DNS last good: unwritable folder", last_good_unwritable_folder),
    TEST_NO_TAG("DNS last good: file writes", last_good_file_writes),
    TEST_NO_TAG("DNS last good: file after a failover", last_good_file_after_failover),
    TEST_NO_TAG("DNS last good: localhost", last_good_localhost),
    TEST_NO_TAG("DNS last good: TURN server found through SRV", last_good_turn_srv),
    TEST_NO_TAG("DNS last good: TURN server found through SRV and its host", last_good_turn_srv_and_host),
    TEST_NO_TAG("DNS last good: slow SRV answer for TURN", last_good_slow_turn_srv),
    TEST_NO_TAG("DNS last good: SRV without address for TURN", last_good_turn_srv_without_address),
    TEST_NO_TAG("DNS last good: failed SRV query for TURN", last_good_failed_turn_srv),
    TEST_NO_TAG("DNS last good: NAT64", last_good_nat64),
    TEST_NO_TAG("DNS last good: longest line", last_good_longest_line),
    TEST_NO_TAG("DNS last good: TCP channel", last_good_tcp_channel),
    TEST_NO_TAG("DNS last good: UDP channel", last_good_udp_channel),
    TEST_NO_TAG("DNS last good: lookup while connecting", last_good_lookup_while_connecting),
#ifdef HAVE_MDNS
    TEST_NO_TAG("MDNS query", mdns_query),
    TEST_NO_TAG("MDNS query with ipv6", mdns_query_ipv6),
    TEST_NO_TAG("MDNS query with no result", mdns_query_no_result),
    TEST_NO_TAG("MDNS query with multiple result", mdns_query_multiple_result),
    TEST_NO_TAG("MDNS multiple queries", mdns_queries)
#endif
};

test_suite_t resolver_test_suite = {"Resolver",
                                    NULL,
                                    NULL,
                                    belle_sip_tester_before_each,
                                    belle_sip_tester_after_each,
                                    sizeof(resolver_tests) / sizeof(resolver_tests[0]),
                                    resolver_tests,
                                    0,
                                    0};
