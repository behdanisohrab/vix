/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef VIX_SYNTAX_H
#define VIX_SYNTAX_H

#include <stddef.h>

void syntax_set_file(const char *path);
void syntax_begin_viewport(void);
void syntax_prime_viewport_state(const char *buf, size_t len);
void syntax_render_line(const char *s, size_t len, int max_cols);
void syntax_cleanup(void);

#endif
