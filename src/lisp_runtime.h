/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef KATEB_LISP_RUNTIME_H
#define KATEB_LISP_RUNTIME_H

#include <stdbool.h>

struct App;

bool lisp_runtime_init(struct App *app);
void lisp_runtime_close(struct App *app);
void lisp_runtime_emit(struct App *app, const char *event, const char *arg1);
bool lisp_runtime_on_key(struct App *app, int key);
void lisp_runtime_poll(struct App *app);

#endif
