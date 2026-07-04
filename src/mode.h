/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef KATEB_MODE_H
#define KATEB_MODE_H

typedef enum {
	MODE_NORMAL = 0,
	MODE_INSERT = 1,
	MODE_VISUAL = 2,
	MODE_OPERATOR_PENDING = 3,
} Mode;

static inline const char *mode_name(Mode mode) {
	switch (mode) {
	case MODE_NORMAL: return "NORMAL";
	case MODE_INSERT: return "INSERT";
	case MODE_VISUAL: return "VISUAL";
	case MODE_OPERATOR_PENDING: return "OP_PENDING";
	default: return "UNKNOWN";
	}
}

#endif
