/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vix.h"

#include "browser.h"
#include "buffer.h"
#include "command.h"
#include "keymap.h"
#include "lisp_runtime.h"
#include "syntax.h"
#include "build_info.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CTRL_KEY(k) ((k) & 0x1f)
#define VIX_VERSION "0.1.0"

static bool g_pending_g;

static bool open_generated_buffer_kind(App *app, const char *title, const char *text, BufferKind kind);

static void snapshot_free(char *p) { free(p); }

static void clear_stack(Snapshot *st, size_t *n) {
	for (size_t i = 0; i < *n; i++) snapshot_free(st[i].data);
	*n = 0;
}

static void push_undo(App *app) {
	if (app->undo_len == 64) {
		snapshot_free(app->undo[0].data);
		memmove(app->undo, app->undo + 1, sizeof(app->undo[0]) * 63);
		app->undo_len = 63;
	}
	char *copy = buffer_slice(&app->buf, 0, app->buf.len, NULL);
	if (!copy) return;
	app->undo[app->undo_len].data = copy;
	app->undo[app->undo_len].len = app->buf.len;
	app->undo[app->undo_len].cursor = app->buf.cursor;
	app->undo_len++;
	clear_stack(app->redo, &app->redo_len);
}

static bool restore_snapshot(App *app, bool undo_dir) {
	Snapshot *from = undo_dir ? app->undo : app->redo;
	Snapshot *to = undo_dir ? app->redo : app->undo;
	size_t *from_len = undo_dir ? &app->undo_len : &app->redo_len;
	size_t *to_len = undo_dir ? &app->redo_len : &app->undo_len;
	if (*from_len == 0) return false;
	char *cur = buffer_slice(&app->buf, 0, app->buf.len, NULL);
	if (!cur) return false;
	if (*to_len == 64) {
		snapshot_free(to[0].data);
		memmove(to, to + 1, sizeof(to[0]) * 63);
		*to_len = 63;
	}
	to[*to_len].data = cur;
	to[*to_len].len = app->buf.len;
	to[*to_len].cursor = app->buf.cursor;
	(*to_len)++;
	Snapshot snap = from[--(*from_len)];
	bool ok = buffer_replace(&app->buf, snap.data, snap.len, snap.cursor);
	snapshot_free(snap.data);
	return ok;
}

void app_set_status_for(App *app, int seconds, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(app->status, sizeof(app->status), fmt, ap);
	va_end(ap);
	app->status_set_at = time(NULL) + seconds;
}

void app_set_status(App *app, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(app->status, sizeof(app->status), fmt, ap);
	va_end(ap);
	app->status_set_at = time(NULL) + 5;
}

static void move_line_start(App *app) { while (app->buf.cursor > 0 && app->buf.data[app->buf.cursor - 1] != '\n') app->buf.cursor--; }
static void move_line_end(App *app) { while (app->buf.cursor < app->buf.len && app->buf.data[app->buf.cursor] != '\n') app->buf.cursor++; }

static size_t line_col_at_cursor(const Buffer *b, size_t *line_start_out) {
	size_t line_start = b->cursor;
	while (line_start > 0 && b->data[line_start - 1] != '\n') line_start--;
	size_t col = 0;
	for (size_t i = line_start; i < b->cursor;) {
		i = buffer_next_char_start(b, i);
		col++;
	}
	if (line_start_out) *line_start_out = line_start;
	return col;
}

static size_t line_index_for_col(const Buffer *b, size_t line_start, size_t col) {
	size_t i = line_start;
	for (size_t c = 0; c < col && i < b->len && b->data[i] != '\n'; c++) {
		size_t next = buffer_next_char_start(b, i);
		if (next <= i || next > b->len) break;
		i = next;
	}
	return i;
}

static void move_up(App *app) {
	size_t cur_start = 0;
	size_t col = line_col_at_cursor(&app->buf, &cur_start);
	if (cur_start == 0) return;
	size_t prev_end = cur_start - 1, prev_start = prev_end;
	while (prev_start > 0 && app->buf.data[prev_start - 1] != '\n') prev_start--;
	app->buf.cursor = line_index_for_col(&app->buf, prev_start, col);
	if (app->buf.cursor > prev_end) app->buf.cursor = prev_end;
}

static void move_down(App *app) {
	size_t col = line_col_at_cursor(&app->buf, NULL);
	size_t line_end = app->buf.cursor;
	while (line_end < app->buf.len && app->buf.data[line_end] != '\n') line_end++;
	if (line_end >= app->buf.len) return;
	size_t next_start = line_end + 1, next_end = next_start;
	while (next_end < app->buf.len && app->buf.data[next_end] != '\n') next_end++;
	app->buf.cursor = line_index_for_col(&app->buf, next_start, col);
	if (app->buf.cursor > next_end) app->buf.cursor = next_end;
}

static void page_down(App *app, Ui *ui) { for (int i = 0; i < (ui->rows > 2 ? ui->rows - 2 : 1); i++) move_down(app); }
static void page_up(App *app, Ui *ui) { for (int i = 0; i < (ui->rows > 2 ? ui->rows - 2 : 1); i++) move_up(app); }

static void move_word_next(App *app) {
	size_t i = app->buf.cursor;
	while (i < app->buf.len && isalnum((unsigned char)app->buf.data[i])) i++;
	while (i < app->buf.len && !isalnum((unsigned char)app->buf.data[i])) i++;
	app->buf.cursor = i;
}

static void move_word_prev(App *app) {
	size_t i = app->buf.cursor;
	if (i == 0) return;
	i--;
	while (i > 0 && !isalnum((unsigned char)app->buf.data[i])) i--;
	while (i > 0 && isalnum((unsigned char)app->buf.data[i-1])) i--;
	app->buf.cursor = i;
}

static void move_file_start(App *app) { app->buf.cursor = 0; }
static void move_file_end(App *app) { app->buf.cursor = app->buf.len; }

static bool search_apply(App *app, int dir) {
	if (!app->search[0]) return false;
	char *p = NULL;
	if (dir >= 0) {
		size_t start = app->search_pos < app->buf.len ? app->search_pos + 1 : 0;
		p = strstr(app->buf.data + start, app->search);
		if (!p) p = strstr(app->buf.data, app->search);
	} else {
		size_t pos = app->search_pos;
		for (size_t i = 0; i < app->buf.len; i++) {
			char *q = strstr(app->buf.data + i, app->search);
			if (!q) break;
			size_t qi = (size_t)(q - app->buf.data);
			if (qi >= pos) break;
			p = q;
			i = qi;
		}
		if (!p) {
			for (size_t i = 0; i < app->buf.len; i++) {
				char *q = strstr(app->buf.data + i, app->search);
				if (!q) break;
				p = q;
				i = (size_t)(q - app->buf.data);
			}
		}
	}
	if (!p) return false;
	app->buf.cursor = (size_t)(p - app->buf.data);
	app->search_pos = app->buf.cursor;
	return true;
}

void editor_cursor_row_col(const App *app, size_t *row, size_t *col) {
	size_t r = 0, c = 0;
	for (size_t i = 0; i < app->buf.cursor && i < app->buf.len;) {
		if (app->buf.data[i] == '\n') {
			r++;
			c = 0;
			i++;
			continue;
		}
		i = buffer_next_char_start(&app->buf, i);
		c++;
	}
	*row = r; *col = c;
}

void editor_ensure_cursor_visible(const App *app, Ui *ui) {
	size_t row, col;
	editor_cursor_row_col(app, &row, &col);
	(void)col;
	size_t text_rows = (ui->rows > 2) ? (size_t)(ui->rows - 2) : 1;
	if (row < ui->rowoff) ui->rowoff = row;
	if (row >= ui->rowoff + text_rows) ui->rowoff = row - text_rows + 1;
}

static size_t total_lines(const App *app) {
	if (app->buf.len == 0) return 1;
	size_t lines = 1;
	for (size_t i = 0; i < app->buf.len; i++) if (app->buf.data[i] == '\n') lines++;
	return lines;
}

int editor_line_no_width(const App *app) {
	if (!app->show_line_numbers) return 0;
	size_t n = total_lines(app);
	int w = 1;
	while (n >= 10) { n /= 10; w++; }
	return w + 2;
}

static void sync_current_buffer(App *app) {
	app->buffers[app->buffer_index] = app->buf;
}

static void switch_buffer(App *app, size_t idx) {
	sync_current_buffer(app);
	app->buffer_index = idx;
	app->buf = app->buffers[idx];
	syntax_set_file(app->buf.path);
	lisp_runtime_emit(app, "FILE_OPEN", app->buf.path[0] ? app->buf.path : NULL);
	lisp_runtime_emit(app, "PLUGIN_ON_OPEN", app->buf.path[0] ? app->buf.path : NULL);
}

static bool open_into_buffer(App *app, const char *path) {
	if (app->buffer_count >= 16) { app_set_status(app, "buffer limit reached"); return false; }
	Buffer b;
	if (!buffer_init(&b)) return false;
	if (!buffer_load(&b, path)) {
		snprintf(b.path, sizeof(b.path), "%s", path);
		b.modified = false;
	}
	b.kind = BUFFER_NORMAL;
	app->buffers[app->buffer_count] = b;
	switch_buffer(app, app->buffer_count);
	app->buffer_count++;
	return true;
}

static bool cmd_quit(App *app, const char *args) {
	(void)args;
	if (app->buf.modified) {
		app_set_status_for(app, 8, "No write since last change (use :q!)");
		return false;
	}
	app->running = false;
	return true;
}
static bool cmd_quit_force(App *app, const char *args) { (void)args; app->running = false; return true; }

static bool cmd_write(App *app, const char *args) {
	const char *path = (args && args[0]) ? args : app->buf.path;
	if (!path[0]) { app_set_status(app, "No file name"); return false; }
	lisp_runtime_emit(app, "FILE_SAVE_PRE", path);
	lisp_runtime_emit(app, "PLUGIN_ON_WRITE_PRE", path);
	if (!buffer_save(&app->buf, path)) { app_set_status(app, "Write failed: %s", path); return false; }
	lisp_runtime_emit(app, "FILE_SAVE_POST", path);
	lisp_runtime_emit(app, "PLUGIN_ON_WRITE_POST", path);
	sync_current_buffer(app);
	app_set_status(app, "\"%s\" %zuB written", path, app->buf.len);
	return true;
}

static bool cmd_write_quit(App *app, const char *args) { return cmd_write(app, args) ? (app->running = false, true) : false; }
static bool cmd_write_quit_force(App *app, const char *args) { return cmd_write(app, args) ? (app->running = false, true) : false; }
static bool cmd_set_number(App *app, const char *args) { (void)args; app->show_line_numbers = true; app_set_status(app, "set number"); return true; }
static bool cmd_set_nonumber(App *app, const char *args) { (void)args; app->show_line_numbers = false; app_set_status(app, "set nonumber"); return true; }
static bool cmd_set_relativenumber(App *app, const char *args) { (void)args; app->relative_line_numbers = true; app_set_status(app, "set relativenumber"); return true; }
static bool cmd_set_norelativenumber(App *app, const char *args) { (void)args; app->relative_line_numbers = false; app_set_status(app, "set norelativenumber"); return true; }
static bool cmd_help(App *app, const char *args) {
	(void)args;
	app_set_status_for(app, 12, "Vix: dd dw yy p u Ctrl-r / ? n N :ls :b N :browse :about");
	return true;
}
static bool cmd_edit(App *app, const char *args) { return args && args[0] ? open_into_buffer(app, args) : false; }
static bool cmd_bnext(App *app, const char *args) { (void)args; if (app->buffer_count) switch_buffer(app, (app->buffer_index + 1) % app->buffer_count); return true; }
static bool cmd_bprev(App *app, const char *args) { (void)args; if (app->buffer_count) switch_buffer(app, (app->buffer_index + app->buffer_count - 1) % app->buffer_count); return true; }

static bool cmd_ls(App *app, const char *args) {
	(void)args;
	char out[4096];
	size_t n = 0;
	n += (size_t)snprintf(out + n, sizeof(out) - n, "# Buffers\n\n");
	for (size_t i = 0; i < app->buffer_count && n + 64 < sizeof(out); i++) {
		Buffer *b = &app->buffers[i];
		n += (size_t)snprintf(out + n, sizeof(out) - n, "%c %2zu  %s%s\n",
			i == app->buffer_index ? '*' : ' ',
			i + 1,
			b->path[0] ? b->path : "[No Name]",
			b->modified ? " [+]" : "");
	}
	return open_generated_buffer_kind(app, "[Buffers]", out, BUFFER_LIST);
}

static bool cmd_b(App *app, const char *args) {
	if (!args || !args[0]) {
		app_set_status(app, "usage: :b <index>");
		return false;
	}
	char *end = NULL;
	long idx = strtol(args, &end, 10);
	if (end == args || idx <= 0 || (size_t)idx > app->buffer_count) {
		app_set_status(app, "invalid buffer index: %s", args);
		return false;
	}
	switch_buffer(app, (size_t)idx - 1);
	return true;
}

static bool open_generated_buffer_kind(App *app, const char *title, const char *text, BufferKind kind) {
	if (app->buffer_count >= 16) {
		app_set_status(app, "buffer limit reached");
		return false;
	}
	Buffer b;
	if (!buffer_init(&b)) return false;
	size_t n = strlen(text);
	if (n && !buffer_insert(&b, text, n)) {
		buffer_free(&b);
		return false;
	}
	b.cursor = 0;
	b.modified = false;
	b.kind = kind;
	snprintf(b.path, sizeof(b.path), "%s", title);
	app->buffers[app->buffer_count] = b;
	switch_buffer(app, app->buffer_count);
	app->buffer_count++;
	return true;
}

static bool cmd_about(App *app, const char *args) {
	(void)args;
	char page[4096];
	snprintf(page, sizeof(page),
		"# About vix\n\n"
		"Version: %s\n"
		"Build CC: %s\n"
		"Build CFLAGS: %s\n"
		"Build CPPFLAGS: %s\n"
		"Build LDFLAGS: %s\n"
		"Runtime: Lisp\n",
		VIX_VERSION,
		VIX_BUILD_CC,
		VIX_BUILD_CFLAGS,
		VIX_BUILD_CPPFLAGS,
		VIX_BUILD_LDFLAGS
	);
	return open_generated_buffer_kind(app, "[About]", page, BUFFER_ABOUT);
}

static bool cmd_term(App *app, const char *args) {
	(void)args;
	app->run_terminal = true;
	app->run_shell = false;
	app->shell_cmd[0] = '\0';
	return true;
}

static bool render_markdown_to_text(const char *src, char *out, size_t out_sz) {
	size_t w = 0;
	bool in_code = false;
	for (size_t i = 0; src[i] != '\0' && w + 2 < out_sz; ) {
		if (src[i] == '`' && src[i + 1] == '`' && src[i + 2] == '`') {
			in_code = !in_code;
			i += 3;
			continue;
		}
		if (!in_code && (i == 0 || src[i - 1] == '\n')) {
			while (src[i] == '#') i++;
			if (src[i] == ' ') i++;
			if ((src[i] == '-' || src[i] == '*') && src[i + 1] == ' ') {
				out[w++] = '-'; out[w++] = ' ';
				i += 2;
			}
		}
		if (!in_code && (src[i] == '*' || src[i] == '_' || src[i] == '~')) { i++; continue; }
		out[w++] = src[i++];
	}
	out[w] = '\0';
	return true;
}

static bool cmd_md(App *app, const char *args) {
	(void)args;
	char *src = buffer_slice(&app->buf, 0, app->buf.len, NULL);
	if (!src) return false;
	size_t out_sz = app->buf.len * 2 + 256;
	char *out = malloc(out_sz);
	if (!out) {
		free(src);
		return false;
	}
	render_markdown_to_text(src, out, out_sz);
	free(src);
	bool ok = open_generated_buffer_kind(app, "[Markdown Preview]", out, BUFFER_PREVIEW);
	free(out);
	return ok;
}

bool editor_open_file(App *app, const char *path) { return open_into_buffer(app, path); }
bool editor_open_generated(App *app, const char *title, const char *text, BufferKind kind) { return open_generated_buffer_kind(app, title, text, kind); }
void editor_switch_prev_buffer(App *app) {
	if (app->buffer_count <= 1) {
		app->buf.kind = BUFFER_LAUNCHER;
		app->buf.len = 0;
		app->buf.data[0] = '\0';
		app->buf.cursor = 0;
		return;
	}
	size_t prev = (app->buffer_index == 0) ? app->buffer_count - 1 : app->buffer_index - 1;
	app->buffers[app->buffer_index] = app->buf;
	app->buffer_index = prev;
	app->buf = app->buffers[prev];
	syntax_set_file(app->buf.path);
}

static bool cmd_browse(App *app, const char *args) { return browser_open(app, args); }

static bool cmd_mkdir(App *app, const char *args) {
	if (!args || !args[0]) return false;
	if (mkdir(args, 0755) != 0) { app_set_status(app, "mkdir failed: %s", strerror(errno)); return false; }
	app_set_status(app, "created dir: %s", args);
	return true;
}
static bool cmd_rm(App *app, const char *args) {
	if (!args || !args[0]) return false;
	if (remove(args) != 0) { app_set_status(app, "rm failed: %s", strerror(errno)); return false; }
	app_set_status(app, "removed: %s", args);
	return true;
}
static bool cmd_mv(App *app, const char *args) {
	if (!args || !args[0]) return false;
	char src[256], dst[256];
	if (sscanf(args, "%255s %255s", src, dst) != 2) { app_set_status(app, "usage: mv <src> <dst>"); return false; }
	if (rename(src, dst) != 0) { app_set_status(app, "mv failed: %s", strerror(errno)); return false; }
	app_set_status(app, "renamed %s -> %s", src, dst);
	return true;
}

static bool register_defaults(void) {
	return commands_register((Command){"q", "Quit", cmd_quit}) &&
	       commands_register((Command){"q!", "Quit without saving", cmd_quit_force}) &&
	       commands_register((Command){"w", "Write file", cmd_write}) &&
	       commands_register((Command){"wq", "Write and quit", cmd_write_quit}) &&
	       commands_register((Command){"wq!", "Write and quit (force)", cmd_write_quit_force}) &&
	       commands_register((Command){"e", "Edit file in new buffer", cmd_edit}) &&
	       commands_register((Command){"about", "Show about/build info", cmd_about}) &&
	       commands_register((Command){"md", "Render markdown preview", cmd_md}) &&
	       commands_register((Command){"browse", "Browse files", cmd_browse}) &&
	       commands_register((Command){"term", "Open interactive shell", cmd_term}) &&
	       commands_register((Command){"ls", "List buffers", cmd_ls}) &&
	       commands_register((Command){"b", "Switch to buffer index", cmd_b}) &&
	       commands_register((Command){"bnext", "Next buffer", cmd_bnext}) &&
	       commands_register((Command){"bprev", "Previous buffer", cmd_bprev}) &&
	       commands_register((Command){"set number", "Show line numbers", cmd_set_number}) &&
	       commands_register((Command){"set nonumber", "Hide line numbers", cmd_set_nonumber}) &&
	       commands_register((Command){"set relativenumber", "Show relative line numbers", cmd_set_relativenumber}) &&
	       commands_register((Command){"set norelativenumber", "Hide relative line numbers", cmd_set_norelativenumber}) &&
	       commands_register((Command){"mkdir", "Create directory", cmd_mkdir}) &&
	       commands_register((Command){"rm", "Remove file or empty directory", cmd_rm}) &&
	       commands_register((Command){"mv", "Rename/move file", cmd_mv}) &&
	       commands_register((Command){"help", "Show quick help", cmd_help});
}

static bool run_command(App *app, const char *line) {
	while (*line == ' ') line++;
	if (!*line) return false;
	if (line[0] == '!') {
		app->run_shell = true;
		app->run_terminal = false;
		snprintf(app->shell_cmd, sizeof(app->shell_cmd), "%s", line + 1);
		return true;
	}
	if (line[0] == '/' || line[0] == '?') {
		snprintf(app->search, sizeof(app->search), "%s", line + 1);
		app->search_dir = line[0] == '/' ? 1 : -1;
		app->search_pos = app->buf.cursor;
		if (!search_apply(app, app->search_dir)) app_set_status(app, "Pattern not found: %s", app->search);
		return true;
	}
	const Command *c = commands_find(line);
	if (c) return c->fn(app, "");
	char cmd[64] = {0}, args[512] = {0};
	if (sscanf(line, "%63s %511[^\n]", cmd, args) < 1) return false;
	c = commands_find(cmd);
	if (!c) { app_set_status(app, "Not an editor command: %s", cmd); return false; }
	return c->fn(app, args);
}

static void delete_range(App *app, size_t start, size_t end) {
	if (end <= start) return;
	push_undo(app);
	app->buf.cursor = start;
	buffer_delete(&app->buf, end - start);
	sync_current_buffer(app);
}

static void yank_range(App *app, size_t start, size_t end) {
	free(app->yank);
	app->yank = buffer_slice(&app->buf, start, end, &app->yank_len);
}

static void put_after(App *app) {
	if (!app->yank || !app->yank_len) return;
	push_undo(app);
	if (app->buf.cursor < app->buf.len) app->buf.cursor++;
	buffer_insert(&app->buf, app->yank, app->yank_len);
	sync_current_buffer(app);
}

static void insert_newline_below(App *app) {
	move_line_end(app);
	push_undo(app);
	char nl = '\n';
	buffer_insert(&app->buf, &nl, 1);
	sync_current_buffer(app);
	app->mode = MODE_INSERT;
}

static void insert_newline_above(App *app) {
	move_line_start(app);
	push_undo(app);
	char nl = '\n';
	buffer_insert(&app->buf, &nl, 1);
	buffer_move_left(&app->buf);
	sync_current_buffer(app);
	app->mode = MODE_INSERT;
}

static void op_delete_word(App *app) {
	size_t s = app->buf.cursor, e = s;
	while (e < app->buf.len && isalnum((unsigned char)app->buf.data[e])) e++;
	while (e < app->buf.len && !isalnum((unsigned char)app->buf.data[e]) && app->buf.data[e] != '\n') e++;
	yank_range(app, s, e);
	delete_range(app, s, e);
}

static void op_delete_line(App *app) {
	size_t s = app->buf.cursor, e = app->buf.cursor;
	while (s > 0 && app->buf.data[s - 1] != '\n') s--;
	while (e < app->buf.len && app->buf.data[e] != '\n') e++;
	if (e < app->buf.len) e++;
	yank_range(app, s, e);
	delete_range(app, s, e);
}

static void op_yank_line(App *app) {
	size_t s = app->buf.cursor, e = app->buf.cursor;
	while (s > 0 && app->buf.data[s - 1] != '\n') s--;
	while (e < app->buf.len && app->buf.data[e] != '\n') e++;
	if (e < app->buf.len) e++;
	yank_range(app, s, e);
	app_set_status(app, "1 line yanked");
}

static void op_delete_to_eol(App *app) {
	size_t s = app->buf.cursor, e = s;
	while (e < app->buf.len && app->buf.data[e] != '\n') e++;
	yank_range(app, s, e);
	delete_range(app, s, e);
}

static void op_change_word(App *app) {
	op_delete_word(app);
	app->mode = MODE_INSERT;
	app_set_status_for(app, 2, "-- INSERT --");
}

static void op_change_line(App *app) {
	size_t s = app->buf.cursor, e = app->buf.cursor;
	while (s > 0 && app->buf.data[s - 1] != '\n') s--;
	while (e < app->buf.len && app->buf.data[e] != '\n') e++;
	yank_range(app, s, e);
	delete_range(app, s, e);
	app->mode = MODE_INSERT;
	app_set_status_for(app, 2, "-- INSERT --");
}

static void op_change_to_eol(App *app) {
	op_delete_to_eol(app);
	app->mode = MODE_INSERT;
	app_set_status_for(app, 2, "-- INSERT --");
}

static void visual_range(const App *app, size_t *out_s, size_t *out_e) {
	size_t a = app->visual_start;
	size_t b = app->buf.cursor;
	if (a > b) { size_t tmp = a; a = b; b = tmp; }
	if (app->visual_line) {
		while (a > 0 && app->buf.data[a - 1] != '\n') a--;
		while (b < app->buf.len && app->buf.data[b] != '\n') b++;
		if (b < app->buf.len) b++;
	} else if (b < app->buf.len) {
		b = buffer_next_char_start(&app->buf, b);
	}
	*out_s = a;
	*out_e = b;
}

static void process_normal(App *app, Ui *ui, int k) {
	char keybuf[2] = {(char)(k < 256 ? k : 0), '\0'};
	lisp_runtime_emit(app, "INPUT", keybuf);
	lisp_runtime_emit(app, "PLUGIN_ON_KEY", keybuf);
	if (lisp_runtime_on_key(app, k)) return;

	if (app->buf.kind == BUFFER_LAUNCHER) {
		switch (k) {
		case 'e': ui->cmdline = true; ui->cmdlen = 2; memcpy(ui->cmd, "e ", 3); return;
		case 'b': cmd_browse(app, "."); return;
		case 'a': cmd_about(app, ""); return;
		case 't': cmd_term(app, ""); return;
		case 'q': app->running = false; return;
		case ':': ui->cmdline = true; ui->cmdlen = 0; ui->cmd[0] = '\0'; return;
		}
	}

	if (browser_handle_key(app, k)) return;

	if (k >= '1' && k <= '9') {
		app->count = app->count * 10 + (k - '0');
		if (app->count > 10000) app->count = 10000;
		return;
	}
	if (k == '0' && app->count > 0) {
		app->count = app->count * 10;
		if (app->count > 10000) app->count = 10000;
		return;
	}

	int n = app->count > 0 ? app->count : 1;
	app->count = 0;

	if (app->pending_d) {
		app->pending_d = false;
		if (k == 'd') { app->last_op = 'D'; app->last_op_count = n; for (int i = 0; i < n; i++) op_delete_line(app); return; }
		if (k == 'w') { app->last_op = 'W'; app->last_op_count = n; for (int i = 0; i < n; i++) op_delete_word(app); return; }
		if (k == '$') { app->last_op = '$'; app->last_op_count = 1; op_delete_to_eol(app); return; }
	}
	if (app->pending_c) {
		app->pending_c = false;
		if (k == 'c') { app->last_op = 'C'; app->last_op_count = 1; op_change_line(app); return; }
		if (k == 'w') { app->last_op = 'c'; app->last_op_count = 1; op_change_word(app); return; }
		if (k == '$') { app->last_op = 'S'; app->last_op_count = 1; op_change_to_eol(app); return; }
	}
	if (app->pending_y) {
		app->pending_y = false;
		if (k == 'y') { op_yank_line(app); return; }
	}
	if (g_pending_g) {
		g_pending_g = false;
		if (k == 'g') { move_file_start(app); return; }
	}

	switch (k) {
	case ':': ui->cmdline = true; ui->cmdlen = 0; ui->cmd[0] = '\0'; return;
	case '/': case '?': ui->cmdline = true; ui->cmdlen = 1; ui->cmd[0] = (char)k; ui->cmd[1] = '\0'; return;
	case 'i': case KEY_INSERT: if (app->buf.kind == BUFFER_LAUNCHER) app->buf.kind = BUFFER_NORMAL; app->mode = MODE_INSERT; app_set_status_for(app, 2, "-- INSERT --"); return;
	case 'I': move_line_start(app); if (app->buf.kind == BUFFER_LAUNCHER) app->buf.kind = BUFFER_NORMAL; app->mode = MODE_INSERT; app_set_status_for(app, 2, "-- INSERT --"); return;
	case 'a': if (app->buf.cursor < app->buf.len) buffer_move_right(&app->buf); if (app->buf.kind == BUFFER_LAUNCHER) app->buf.kind = BUFFER_NORMAL; app->mode = MODE_INSERT; app_set_status_for(app, 2, "-- INSERT --"); return;
	case 'A': move_line_end(app); if (app->buf.kind == BUFFER_LAUNCHER) app->buf.kind = BUFFER_NORMAL; app->mode = MODE_INSERT; app_set_status_for(app, 2, "-- INSERT --"); return;
	case 'v': app->mode = MODE_VISUAL; app->visual_start = app->buf.cursor; app->visual_line = false; app->visual_block = false; app_set_status_for(app, 2, "-- VISUAL --"); return;
	case 'V': app->mode = MODE_VISUAL; app->visual_start = app->buf.cursor; app->visual_line = true; app->visual_block = false; app_set_status_for(app, 2, "-- VISUAL LINE --"); return;
	case CTRL_KEY('v'): app->mode = MODE_VISUAL; app->visual_start = app->buf.cursor; app->visual_line = false; app->visual_block = true; app_set_status_for(app, 2, "-- VISUAL BLOCK --"); return;
	case 'j': case KEY_ARROW_DOWN: for (int i = 0; i < n; i++) move_down(app); return;
	case 'k': case KEY_ARROW_UP: for (int i = 0; i < n; i++) move_up(app); return;
	case 'h': case KEY_ARROW_LEFT: for (int i = 0; i < n; i++) buffer_move_left(&app->buf); return;
	case 'l': case KEY_ARROW_RIGHT: for (int i = 0; i < n; i++) buffer_move_right(&app->buf); return;
	case '0': case KEY_HOME: move_line_start(app); return;
	case '$': case KEY_END: move_line_end(app); return;
	case 'w': for (int i = 0; i < n; i++) move_word_next(app); return;
	case 'b': for (int i = 0; i < n; i++) move_word_prev(app); return;
	case 'g': g_pending_g = true; return;
	case 'G': move_file_end(app); return;
	case 'o': app->last_op = 'o'; app->last_op_count = 1; insert_newline_below(app); return;
	case 'O': app->last_op = 'O'; app->last_op_count = 1; insert_newline_above(app); return;
	case 'd': app->pending_d = true; return;
	case 'c': app->pending_c = true; return;
	case 'y': app->pending_y = true; return;
	case 'x':
		app->last_op = 'x';
		app->last_op_count = n;
		push_undo(app);
		for (int i = 0; i < n && app->buf.cursor < app->buf.len; i++) {
			size_t next = buffer_next_char_start(&app->buf, app->buf.cursor);
			buffer_delete(&app->buf, next - app->buf.cursor);
		}
		sync_current_buffer(app);
		return;
	case 'X':
		app->last_op = 'X';
		app->last_op_count = n;
		push_undo(app);
		for (int i = 0; i < n && app->buf.cursor > 0; i++) {
			size_t prev = buffer_prev_char_start(&app->buf, app->buf.cursor);
			size_t del = app->buf.cursor - prev;
			app->buf.cursor = prev;
			buffer_delete(&app->buf, del);
		}
		sync_current_buffer(app);
		return;
	case 'p': app->last_op = 'p'; app->last_op_count = 1; put_after(app); return;
	case '.':
		if (app->last_op == 'D') { for (int i = 0; i < app->last_op_count; i++) op_delete_line(app); }
		else if (app->last_op == 'W') { for (int i = 0; i < app->last_op_count; i++) op_delete_word(app); }
		else if (app->last_op == '$') { op_delete_to_eol(app); }
		else if (app->last_op == 'C') { op_change_line(app); }
		else if (app->last_op == 'c') { op_change_word(app); }
		else if (app->last_op == 'S') { op_change_to_eol(app); }
		else if (app->last_op == 'x') {
			push_undo(app);
			for (int i = 0; i < app->last_op_count && app->buf.cursor < app->buf.len; i++) {
				size_t next = buffer_next_char_start(&app->buf, app->buf.cursor);
				buffer_delete(&app->buf, next - app->buf.cursor);
			}
			sync_current_buffer(app);
		}
		else if (app->last_op == 'p') { put_after(app); }
		return;
	case 'u': restore_snapshot(app, true); sync_current_buffer(app); return;
	case CTRL_KEY('r'): restore_snapshot(app, false); sync_current_buffer(app); return;
	case 'n': search_apply(app, app->search_dir ? app->search_dir : 1); return;
	case 'N': search_apply(app, app->search_dir ? -app->search_dir : -1); return;
	case KEY_PAGE_DOWN: page_down(app, ui); return;
	case KEY_PAGE_UP: page_up(app, ui); return;
	default:
		if (k > 0 && k < 128) {
			const char *bound = keymap_lookup(MODE_NORMAL, (char)k);
			if (bound) run_command(app, bound);
		}
		return;
	}
}

static char matching_close(char open) {
	switch (open) {
	case '(': return ')';
	case '[': return ']';
	case '{': return '}';
	case '"': return '"';
	case '\'': return '\'';
	default: return 0;
	}
}

static void insert_auto_indent(App *app) {
	size_t ls = app->buf.cursor;
	while (ls > 0 && app->buf.data[ls - 1] != '\n') ls--;
	char indent[128];
	size_t ilen = 0;
	while (ls + ilen < app->buf.cursor && ilen + 2 < sizeof(indent) &&
	       (app->buf.data[ls + ilen] == ' ' || app->buf.data[ls + ilen] == '\t')) {
		indent[ilen] = app->buf.data[ls + ilen];
		ilen++;
	}
	char prev = app->buf.cursor > 0 ? app->buf.data[app->buf.cursor - 1] : 0;
	char next = app->buf.cursor < app->buf.len ? app->buf.data[app->buf.cursor] : 0;
	bool extra = (prev == '{' || prev == ':' || prev == '(');
	buffer_insert(&app->buf, "\n", 1);
	if (ilen > 0) buffer_insert(&app->buf, indent, ilen);
	if (extra) buffer_insert(&app->buf, "    ", 4);
	if (prev == '{' && next == '}') {
		size_t mid = app->buf.cursor;
		buffer_insert(&app->buf, "\n", 1);
		if (ilen > 0) buffer_insert(&app->buf, indent, ilen);
		app->buf.cursor = mid;
	}
}

static void process_insert(App *app, int k) {
	if (k == 27) { app->mode = MODE_NORMAL; app_set_status_for(app, 2, ""); return; }
	if (k == KEY_ARROW_LEFT) { buffer_move_left(&app->buf); return; }
	if (k == KEY_ARROW_RIGHT) { buffer_move_right(&app->buf); return; }
	if (k == KEY_ARROW_UP) { move_up(app); return; }
	if (k == KEY_ARROW_DOWN) { move_down(app); return; }
	if (k == 127 || k == CTRL_KEY('h') || k == KEY_DELETE) {
		push_undo(app);
		if (k == KEY_DELETE) {
			size_t next = buffer_next_char_start(&app->buf, app->buf.cursor);
			if (next > app->buf.cursor) buffer_delete(&app->buf, next - app->buf.cursor);
		} else if (app->buf.cursor > 0) {
			char prev_c = app->buf.data[app->buf.cursor - 1];
			char next_c = app->buf.cursor < app->buf.len ? app->buf.data[app->buf.cursor] : 0;
			if (matching_close(prev_c) && matching_close(prev_c) == next_c) {
				app->buf.cursor--;
				buffer_delete(&app->buf, 2);
			} else {
				size_t prev = buffer_prev_char_start(&app->buf, app->buf.cursor);
				size_t n = app->buf.cursor - prev;
				app->buf.cursor = prev;
				buffer_delete(&app->buf, n);
			}
		}
		sync_current_buffer(app);
		return;
	}
	if (k == '\r' || k == '\n') {
		push_undo(app);
		insert_auto_indent(app);
		if (app->buf.kind == BUFFER_LAUNCHER) app->buf.kind = BUFFER_NORMAL;
		sync_current_buffer(app);
		return;
	}
	char ch = (char)k;
	if ((ch == ')' || ch == ']' || ch == '}' || ch == '"' || ch == '\'') &&
	    app->buf.cursor < app->buf.len && app->buf.data[app->buf.cursor] == ch) {
		buffer_move_right(&app->buf);
		return;
	}
	char close = matching_close(ch);
	if (close) {
		push_undo(app);
		char pair[2] = { ch, close };
		buffer_insert(&app->buf, pair, 2);
		app->buf.cursor--;
		if (app->buf.kind == BUFFER_LAUNCHER) app->buf.kind = BUFFER_NORMAL;
		sync_current_buffer(app);
		return;
	}
	if (k == '\t' || (k >= 32 && k <= 126) || (k >= 128 && k <= 255)) {
		push_undo(app);
		buffer_insert(&app->buf, &ch, 1);
		if (app->buf.kind == BUFFER_LAUNCHER) app->buf.kind = BUFFER_NORMAL;
		sync_current_buffer(app);
	}
}

static int run_external_shell(App *app, Ui *ui) {
	const char *shell = getenv("SHELL");
	if (!shell || !shell[0]) shell = "/bin/sh";
	ui_shutdown(ui);
	write(STDOUT_FILENO, "\x1b[2J\x1b[H\x1b[?25h", 14);
	int rc;
	if (app->run_terminal) {
		rc = system(shell);
	} else {
		rc = system(app->shell_cmd);
		fputs("\n[press Enter to return to vix] ", stdout);
		fflush(stdout);
		int c;
		while ((c = getchar()) != '\n' && c != EOF) {}
	}
	if (!ui_init(ui)) {
		app->running = false;
		return rc;
	}
	ui_refresh_size(ui);
	app->run_terminal = false;
	app->run_shell = false;
	app->shell_cmd[0] = '\0';
	app_set_status(app, "shell exited (%d)", rc);
	return rc;
}

#define CMD_HIST_MAX 32
static char g_cmd_hist[CMD_HIST_MAX][256];
static int g_cmd_hist_len = 0;
static int g_cmd_hist_pos = -1;

static void process_cmdline(App *app, Ui *ui, int k) {
	if (k == 27) { ui->cmdline = false; g_cmd_hist_pos = -1; return; }
	if (k == '\r') {
		ui->cmd[ui->cmdlen] = '\0';
		if (ui->cmdlen > 0) {
			if (g_cmd_hist_len < CMD_HIST_MAX) {
				snprintf(g_cmd_hist[g_cmd_hist_len++], sizeof(g_cmd_hist[0]), "%s", ui->cmd);
			} else {
				memmove(g_cmd_hist, g_cmd_hist + 1, sizeof(g_cmd_hist[0]) * (CMD_HIST_MAX - 1));
				snprintf(g_cmd_hist[CMD_HIST_MAX - 1], sizeof(g_cmd_hist[0]), "%s", ui->cmd);
			}
		}
		g_cmd_hist_pos = -1;
		run_command(app, ui->cmd);
		ui->cmdline = false;
		return;
	}
	if (k == KEY_ARROW_UP && g_cmd_hist_len > 0) {
		if (g_cmd_hist_pos < 0) g_cmd_hist_pos = g_cmd_hist_len - 1;
		else if (g_cmd_hist_pos > 0) g_cmd_hist_pos--;
		snprintf(ui->cmd, sizeof(ui->cmd), "%s", g_cmd_hist[g_cmd_hist_pos]);
		ui->cmdlen = strlen(ui->cmd);
		return;
	}
	if (k == KEY_ARROW_DOWN && g_cmd_hist_pos >= 0) {
		if (g_cmd_hist_pos + 1 < g_cmd_hist_len) {
			g_cmd_hist_pos++;
			snprintf(ui->cmd, sizeof(ui->cmd), "%s", g_cmd_hist[g_cmd_hist_pos]);
			ui->cmdlen = strlen(ui->cmd);
		} else {
			g_cmd_hist_pos = -1;
			ui->cmd[0] = '\0';
			ui->cmdlen = 0;
		}
		return;
	}
	if (k == '\t' && ui->cmdlen > 0 && ui->cmd[0] != '/' && ui->cmd[0] != '?') {
		size_t n = 0;
		const Command *cmds = commands_all(&n);
		for (size_t i = 0; i < n; i++) {
			if (strncmp(cmds[i].name, ui->cmd, ui->cmdlen) == 0) {
				snprintf(ui->cmd, sizeof(ui->cmd), "%s", cmds[i].name);
				ui->cmdlen = strlen(ui->cmd);
				return;
			}
		}
		return;
	}
	if (k == 127 || k == CTRL_KEY('h')) {
		if (ui->cmdlen > 0) {
			size_t i = ui->cmdlen - 1;
			while (i > 0 && (((unsigned char)ui->cmd[i] & 0xc0u) == 0x80u)) i--;
			ui->cmdlen = i;
			ui->cmd[ui->cmdlen] = '\0';
		}
		return;
	}
	if (((k >= 32 && k <= 126) || (k >= 128 && k <= 255)) && ui->cmdlen + 1 < sizeof(ui->cmd)) {
		ui->cmd[ui->cmdlen++] = (char)k;
		ui->cmd[ui->cmdlen] = '\0';
	}
}

static void process_visual(App *app, Ui *ui, int k) {
	if (k == 27) {
		app->mode = MODE_NORMAL;
		app_set_status_for(app, 2, "");
		return;
	}
	switch (k) {
	case 'j': case KEY_ARROW_DOWN: move_down(app); return;
	case 'k': case KEY_ARROW_UP: move_up(app); return;
	case 'h': case KEY_ARROW_LEFT: buffer_move_left(&app->buf); return;
	case 'l': case KEY_ARROW_RIGHT: buffer_move_right(&app->buf); return;
	case '0': case KEY_HOME: move_line_start(app); return;
	case '$': case KEY_END: move_line_end(app); return;
	case 'w': move_word_next(app); return;
	case 'b': move_word_prev(app); return;
	case 'G': move_file_end(app); return;
	case KEY_PAGE_DOWN: page_down(app, ui); return;
	case KEY_PAGE_UP: page_up(app, ui); return;
	case 'V': app->visual_line = !app->visual_line; app_set_status_for(app, 2, app->visual_line ? "-- VISUAL LINE --" : "-- VISUAL --"); return;
	case 'y': {
		size_t s = 0, e = 0;
		visual_range(app, &s, &e);
		yank_range(app, s, e);
		app->mode = MODE_NORMAL;
		app_set_status(app, "yanked %zu bytes", e - s);
		return;
	}
	case 'd': case 'x': {
		size_t s = 0, e = 0;
		visual_range(app, &s, &e);
		yank_range(app, s, e);
		delete_range(app, s, e);
		app->mode = MODE_NORMAL;
		app_set_status_for(app, 2, "");
		return;
	}
	case 'c': {
		size_t s = 0, e = 0;
		visual_range(app, &s, &e);
		yank_range(app, s, e);
		delete_range(app, s, e);
		app->mode = MODE_INSERT;
		app_set_status_for(app, 2, "-- INSERT --");
		return;
	}
	}
}

void editor_process_key(App *app, Ui *ui, int k) {
	if (k == KEY_NULL) return;
	if (ui->cmdline) process_cmdline(app, ui, k);
	else if (app->mode == MODE_INSERT) process_insert(app, k);
	else if (app->mode == MODE_VISUAL) process_visual(app, ui, k);
	else process_normal(app, ui, k);
	if (app->run_terminal || app->run_shell) run_external_shell(app, ui);
}

bool editor_init(App *app, int argc, char **argv) {
	memset(app, 0, sizeof(*app));
	app->mode = MODE_NORMAL;
	app->running = true;
	app->show_line_numbers = true;
	app->search_dir = 1;
	if (!buffer_init(&app->buf) || !commands_init() || !keymap_init()) return false;
	if (!register_defaults()) return false;

	app->buffers[0] = app->buf;
	app->buffer_count = 1;
	app->buffer_index = 0;

	lisp_runtime_init(app);
	syntax_set_file(app->buf.path);
	if (argc > 1) {
		if (!open_into_buffer(app, argv[1])) {
			app_set_status(app, "\"%s\" [New]", argv[1]);
			snprintf(app->buf.path, sizeof(app->buf.path), "%s", argv[1]);
		}
	} else {
		app->buf.kind = BUFFER_LAUNCHER;
	}
	app_set_status_for(app, 10, "Vix ready. :help");
	return true;
}

void editor_shutdown(App *app) {
	lisp_runtime_close(app);
	for (size_t i = 0; i < app->buffer_count; i++) {
		if (i != app->buffer_index) buffer_free(&app->buffers[i]);
	}
	clear_stack(app->undo, &app->undo_len);
	clear_stack(app->redo, &app->redo_len);
	free(app->yank);
	keymap_free();
	commands_free();
	syntax_cleanup();
	buffer_free(&app->buf);
}
