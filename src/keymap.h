/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef KATEB_KEYMAP_H
#define KATEB_KEYMAP_H

#include "mode.h"

#include <stdbool.h>

typedef struct {
	Mode mode;
	char key;
	const char *command;
} KeyBinding;

bool keymap_init(void);
void keymap_free(void);
bool keymap_register(KeyBinding b);
const char *keymap_lookup(Mode mode, char key);

#endif
