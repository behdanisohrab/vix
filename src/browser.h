/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef VIX_BROWSER_H
#define VIX_BROWSER_H

#include "app.h"
#include <stdbool.h>

bool browser_open(App *app, const char *path);
bool browser_open_current(App *app);
bool browser_handle_key(App *app, int k);

#endif
