/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vix.h"

#include "syntax.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static struct termios g_orig;
static bool g_raw;

static void ui_shutdown_atexit(void) {
	ui_shutdown(NULL);
}

void ui_shutdown(Ui *ui) {
	(void)ui;
	if (g_raw) {
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_orig);
		g_raw = false;
	}
}

bool ui_init(Ui *ui) {
	memset(ui, 0, sizeof(*ui));
	if (tcgetattr(STDIN_FILENO, &g_orig) == -1) return false;
	atexit(ui_shutdown_atexit);
	struct termios raw = g_orig;
	raw.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
	raw.c_oflag &= ~(OPOST);
	raw.c_cflag |= CS8;
	raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
	raw.c_cc[VMIN] = 0;
	raw.c_cc[VTIME] = 1;
	if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) return false;
	g_raw = true;
	return true;
}

void ui_refresh_size(Ui *ui) {
	struct winsize ws;
	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0) {
		ui->rows = 24;
		ui->cols = 80;
	} else {
		ui->rows = ws.ws_row;
		ui->cols = ws.ws_col;
	}
}

int ui_read_key(void) {
	char c;
	ssize_t n = read(STDIN_FILENO, &c, 1);
	if (n != 1) return KEY_NULL;
	if (c != '\x1b') return (unsigned char)c;
	char seq[3];
	if (read(STDIN_FILENO, &seq[0], 1) != 1) return '\x1b';
	if (read(STDIN_FILENO, &seq[1], 1) != 1) return '\x1b';
	if (seq[0] == '[') {
		if (seq[1] >= '0' && seq[1] <= '9') {
			if (read(STDIN_FILENO, &seq[2], 1) != 1) return '\x1b';
			if (seq[2] == '~') {
				switch (seq[1]) {
				case '1': return KEY_HOME;
				case '2': return KEY_INSERT;
				case '3': return KEY_DELETE;
				case '4': return KEY_END;
				case '5': return KEY_PAGE_UP;
				case '6': return KEY_PAGE_DOWN;
				case '7': return KEY_HOME;
				case '8': return KEY_END;
				}
			}
		} else {
			switch (seq[1]) {
			case 'A': return KEY_ARROW_UP;
			case 'B': return KEY_ARROW_DOWN;
			case 'C': return KEY_ARROW_RIGHT;
			case 'D': return KEY_ARROW_LEFT;
			case 'H': return KEY_HOME;
			case 'F': return KEY_END;
			}
		}
	}
	return '\x1b';
}

static void draw_welcome(const App *app, const Ui *ui, size_t screen_row, size_t file_rows) {
	typedef struct { const char *vis; const char *styled; } WelcomeLine;
	const WelcomeLine lines[] = {
		{ "vix - Vi eXtended",               "\x1b[1;37mvix\x1b[0m \x1b[90m-\x1b[39m Vi eXtended" },
		{ "",                                "" },
		{ "version 0.1.0 (Lisp-configured)", "\x1b[90mversion 0.1.0 (Lisp-configured)\x1b[39m" },
		{ "by Sohrab Behdani",               "\x1b[90mby Sohrab Behdani\x1b[39m" },
		{ "",                                "" },
		{ "type  :e <file>   to edit a file",    "type  \x1b[36m:e <file>\x1b[39m   to edit a file" },
		{ "type  :browse     to browse files",   "type  \x1b[36m:browse\x1b[39m     to browse files" },
		{ "type  :help       for keybindings",   "type  \x1b[36m:help\x1b[39m       for keybindings" },
		{ "type  :q          to exit",           "type  \x1b[36m:q\x1b[39m          to exit" },
	};
	size_t line_count = sizeof(lines) / sizeof(lines[0]);
	if (app->buf.kind != BUFFER_LAUNCHER) return;
	size_t start_row = file_rows > line_count ? (file_rows - line_count) / 2 : 0;
	write(STDOUT_FILENO, "\x1b[34m~\x1b[39m", 11);
	if (screen_row < start_row || screen_row >= start_row + line_count) return;

	const WelcomeLine *wl = &lines[screen_row - start_row];
	int vlen = (int)strlen(wl->vis);
	if (vlen == 0 || ui->cols <= 4) return;
	if (vlen > ui->cols - 2) {
		write(STDOUT_FILENO, " ", 1);
		write(STDOUT_FILENO, wl->vis, (size_t)(ui->cols - 2));
		return;
	}
	int pad = (ui->cols - vlen) / 2;
	if (pad > 1) pad--;
	while (pad-- > 0) write(STDOUT_FILENO, " ", 1);
	write(STDOUT_FILENO, wl->styled, strlen(wl->styled));
}

static const char *mode_color(Mode m) {
	switch (m) {
	case MODE_INSERT: return "\x1b[30;42m";
	case MODE_VISUAL: return "\x1b[30;43m";
	default: return "\x1b[30;46m";
	}
}

static void draw_rows(App *app, Ui *ui) {
	size_t i = 0, current_row = 0;
	size_t cursor_row = 0, cursor_col = 0;
	size_t file_rows = (ui->rows > 2) ? (size_t)(ui->rows - 2) : 1;
	int gutter = editor_line_no_width(app);
	editor_cursor_row_col(app, &cursor_row, &cursor_col);
	(void)cursor_col;
	while (current_row < ui->rowoff && i < app->buf.len) if (app->buf.data[i++] == '\n') current_row++;
	syntax_begin_viewport();
	syntax_prime_viewport_state(app->buf.data, i);

	for (size_t screen_row = 0; screen_row < file_rows; screen_row++, current_row++) {
		write(STDOUT_FILENO, "\x1b[K", 3);
		bool focused = (current_row == cursor_row);
		if (focused) write(STDOUT_FILENO, "\x1b[48;5;236m", 11);
		if (i >= app->buf.len) {
			if (app->buf.len == 0 && app->buf.kind == BUFFER_LAUNCHER) draw_welcome(app, ui, screen_row, file_rows);
			else write(STDOUT_FILENO, "~", 1);
			if (focused) write(STDOUT_FILENO, "\x1b[0m", 4);
			write(STDOUT_FILENO, "\r\n", 2);
			continue;
		}

		if (gutter > 0) {
			char ln[32];
			size_t disp = current_row + 1;
			if (app->relative_line_numbers && current_row != cursor_row) {
				disp = current_row > cursor_row ? current_row - cursor_row : cursor_row - current_row;
			}
			snprintf(ln, sizeof(ln), "%*zu ", gutter - 1, disp);
			write(STDOUT_FILENO, focused ? "\x1b[33m" : "\x1b[90m", 5);
			write(STDOUT_FILENO, ln, strlen(ln));
			write(STDOUT_FILENO, "\x1b[39m", 5);
		}

		size_t line_start = i;
		while (i < app->buf.len && app->buf.data[i] != '\n') i++;
		bool vis_hl = false;
		if (app->mode == MODE_VISUAL) {
			size_t va = app->visual_start, vb = app->buf.cursor;
			if (va > vb) { size_t t = va; va = vb; vb = t; }
			if (i >= va && line_start <= vb) vis_hl = true;
		}
		if (vis_hl) write(STDOUT_FILENO, "\x1b[48;5;238m", 11);
		syntax_render_line(app->buf.data + line_start, i - line_start, ui->cols - gutter);
		if (vis_hl) write(STDOUT_FILENO, "\x1b[49m", 5);
		if (i < app->buf.len && app->buf.data[i] == '\n') i++;
		if (focused) write(STDOUT_FILENO, "\x1b[0m", 4);
		write(STDOUT_FILENO, "\x1b[K\r\n", 6);
	}
}

static void draw_status(App *app, Ui *ui) {
	char left[256], right[128];
	size_t row, col;
	editor_cursor_row_col(app, &row, &col);
	if (app->status_set_at && time(NULL) > app->status_set_at) app->status[0] = '\0';

	snprintf(left, sizeof(left), " %.180s %s",
		app->buf.path[0] ? app->buf.path : "[No Name]",
		app->buf.modified ? "[+]" : "");
	if (app->git_status[0]) {
		snprintf(right, sizeof(right), " %.64s | %s | %zu,%zu ", app->git_status, mode_name(app->mode), row + 1, col + 1);
	} else {
		snprintf(right, sizeof(right), " %s | %zu,%zu ", mode_name(app->mode), row + 1, col + 1);
	}
	if (app->search[0]) {
		size_t matches = 0, slen = strlen(app->search);
		const char *p = app->buf.data;
		while (slen > 0 && (p = strstr(p, app->search)) != NULL) {
			matches++;
			p += slen;
		}
		char mbuf[32];
		snprintf(mbuf, sizeof(mbuf), "[%zu matches] ", matches);
		strncat(right, mbuf, sizeof(right) - strlen(right) - 1);
	}

	const char *mc = mode_color(app->mode);
	write(STDOUT_FILENO, mc, strlen(mc));
	write(STDOUT_FILENO, " ", 1);
	write(STDOUT_FILENO, mode_name(app->mode), strlen(mode_name(app->mode)));
	write(STDOUT_FILENO, " \x1b[0m", 5);
	write(STDOUT_FILENO, "\x1b[7m", 4);

	int used = (int)strlen(mode_name(app->mode)) + 2;
	int llen = (int)strlen(left), rlen = (int)strlen(right);
	if (llen > ui->cols - used) llen = ui->cols - used;
	if (llen > 0) write(STDOUT_FILENO, left, (size_t)llen);
	for (int j = used + llen; j < ui->cols - rlen; j++) write(STDOUT_FILENO, " ", 1);
	if (rlen > 0 && rlen < ui->cols) write(STDOUT_FILENO, right, (size_t)rlen);
	write(STDOUT_FILENO, "\x1b[m\r\n", 5);

	write(STDOUT_FILENO, "\x1b[K", 3);
	if (ui->cmdline) {
		write(STDOUT_FILENO, ":", 1);
		write(STDOUT_FILENO, ui->cmd, ui->cmdlen);
	} else if (app->status[0]) {
		write(STDOUT_FILENO, app->status, strlen(app->status));
	}
}

void ui_render(App *app, Ui *ui) {
	editor_ensure_cursor_visible(app, ui);
	write(STDOUT_FILENO, "\x1b[?25l\x1b[H", 9);
	draw_rows(app, ui);
	draw_status(app, ui);

	size_t row, col;
	editor_cursor_row_col(app, &row, &col);
	size_t y = row - ui->rowoff + 1;
	size_t x = col + 1 + (size_t)editor_line_no_width(app);
	if (ui->cmdline) { y = (size_t)ui->rows; x = ui->cmdlen + 2; }
	char buf[32];
	snprintf(buf, sizeof(buf), "\x1b[%zu;%zuH", y, x);
	write(STDOUT_FILENO, buf, strlen(buf));
	write(STDOUT_FILENO, "\x1b[?25h", 6);
}
