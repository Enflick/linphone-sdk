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

#include "fake_dns_server.h"

#include "bctoolbox/port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_RULES 32
#define MAX_PENDING 32
#define MAX_PACKET 512
#define DNS_HEADER_SIZE 12

typedef struct rule {
	char name[256];
	int type;
	int scripted; /* 0 if the rule only counts the queries */
	fake_dns_failure_t failure;
	int ttl;
	int delay_ms;
	char data[256]; /* empty if it fails */
	int query_count;
} rule_t;

typedef struct pending_answer {
	uint64_t due_ms; /* 0 if unused */
	struct sockaddr_in to;
	uint8_t packet[MAX_PACKET];
	size_t size;
} pending_answer_t;

struct fake_dns_server {
	bctbx_socket_t sock;
	char address[32];
	bctbx_thread_t thread;
	bctbx_mutex_t mutex; /* protects what is below */
	int running;
	int rule_count;
	rule_t rules[MAX_RULES];
	pending_answer_t pending[MAX_PENDING]; /* used only by the thread */
};

static rule_t *find_rule(fake_dns_server_t *server, const char *name, int type) {
	int i;
	for (i = 0; i < server->rule_count; ++i) {
		if (server->rules[i].type == type && strcasecmp(server->rules[i].name, name) == 0) return &server->rules[i];
	}
	return NULL;
}

static rule_t *get_rule(fake_dns_server_t *server, const char *name, int type) {
	rule_t *rule = find_rule(server, name, type);
	if (!rule) {
		if (server->rule_count == MAX_RULES) abort();
		rule = &server->rules[server->rule_count++];
		snprintf(rule->name, sizeof(rule->name), "%s", name);
		rule->type = type;
	}
	return rule;
}

static int is_known_name(const fake_dns_server_t *server, const char *name) {
	int i;
	for (i = 0; i < server->rule_count; ++i) {
		if (server->rules[i].scripted && strcasecmp(server->rules[i].name, name) == 0) return TRUE;
	}
	return FALSE;
}

static uint8_t *put16(uint8_t *p, int value) {
	*p++ = (uint8_t)(value >> 8);
	*p++ = (uint8_t)value;
	return p;
}

/* Everything in an answer record that comes before its data. The name points to the question. */
static uint8_t *put_record_header(uint8_t *p, int type, int ttl, int data_size) {
	p = put16(p, 0xC000 | DNS_HEADER_SIZE);
	p = put16(p, type);
	p = put16(p, 1);
	p = put16(p, ttl >> 16);
	p = put16(p, ttl);
	return put16(p, data_size);
}

static uint8_t *put_name(uint8_t *p, const char *name) {
	while (*name) {
		size_t length = strcspn(name, ".");
		*p++ = (uint8_t)length;
		memcpy(p, name, length);
		p += length;
		name += length;
		if (*name == '.') ++name;
	}
	*p++ = 0;
	return p;
}

static uint8_t *put_records(uint8_t *p, const rule_t *rule, int *count) {
	char data[sizeof(rule->data)];
	char *item, *next;

	strcpy(data, rule->data);
	for (item = data; item; item = next) {
		int size = rule->type == FakeDnsA ? 4 : 16;
		next = strchr(item, ',');
		if (next) *next++ = '\0';
		if (rule->type == FakeDnsSRV) {
			char *target = strchr(item, ' ') + 1;
			p = put_record_header(p, rule->type, rule->ttl, 6 + (int)strlen(target) + 2);
			p = put16(p, ++*count); /* priority */
			p = put16(p, 1);        /* weight */
			p = put16(p, atoi(item));
			p = put_name(p, target);
			continue;
		}
		p = put_record_header(p, rule->type, rule->ttl, size);
		if (inet_pton(rule->type == FakeDnsA ? AF_INET : AF_INET6, item, p) != 1) abort();
		p += size;
		++*count;
	}
	return p;
}

/* Reads the question. Returns the size of the header and question, or 0 if it isn't valid. */
static size_t parse_question(const uint8_t *query, size_t size, char name[256], int *type) {
	size_t pos = DNS_HEADER_SIZE, length = 0;
	if (size < DNS_HEADER_SIZE + 5) return 0;
	while (pos < size && query[pos] != 0) {
		size_t label = query[pos++];
		if (label > 63 || pos + label >= size || length + label + 1 >= 256) return 0;
		if (length > 0) name[length++] = '.';
		memcpy(name + length, query + pos, label);
		length += label;
		pos += label;
	}
	name[length] = '\0';
	if (pos + 5 > size) return 0;
	*type = (query[pos + 1] << 8) | query[pos + 2];
	return pos + 5;
}

static void
process_query(fake_dns_server_t *server, const uint8_t *query, size_t size, const struct sockaddr_in *from) {
	char name[256];
	int type = 0, answers = 0, rcode = 0, i;
	size_t question_end = parse_question(query, size, name, &type);
	pending_answer_t *answer = NULL;
	uint8_t *p;
	rule_t *rule;

	if (question_end == 0) return;
	rule = get_rule(server, name, type);
	rule->query_count++;
	if (rule->scripted && rule->data[0] == '\0' && rule->failure == FakeDnsDrop) return;

	for (i = 0; i < MAX_PENDING && !answer; ++i) {
		if (server->pending[i].due_ms == 0) answer = &server->pending[i];
	}
	if (!answer) return;
	memcpy(answer->packet, query, question_end);
	p = answer->packet + question_end;
	if (!rule->scripted) {
		if (!is_known_name(server, name)) rcode = 3;
	} else if (rule->data[0] != '\0') {
		p = put_records(p, rule, &answers);
	} else if (rule->failure == FakeDnsNxDomain) {
		rcode = 3;
	} else if (rule->failure == FakeDnsRefused) {
		rcode = 5;
	} else if (rule->failure == FakeDnsServFail) {
		rcode = 2;
	}
	put16(answer->packet + 2, 0x8580 | rcode); /* authoritative answer, recursion desired and available */
	put16(answer->packet + 4, 1);
	put16(answer->packet + 6, answers);
	put16(answer->packet + 8, 0);
	put16(answer->packet + 10, 0);
	answer->size = (size_t)(p - answer->packet);
	answer->to = *from;
	answer->due_ms = bctbx_get_cur_time_ms() + (uint64_t)rule->delay_ms;
}

static void send_due_answers(fake_dns_server_t *server) {
	uint64_t now = bctbx_get_cur_time_ms();
	int i;
	for (i = 0; i < MAX_PENDING; ++i) {
		pending_answer_t *answer = &server->pending[i];
		if (answer->due_ms == 0 || answer->due_ms > now) continue;
		bctbx_sendto(server->sock, answer->packet, answer->size, 0, (struct sockaddr *)&answer->to, sizeof(answer->to));
		answer->due_ms = 0;
	}
}

static void *fake_dns_server_run(void *data) {
	fake_dns_server_t *server = (fake_dns_server_t *)data;
	int running = TRUE;

	while (running) {
		uint8_t query[MAX_PACKET];
		struct sockaddr_in from;
		socklen_t fromlen = sizeof(from);
		struct timeval timeout = {0, 5000};
		fd_set set;
		ssize_t size = 0;

		FD_ZERO(&set);
		FD_SET(server->sock, &set);
		if (select((int)server->sock + 1, &set, NULL, NULL, &timeout) > 0) {
			size = bctbx_recvfrom(server->sock, query, sizeof(query), 0, (struct sockaddr *)&from, &fromlen);
		}
		bctbx_mutex_lock(&server->mutex);
		if (size > 0) process_query(server, query, (size_t)size, &from);
		send_due_answers(server);
		running = server->running;
		bctbx_mutex_unlock(&server->mutex);
	}
	return NULL;
}

fake_dns_server_t *fake_dns_server_new(void) {
	fake_dns_server_t *server = (fake_dns_server_t *)calloc(1, sizeof(*server));
	struct sockaddr_in addr;
	socklen_t addrlen = sizeof(addr);

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	server->sock = bctbx_socket(AF_INET, SOCK_DGRAM, 0);
	if (bctbx_bind(server->sock, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
	    bctbx_getsockname(server->sock, (struct sockaddr *)&addr, &addrlen) != 0) {
		abort();
	}
	snprintf(server->address, sizeof(server->address), "[127.0.0.1]:%d", ntohs(addr.sin_port));
	server->running = TRUE;
	bctbx_mutex_init(&server->mutex, NULL);
	bctbx_thread_create(&server->thread, NULL, fake_dns_server_run, server);
	return server;
}

void fake_dns_server_destroy(fake_dns_server_t *server) {
	bctbx_mutex_lock(&server->mutex);
	server->running = FALSE;
	bctbx_mutex_unlock(&server->mutex);
	bctbx_thread_join(server->thread, NULL);
	bctbx_mutex_destroy(&server->mutex);
	bctbx_socket_close(server->sock);
	free(server);
}

const char *fake_dns_server_get_address(const fake_dns_server_t *server) {
	return server->address;
}

static void
set_rule(fake_dns_server_t *server, const char *name, int type, int ttl, const char *data, fake_dns_failure_t failure) {
	rule_t *rule;
	bctbx_mutex_lock(&server->mutex);
	rule = get_rule(server, name, type);
	rule->scripted = TRUE;
	rule->ttl = ttl;
	rule->delay_ms = 0;
	rule->failure = failure;
	snprintf(rule->data, sizeof(rule->data), "%s", data);
	bctbx_mutex_unlock(&server->mutex);
}

void fake_dns_server_answer(
    fake_dns_server_t *server, const char *name, fake_dns_type_t type, int ttl, const char *data) {
	set_rule(server, name, type, ttl, data, FakeDnsEmpty);
}

void fake_dns_server_fail(fake_dns_server_t *server,
                          const char *name,
                          fake_dns_type_t type,
                          fake_dns_failure_t failure) {
	set_rule(server, name, type, 0, "", failure);
}

void fake_dns_server_set_delay(fake_dns_server_t *server, const char *name, fake_dns_type_t type, int delay_ms) {
	bctbx_mutex_lock(&server->mutex);
	get_rule(server, name, type)->delay_ms = delay_ms;
	bctbx_mutex_unlock(&server->mutex);
}

int fake_dns_server_get_query_count(fake_dns_server_t *server, const char *name, fake_dns_type_t type) {
	int count;
	bctbx_mutex_lock(&server->mutex);
	count = get_rule(server, name, type)->query_count;
	bctbx_mutex_unlock(&server->mutex);
	return count;
}
