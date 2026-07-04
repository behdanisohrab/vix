/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "command.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
	Command *items;
	size_t len;
	size_t cap;
} CommandStore;

static CommandStore g_store;

bool commands_init(void) {
	memset(&g_store, 0, sizeof(g_store));
	return true;
}

void commands_free(void) {
	free(g_store.items);
	memset(&g_store, 0, sizeof(g_store));
}

bool commands_register(Command c) {
	if (g_store.len == g_store.cap) {
		size_t cap = g_store.cap ? g_store.cap * 2 : 16;
		Command *p = realloc(g_store.items, cap * sizeof(*p));
		if (!p) return false;
		g_store.items = p;
		g_store.cap = cap;
	}
	g_store.items[g_store.len++] = c;
	return true;
}

const Command *commands_find(const char *name) {
	for (size_t i = 0; i < g_store.len; i++) {
		if (strcmp(g_store.items[i].name, name) == 0)
			return &g_store.items[i];
	}
	return NULL;
}

const Command *commands_all(size_t *count) {
	if (count) *count = g_store.len;
	return g_store.items;
}
