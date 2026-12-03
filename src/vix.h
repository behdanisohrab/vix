/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef VIX_H
#define VIX_H

#include "app.h"
#include "mode.h"

#include <stdbool.h>
#include <stddef.h>

enum {
	KEY_NULL = 0,
	KEY_ARROW_LEFT = 1000,
	KEY_ARROW_RIGHT,
	KEY_ARROW_UP,
	KEY_ARROW_DOWN,
	KEY_DELETE,
	KEY_INSERT,
	KEY_HOME,
	KEY_END,
	KEY_PAGE_UP,
	KEY_PAGE_DOWN,
};

typedef struct {
	int rows;
	int cols;
	size_t rowoff;
	bool cmdline;
	char cmd[256];
	size_t cmdlen;
} Ui;

void app_set_status_for(App *app, int seconds, const char *fmt, ...);
void app_set_status(App *app, const char *fmt, ...);

bool editor_init(App *app, int argc, char **argv);
void editor_shutdown(App *app);
void editor_process_key(App *app, Ui *ui, int k);
void editor_cursor_row_col(const App *app, size_t *row, size_t *col);
void editor_ensure_cursor_visible(const App *app, Ui *ui);
int editor_line_no_width(const App *app);
bool editor_open_file(App *app, const char *path);
bool editor_open_generated(App *app, const char *title, const char *text, BufferKind kind);
void editor_switch_prev_buffer(App *app);

bool ui_init(Ui *ui);
void ui_shutdown(Ui *ui);
void ui_refresh_size(Ui *ui);
int ui_read_key(void);
void ui_render(App *app, Ui *ui);

#endif
