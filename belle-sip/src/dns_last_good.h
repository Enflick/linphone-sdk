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

#ifndef DNS_LAST_GOOD_H
#define DNS_LAST_GOOD_H

#include "belle_sip_internal.h"

/*
 * The last good IPv4 addresses of each host, for the lookups that fail or take too long. The addresses found through
 * SRV records have an entry of their own, whose host is the name of the SRV query. A stack owns it. It has no lock:
 * only the thread that runs the stack's main loop uses it.
 */
typedef struct belle_sip_dns_last_good belle_sip_dns_last_good_t;

typedef struct belle_sip_dns_last_good_address {
	struct in_addr ip;
	uint16_t port; /* the one of the SRV record, 0 to use the caller's */
} belle_sip_dns_last_good_address_t;

#define BELLE_SIP_DNS_LAST_GOOD_MAX_ADDRESSES 8 /* per host */
#define BELLE_SIP_DNS_LAST_GOOD_MAX_HOSTS 32

BELLE_SIP_BEGIN_DECLS

/* Changes the settings of the store, or creates it and loads the file if store is NULL or uses another file.
 * Settings that aren't positive get their default. */
belle_sip_dns_last_good_t *
belle_sip_dns_last_good_configure(belle_sip_dns_last_good_t *store, const char *file, int max_age_s, int wait_ms);
void belle_sip_dns_last_good_destroy(belle_sip_dns_last_good_t *store);

int belle_sip_dns_last_good_get_wait_ms(const belle_sip_dns_last_good_t *store);

/* Returns the number of addresses that can be used now for this host, 0 if there is none or if they expired.
 * addresses and age_s may be NULL. */
int belle_sip_dns_last_good_get(const belle_sip_dns_last_good_t *store,
                                const char *host,
                                belle_sip_dns_last_good_address_t addresses[BELLE_SIP_DNS_LAST_GOOD_MAX_ADDRESSES],
                                int64_t *age_s);

/* Replaces the addresses of the host, confirmed now. The file is written if the addresses changed or if its time is too
 * old. A change of their order alone counts only if remembered is TRUE, which means that the confirmed answer was
 * itself a remembered one, with the address that has just connected first. */
void belle_sip_dns_last_good_set(belle_sip_dns_last_good_t *store,
                                 const char *host,
                                 const belle_sip_dns_last_good_address_t *addresses,
                                 int count,
                                 int remembered);

/* Shifts the clock that the store of this stack reads. This is for test ONLY. */
BELLESIP_EXPORT void belle_sip_stack_set_dns_last_good_time_offset(belle_sip_stack_t *stack, int64_t offset_s);

BELLE_SIP_END_DECLS

#endif
