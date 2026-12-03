/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vix.h"
#include "lisp_runtime.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
	App app;
	Ui ui;
	if (!editor_init(&app, argc, argv)) {
		fprintf(stderr, "vix: init failed\n");
		return 1;
	}
	if (!ui_init(&ui)) {
		fprintf(stderr, "vix: failed to initialize terminal\n");
		editor_shutdown(&app);
		return 1;
	}

	bool need_render = true;
	while (app.running) {
		lisp_runtime_poll(&app);
		if (need_render) {
			ui_refresh_size(&ui);
			ui_render(&app, &ui);
			need_render = false;
		}
		int k = ui_read_key();
		if (k != KEY_NULL) {
			editor_process_key(&app, &ui, k);
			need_render = true;
		}
	}

	ui_shutdown(&ui);
	write(STDOUT_FILENO, "\x1b[2J\x1b[H", 7);
	editor_shutdown(&app);
	return 0;
}
