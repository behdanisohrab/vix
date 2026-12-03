/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef KATEB_APP_H
#define KATEB_APP_H

#include "buffer.h"
#include "mode.h"

#include <stdbool.h>
#include <time.h>

typedef struct {
	char *data;
	size_t len;
	size_t cursor;
} Snapshot;

typedef struct App {
	Buffer buf;
	Buffer buffers[16];
	size_t buffer_count;
	size_t buffer_index;
	Mode mode;
	bool running;
	bool show_line_numbers;
	bool relative_line_numbers;
	int quit_guard;
	bool pending_d;
	bool pending_y;
	bool pending_c;
	int count;
	int last_op;
	int last_op_count;
	size_t visual_start;
	bool visual_line;
	bool visual_block;
	char *yank;
	size_t yank_len;
	char search[128];
	int search_dir;
	size_t search_pos;
	Snapshot undo[64], redo[64];
	size_t undo_len, redo_len;
	char status[256];
	char git_status[128];
	bool run_shell;
	bool run_terminal;
	char shell_cmd[512];
	time_t status_set_at;
	void *runtime;
} App;

void app_set_status(App *app, const char *fmt, ...);

#endif
