/*
 * Copyright (c) 2012-2026 Belledonne Communications SARL.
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

#ifndef FAKE_DNS_SERVER_H
#define FAKE_DNS_SERVER_H

#include "belle-sip/belle-sip.h"

/*
 * A scripted DNS server on 127.0.0.1, so that tests don't depend on the network. It runs in its own thread, so it
 * answers even while the tested code blocks. A name that no rule mentions gets NXDOMAIN. A type that no rule mentions,
 * for a name that has another rule, gets an empty answer.
 */
typedef struct fake_dns_server fake_dns_server_t;

typedef enum fake_dns_type { FakeDnsA = 1, FakeDnsAAAA = 28, FakeDnsSRV = 33 } fake_dns_type_t;

typedef enum fake_dns_failure {
	FakeDnsEmpty,    /* no error and no record */
	FakeDnsNxDomain, /* the name doesn't exist */
	FakeDnsRefused,
	FakeDnsServFail,
	FakeDnsDrop /* never answer */
} fake_dns_failure_t;

BELLE_SIP_BEGIN_DECLS

BELLESIP_EXPORT fake_dns_server_t *fake_dns_server_new(void);
BELLESIP_EXPORT void fake_dns_server_destroy(fake_dns_server_t *server);

/* The address in the format that belle_sip_stack_set_dns_servers() accepts, "[127.0.0.1]:port". */
BELLESIP_EXPORT const char *fake_dns_server_get_address(const fake_dns_server_t *server);

/* Answers with records. data is a comma-separated list, of IP addresses for A and AAAA, and of "port target" for SRV,
 * the preferred one first. */
BELLESIP_EXPORT void
fake_dns_server_answer(fake_dns_server_t *server, const char *name, fake_dns_type_t type, int ttl, const char *data);

BELLESIP_EXPORT void
fake_dns_server_fail(fake_dns_server_t *server, const char *name, fake_dns_type_t type, fake_dns_failure_t failure);

/* Delays the answers of an existing rule. */
BELLESIP_EXPORT void
fake_dns_server_set_delay(fake_dns_server_t *server, const char *name, fake_dns_type_t type, int delay_ms);

/* Number of queries received since the server started, retransmissions included. */
BELLESIP_EXPORT int fake_dns_server_get_query_count(fake_dns_server_t *server, const char *name, fake_dns_type_t type);

BELLE_SIP_END_DECLS

#endif
