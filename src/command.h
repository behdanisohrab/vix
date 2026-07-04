/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef KATEB_COMMAND_H
#define KATEB_COMMAND_H

#include <stdbool.h>
#include <stddef.h>

struct App;

typedef bool (*CommandFn)(struct App *app, const char *args);

typedef struct {
	const char *name;
	const char *help;
	CommandFn fn;
} Command;

bool commands_init(void);
void commands_free(void);
bool commands_register(Command c);
const Command *commands_find(const char *name);
const Command *commands_all(size_t *count);

#endif
