/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "browser.h"
#include "vix.h"

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>

typedef struct {
	char name[512];
	bool is_dir;
	off_t size;
} BrowserEntry;

static int browser_entry_cmp(const void *a, const void *b) {
	const BrowserEntry *ea = a;
	const BrowserEntry *eb = b;
	if (ea->is_dir != eb->is_dir) return ea->is_dir ? -1 : 1;
	return strcmp(ea->name, eb->name);
}

static const char *human_size(off_t sz, char *buf, size_t n) {
	if (sz < 1024) snprintf(buf, n, "%lldB", (long long)sz);
	else if (sz < 1024 * 1024) snprintf(buf, n, "%.1fK", (double)sz / 1024.0);
	else snprintf(buf, n, "%.1fM", (double)sz / (1024.0 * 1024.0));
	return buf;
}

static bool browser_appendf(char **buf, size_t *cap, size_t *len, const char *fmt, ...) {
	va_list ap;
	for (;;) {
		va_start(ap, fmt);
		int need = vsnprintf(*buf + *len, *cap - *len, fmt, ap);
		va_end(ap);
		if (need < 0) return false;
		if (*len + (size_t)need < *cap) {
			*len += (size_t)need;
			return true;
		}
		size_t ncap = (*cap) * 2;
		while (ncap <= *len + (size_t)need) ncap *= 2;
		char *p = realloc(*buf, ncap);
		if (!p) return false;
		*buf = p;
		*cap = ncap;
	}
}

bool browser_open(App *app, const char *args) {
	bool show_hidden = (app->buf.kind == BUFFER_BROWSER) ? app->buf.browser_show_hidden : false;
	const char *path = (args && args[0]) ? args :
		((app->buf.kind == BUFFER_BROWSER && app->buf.browser_root[0]) ? app->buf.browser_root : ".");
	DIR *d = opendir(path);
	if (!d) {
		app_set_status(app, "browse failed: %s", path);
		return false;
	}
	size_t ent_cap = 64, ent_len = 0;
	BrowserEntry *ents = calloc(ent_cap, sizeof(*ents));
	if (!ents) { closedir(d); return false; }

	struct dirent *de;
	while ((de = readdir(d))) {
		if (strcmp(de->d_name, ".") == 0) continue;
		if (!show_hidden && de->d_name[0] == '.') continue;
		char full[1024];
		struct stat st;
		snprintf(full, sizeof(full), "%s/%s", path, de->d_name);
		if (stat(full, &st) != 0) continue;
		if (ent_len == ent_cap) {
			ent_cap *= 2;
			BrowserEntry *p = realloc(ents, ent_cap * sizeof(*ents));
			if (!p) { free(ents); closedir(d); return false; }
			ents = p;
		}
		BrowserEntry *e = &ents[ent_len++];
		snprintf(e->name, sizeof(e->name), "%s", de->d_name);
		e->is_dir = S_ISDIR(st.st_mode);
		e->size = st.st_size;
	}
	closedir(d);
	qsort(ents, ent_len, sizeof(*ents), browser_entry_cmp);

	size_t cap = 8192, len = 0;
	char *out = calloc(1, cap);
	if (!out) { free(ents); return false; }
	browser_appendf(&out, &cap, &len, "File Browser\n");
	browser_appendf(&out, &cap, &len, "Path: %s\n", path);
	browser_appendf(&out, &cap, &len, "Entries: %zu  Hidden: %s\n", ent_len, show_hidden ? "on" : "off");
	browser_appendf(&out, &cap, &len, "Keys: Enter open  - parent  r refresh  . hidden  q close\n\n");
	browser_appendf(&out, &cap, &len, "[D] ..\n");
	for (size_t i = 0; i < ent_len; i++) {
		char hs[32];
		const char *type = ents[i].is_dir ? "[D]" : "[F]";
		if (ents[i].is_dir) {
			browser_appendf(&out, &cap, &len, "%s %s\n", type, ents[i].name);
		} else {
			browser_appendf(&out, &cap, &len, "%s %-44s %8s\n", type, ents[i].name, human_size(ents[i].size, hs, sizeof(hs)));
		}
	}
	free(ents);

	if (!editor_open_generated(app, "[File Browser]", out, BUFFER_BROWSER)) {
		free(out);
		return false;
	}
	char *first = strstr(app->buf.data, "\n[D] ..\n");
	if (first) app->buf.cursor = (size_t)(first - app->buf.data) + 1;
	free(out);
	app->buf.browser_show_hidden = show_hidden;
	snprintf(app->buf.browser_root, sizeof(app->buf.browser_root), "%s", path);
	app_set_status(app, "browse: %s (%zu items)", path, ent_len);
	return true;
}

bool browser_open_current(App *app) {
	if (app->buf.kind != BUFFER_BROWSER) return false;
	size_t start = app->buf.cursor;
	while (start > 0 && app->buf.data[start - 1] != '\n') start--;
	size_t end = start;
	while (end < app->buf.len && app->buf.data[end] != '\n') end++;
	if (end <= start + 4) return false;
	if (strncmp(app->buf.data + start, "[D] ", 4) != 0 &&
	    strncmp(app->buf.data + start, "[F] ", 4) != 0) return false;

	bool is_dir = (app->buf.data[start + 1] == 'D');
	size_t name_start = start + 4;
	size_t name_end = end;
	if (!is_dir) {
		/* Trim trailing size column */
		while (name_end > name_start && app->buf.data[name_end - 1] != ' ') name_end--;
		while (name_end > name_start && app->buf.data[name_end - 1] == ' ') name_end--;
	}
	size_t n = name_end - name_start;
	if (n == 0 || n >= 512) return false;
	char name[512];
	memcpy(name, app->buf.data + name_start, n);
	name[n] = '\0';

	if (strcmp(name, "..") == 0) {
		char parent[1024];
		snprintf(parent, sizeof(parent), "%s/..", app->buf.browser_root);
		return browser_open(app, parent);
	}
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s", app->buf.browser_root, name);
	if (is_dir) return browser_open(app, path);
	return editor_open_file(app, path);
}

bool browser_handle_key(App *app, int k) {
	if (app->buf.kind != BUFFER_BROWSER) return false;
	if (k == '\r') { browser_open_current(app); return true; }
	if (k == '-') {
		char parent[1024];
		snprintf(parent, sizeof(parent), "%s/..", app->buf.browser_root);
		browser_open(app, parent);
		return true;
	}
	if (k == 'r') { browser_open(app, app->buf.browser_root); return true; }
	if (k == '.') {
		app->buf.browser_show_hidden = !app->buf.browser_show_hidden;
		browser_open(app, app->buf.browser_root);
		return true;
	}
	if (k == 'q') {
		editor_switch_prev_buffer(app);
		app_set_status(app, "browse closed");
		return true;
	}
	return false;
}
