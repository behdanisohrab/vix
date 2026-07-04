/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "keymap.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
	KeyBinding *items;
	size_t len;
	size_t cap;
} KeyStore;

static KeyStore g_keys;

bool keymap_init(void) {
	memset(&g_keys, 0, sizeof(g_keys));
	return true;
}

void keymap_free(void) {
	free(g_keys.items);
	memset(&g_keys, 0, sizeof(g_keys));
}

bool keymap_register(KeyBinding b) {
	if (g_keys.len == g_keys.cap) {
		size_t cap = g_keys.cap ? g_keys.cap * 2 : 16;
		KeyBinding *p = realloc(g_keys.items, cap * sizeof(*p));
		if (!p) return false;
		g_keys.items = p;
		g_keys.cap = cap;
	}
	g_keys.items[g_keys.len++] = b;
	return true;
}

const char *keymap_lookup(Mode mode, char key) {
	for (size_t i = 0; i < g_keys.len; i++) {
		if (g_keys.items[i].mode == mode && g_keys.items[i].key == key)
			return g_keys.items[i].command;
	}
	return NULL;
}
