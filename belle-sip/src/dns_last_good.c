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

#include "dns_last_good.h"

#include <time.h>

/*
 * The file is this header, then one line per host:
 * "<host> <unix time of the last confirmation> <ip>[:<port>][,<ip>[:<port>]...]".
 */
#define FILE_HEADER "belle-sip-dns-last-good 1"

#define MAX_HOST_LENGTH 255
/* Longer than any valid line: a host, a 64 bits number, and the addresses with their ports. */
#define MAX_LINE_SIZE 512

static const int default_max_age_s = 86400;
static const int default_wait_ms = 3000;
/* Don't write the file again only to refresh a saved time that is more recent than this. */
static const int64_t save_period_s = 3600;

typedef struct last_good_host {
	char name[MAX_HOST_LENGTH + 1];
	int64_t confirmed; /* unix time, in seconds */
	int64_t saved;     /* value of confirmed in the file, 0 if the file doesn't have these addresses */
	belle_sip_dns_last_good_address_t saved_first; /* first address in the file, if saved isn't 0 */
	int count;
	belle_sip_dns_last_good_address_t addresses[BELLE_SIP_DNS_LAST_GOOD_MAX_ADDRESSES];
} last_good_host_t;

struct belle_sip_dns_last_good {
	char *file;
	int max_age_s;
	int wait_ms;
	int64_t time_offset_s; /* used by tests */
	int host_count;
	last_good_host_t hosts[BELLE_SIP_DNS_LAST_GOOD_MAX_HOSTS];
};

static int64_t last_good_now(const belle_sip_dns_last_good_t *store) {
	return (int64_t)time(NULL) + store->time_offset_s;
}

static int is_valid_host(const char *host) {
	size_t i;
	for (i = 0; host[i] != '\0'; ++i) {
		if (i == MAX_HOST_LENGTH || host[i] <= ' ' || host[i] > '~') return FALSE;
	}
	return i > 0;
}

static last_good_host_t *find_host(const belle_sip_dns_last_good_t *store, const char *host) {
	int i;
	for (i = 0; i < store->host_count; ++i) {
		if (strcasecmp(store->hosts[i].name, host) == 0) return (last_good_host_t *)&store->hosts[i];
	}
	return NULL;
}

static int is_same_address(const belle_sip_dns_last_good_address_t *a, const belle_sip_dns_last_good_address_t *b) {
	return a->ip.s_addr == b->ip.s_addr && a->port == b->port;
}

static int has_address(const last_good_host_t *host, const belle_sip_dns_last_good_address_t *address) {
	int i;
	for (i = 0; i < host->count; ++i) {
		if (is_same_address(&host->addresses[i], address)) return TRUE;
	}
	return FALSE;
}

/* The order isn't compared: a DNS server can rotate its answers, and the file doesn't need a new write for that.
 * belle_sip_dns_last_good_set() checks the first address of a remembered answer itself. */
static int
has_same_addresses(const last_good_host_t *host, const belle_sip_dns_last_good_address_t *addresses, int count) {
	int i;
	if (host->count != count) return FALSE;
	for (i = 0; i < count; ++i) {
		if (!has_address(host, &addresses[i])) return FALSE;
	}
	return TRUE;
}

/* Parses "<ip>[:<port>]". */
static int parse_address(char *text, belle_sip_dns_last_good_address_t *address) {
	char *port = strchr(text, ':');

	if (port) {
		char *end = NULL;
		long value;
		*port++ = '\0';
		if (*port < '1' || *port > '9') return -1;
		value = strtol(port, &end, 10);
		if (*end != '\0' || value > 65535) return -1;
		address->port = (uint16_t)value;
	}
	return inet_pton(AF_INET, text, &address->ip) == 1 ? 0 : -1;
}

static int parse_host_line(char *line, last_good_host_t *host) {
	char *time_field = strchr(line, ' ');
	char *address = time_field ? strchr(time_field + 1, ' ') : NULL;
	char *end = NULL;

	memset(host, 0, sizeof(*host));
	if (!address) return -1;
	*time_field++ = '\0';
	*address++ = '\0';

	if (!is_valid_host(line)) return -1;
	strcpy(host->name, line);

	if (*time_field < '0' || *time_field > '9') return -1;
	errno = 0;
	host->confirmed = host->saved = (int64_t)strtoll(time_field, &end, 10);
	if (errno != 0 || *end != '\0' || host->confirmed <= 0) return -1;

	while (address) {
		char *next = strchr(address, ',');
		if (next) *next++ = '\0';
		if (host->count == BELLE_SIP_DNS_LAST_GOOD_MAX_ADDRESSES) return -1;
		if (parse_address(address, &host->addresses[host->count]) != 0) return -1;
		host->count++;
		address = next;
	}
	host->saved_first = host->addresses[0];
	return 0;
}

/* Reads one line without its end of line. Returns 1 if there is one, 0 at the end of the file, -1 if it's damaged. */
static int read_line(FILE *f, char line[MAX_LINE_SIZE]) {
	size_t length;
	if (!fgets(line, MAX_LINE_SIZE, f)) return ferror(f) ? -1 : 0;
	length = strlen(line);
	if (length == 0 || line[length - 1] != '\n') return -1; /* binary, too long, or truncated */
	line[length - 1] = '\0';
	return 1;
}

static int load_hosts(belle_sip_dns_last_good_t *store, FILE *f) {
	char line[MAX_LINE_SIZE];
	int ret;

	if (read_line(f, line) != 1 || strcmp(line, FILE_HEADER) != 0) return -1;
	while ((ret = read_line(f, line)) == 1) {
		last_good_host_t *host = &store->hosts[store->host_count];
		if (store->host_count == BELLE_SIP_DNS_LAST_GOOD_MAX_HOSTS) return -1;
		if (parse_host_line(line, host) != 0 || find_host(store, host->name)) return -1;
		store->host_count++;
	}
	return ret;
}

static void load_file(belle_sip_dns_last_good_t *store) {
	FILE *f = fopen(store->file, "rb");
	if (!f) {
		if (errno != ENOENT) {
			belle_sip_warning("DNS last good: cannot read [%s]: %s", store->file, strerror(errno));
		}
		return;
	}
	if (load_hosts(store, f) != 0) {
		belle_sip_warning("DNS last good: [%s] is damaged, ignoring it.", store->file);
		store->host_count = 0;
	}
	fclose(f);
}

static int write_hosts(const belle_sip_dns_last_good_t *store, FILE *f) {
	int i, j;
	if (fprintf(f, "%s\n", FILE_HEADER) < 0) return -1;
	for (i = 0; i < store->host_count; ++i) {
		const last_good_host_t *host = &store->hosts[i];
		if (fprintf(f, "%s %lld", host->name, (long long)host->confirmed) < 0) return -1;
		for (j = 0; j < host->count; ++j) {
			char ip[INET_ADDRSTRLEN];
			if (!inet_ntop(AF_INET, (void *)&host->addresses[j].ip, ip, sizeof(ip))) return -1;
			if (fprintf(f, "%c%s", j == 0 ? ' ' : ',', ip) < 0) return -1;
			if (host->addresses[j].port != 0 && fprintf(f, ":%i", (int)host->addresses[j].port) < 0) return -1;
		}
		if (fputc('\n', f) == EOF) return -1;
	}
	return 0;
}

/* The rename makes the change atomic for a process that stops at any point. There is no fsync(), which can block the
 * main loop: the worst that a power cut can leave is a damaged file, which is the same as no file. */
static void save_file(belle_sip_dns_last_good_t *store) {
	char *tmp_file;
	FILE *f;
	int i, error = 0;

	if (!store->file) return;
	tmp_file = belle_sip_strdup_printf("%s.tmp", store->file);
	f = fopen(tmp_file, "wb");
	if (f) {
		error = write_hosts(store, f);
		if (fclose(f) != 0) error = -1;
#ifdef _WIN32
		if (error == 0) remove(store->file); /* rename() doesn't replace a file there */
#endif
		if (error == 0) error = rename(tmp_file, store->file);
		if (error != 0) {
			belle_sip_warning("DNS last good: cannot write [%s]: %s", store->file, strerror(errno));
			remove(tmp_file);
		}
	} else {
		belle_sip_warning("DNS last good: cannot create [%s]: %s", tmp_file, strerror(errno));
		error = -1;
	}
	if (error == 0) {
		for (i = 0; i < store->host_count; ++i) {
			store->hosts[i].saved = store->hosts[i].confirmed;
			store->hosts[i].saved_first = store->hosts[i].addresses[0];
		}
	}
	belle_sip_free(tmp_file);
}

belle_sip_dns_last_good_t *
belle_sip_dns_last_good_configure(belle_sip_dns_last_good_t *store, const char *file, int max_age_s, int wait_ms) {
	if (store && strcmp(store->file ? store->file : "", file ? file : "") != 0) {
		belle_sip_dns_last_good_destroy(store);
		store = NULL;
	}
	if (!store) {
		store = belle_sip_new0(belle_sip_dns_last_good_t);
		if (file) {
			store->file = belle_sip_strdup(file);
			load_file(store);
		}
	}
	store->max_age_s = max_age_s > 0 ? max_age_s : default_max_age_s;
	store->wait_ms = wait_ms > 0 ? wait_ms : default_wait_ms;
	belle_sip_message("DNS last good: fallback enabled, max age [%i] s, wait [%i] ms, [%i] host(s) loaded.",
	                  store->max_age_s, store->wait_ms, store->host_count);
	return store;
}

void belle_sip_dns_last_good_destroy(belle_sip_dns_last_good_t *store) {
	if (store->file) belle_sip_free(store->file);
	belle_sip_free(store);
}

int belle_sip_dns_last_good_get_wait_ms(const belle_sip_dns_last_good_t *store) {
	return store->wait_ms;
}

int belle_sip_dns_last_good_get(const belle_sip_dns_last_good_t *store,
                                const char *name,
                                belle_sip_dns_last_good_address_t addresses[BELLE_SIP_DNS_LAST_GOOD_MAX_ADDRESSES],
                                int64_t *age_s) {
	const last_good_host_t *host = find_host(store, name);
	int64_t age;

	if (!host) return 0;
	age = last_good_now(store) - host->confirmed;
	/* A time in the future means that the clock moved back: the real age is unknown. */
	if (age < 0 || age > store->max_age_s) return 0;
	if (addresses) memcpy(addresses, host->addresses, host->count * sizeof(*addresses));
	if (age_s) *age_s = age;
	return host->count;
}

void belle_sip_dns_last_good_set(belle_sip_dns_last_good_t *store,
                                 const char *name,
                                 const belle_sip_dns_last_good_address_t *addresses,
                                 int count,
                                 int remembered) {
	last_good_host_t *host = find_host(store, name);
	int64_t now = last_good_now(store);

	if (count <= 0 || !is_valid_host(name)) return;
	if (count > BELLE_SIP_DNS_LAST_GOOD_MAX_ADDRESSES) count = BELLE_SIP_DNS_LAST_GOOD_MAX_ADDRESSES;

	if (!host) {
		if (store->host_count < BELLE_SIP_DNS_LAST_GOOD_MAX_HOSTS) {
			host = &store->hosts[store->host_count++];
		} else {
			int i;
			host = &store->hosts[0];
			for (i = 1; i < store->host_count; ++i) {
				if (store->hosts[i].confirmed < host->confirmed) host = &store->hosts[i];
			}
		}
		memset(host, 0, sizeof(*host));
		strcpy(host->name, name);
	}
	if (!has_same_addresses(host, addresses, count)) host->saved = 0;
	/* DNS didn't rotate a remembered answer: its first address is the one that has just connected. If the file has
	 * another one first, which may be dead, a restart would try that one again. */
	if (remembered && !is_same_address(&addresses[0], &host->saved_first)) host->saved = 0;
	memcpy(host->addresses, addresses, count * sizeof(*addresses));
	host->count = count;
	host->confirmed = now;
	if (host->saved > now || now - host->saved > save_period_s) save_file(store);
}

void belle_sip_stack_set_dns_last_good_time_offset(belle_sip_stack_t *stack, int64_t offset_s) {
	if (stack->dns_last_good) stack->dns_last_good->time_offset_s = offset_s;
}
