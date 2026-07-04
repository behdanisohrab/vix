/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "syntax.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define KEYWORD_MAX 8192
#define REGION_MAX 256
#define COMMENT_MAX 8

typedef struct {
	char *word;
	char color[16];
} KeywordRule;

typedef struct {
	char start[64];
	char end[64];
	char color[16];
	bool valid;
} RegionRule;

static KeywordRule g_kw[KEYWORD_MAX];
static size_t g_kw_count;
static RegionRule g_regions[REGION_MAX];
static size_t g_region_count;
static char g_comment_prefix[COMMENT_MAX][8];
static size_t g_comment_count;
static bool g_loaded;
static char g_loaded_path[512];
static int g_active_region;

static void out(const char *s) { write(STDOUT_FILENO, s, strlen(s)); }

static const char *group_to_color(const char *group) {
	if (strstr(group, "Comment")) return "\x1b[90m";
	if (strstr(group, "String") || strstr(group, "Character")) return "\x1b[32m";
	if (strstr(group, "Number") || strstr(group, "Float")) return "\x1b[35m";
	if (strstr(group, "Type") || strstr(group, "StorageClass") || strstr(group, "Structure")) return "\x1b[36m";
	if (strstr(group, "Constant") || strstr(group, "Boolean")) return "\x1b[33m";
	if (strstr(group, "Statement") || strstr(group, "Conditional") || strstr(group, "Repeat") || strstr(group, "Keyword")) return "\x1b[34m";
	if (strstr(group, "Function")) return "\x1b[96m";
	if (strstr(group, "PreProc") || strstr(group, "Include") || strstr(group, "Define")) return "\x1b[95m";
	return "\x1b[39m";
}

static void clear_rules(void) {
	for (size_t i = 0; i < g_kw_count; i++) {
		free(g_kw[i].word);
		g_kw[i].word = NULL;
	}
	g_kw_count = 0;
	g_region_count = 0;
	g_comment_count = 0;
	g_active_region = -1;
	g_loaded = false;
	g_loaded_path[0] = '\0';
}

void syntax_cleanup(void) {
	clear_rules();
}

static char *dupstr_local(const char *s) {
	size_t n = strlen(s);
	char *p = malloc(n + 1);
	if (!p) return NULL;
	memcpy(p, s, n + 1);
	return p;
}

static void unescape_vim(char *s) {
	char *w = s;
	for (char *r = s; *r; r++) {
		if (*r == '\\' && r[1]) {
			r++;
			*w++ = *r;
		} else {
			*w++ = *r;
		}
	}
	*w = '\0';
}

static bool contains_meta(const char *s) {
	for (; *s; s++) {
		if (strchr("[](){}.*+?|^$", *s)) return true;
	}
	return false;
}

static void add_comment_prefix(const char *pfx) {
	if (!pfx || !pfx[0] || g_comment_count >= COMMENT_MAX) return;
	for (size_t i = 0; i < g_comment_count; i++) {
		if (strcmp(g_comment_prefix[i], pfx) == 0) return;
	}
	snprintf(g_comment_prefix[g_comment_count++], sizeof(g_comment_prefix[0]), "%s", pfx);
}

static void add_keyword_rule(const char *group, const char *word) {
	if (!word || !word[0] || g_kw_count >= KEYWORD_MAX) return;
	g_kw[g_kw_count].word = dupstr_local(word);
	if (!g_kw[g_kw_count].word) return;
	snprintf(g_kw[g_kw_count].color, sizeof(g_kw[g_kw_count].color), "%s", group_to_color(group));
	g_kw_count++;
}

static void add_region_rule(const char *group, const char *start, const char *end) {
	if (!start || !end || !start[0] || !end[0] || g_region_count >= REGION_MAX) return;
	char s[32], e[32];
	snprintf(s, sizeof(s), "%s", start);
	snprintf(e, sizeof(e), "%s", end);
	unescape_vim(s);
	unescape_vim(e);
	if (contains_meta(s) || contains_meta(e)) return;
	RegionRule *r = &g_regions[g_region_count++];
	snprintf(r->start, sizeof(r->start), "%s", s);
	snprintf(r->end, sizeof(r->end), "%s", e);
	snprintf(r->color, sizeof(r->color), "%s", group_to_color(group));
	r->valid = true;
}

static const char *ext_from_path(const char *path) {
	if (!path || !path[0]) return NULL;
	const char *dot = strrchr(path, '.');
	if (!dot || dot[1] == '\0') return NULL;
	return dot + 1;
}

static void map_filetype(char *ft, size_t n, const char *path) {
	const char *base = path ? strrchr(path, '/') : NULL;
	base = base ? base + 1 : path;
	if (base && base[0]) {
		if (!strcmp(base, "Makefile") || !strcmp(base, "makefile")) { snprintf(ft, n, "make"); return; }
		if (!strcmp(base, "Dockerfile")) { snprintf(ft, n, "dockerfile"); return; }
		if (!strcmp(base, "CMakeLists.txt")) { snprintf(ft, n, "cmake"); return; }
		if (!strcmp(base, ".bashrc") || !strcmp(base, ".zshrc") || !strcmp(base, ".profile")) { snprintf(ft, n, "sh"); return; }
		if (!strcmp(base, ".gitignore")) { snprintf(ft, n, "gitignore"); return; }
		if (!strcmp(base, ".gitattributes")) { snprintf(ft, n, "gitattributes"); return; }
		if (!strcmp(base, ".vimrc")) { snprintf(ft, n, "vim"); return; }
	}
	const char *ext = ext_from_path(path);
	if (!ext) { ft[0] = '\0'; return; }
	snprintf(ft, n, "%s", ext);
	if (!strcmp(ext, "h") || !strcmp(ext, "c")) snprintf(ft, n, "c");
	else if (!strcmp(ext, "cc") || !strcmp(ext, "cpp") || !strcmp(ext, "cxx") || !strcmp(ext, "hpp")) snprintf(ft, n, "cpp");
	else if (!strcmp(ext, "py")) snprintf(ft, n, "python");
	else if (!strcmp(ext, "js") || !strcmp(ext, "mjs")) snprintf(ft, n, "javascript");
	else if (!strcmp(ext, "ts")) snprintf(ft, n, "typescript");
	else if (!strcmp(ext, "rs")) snprintf(ft, n, "rust");
	else if (!strcmp(ext, "go")) snprintf(ft, n, "go");
	else if (!strcmp(ext, "sh") || !strcmp(ext, "bash") || !strcmp(ext, "zsh")) snprintf(ft, n, "sh");
	else if (!strcmp(ext, "md")) snprintf(ft, n, "markdown");
	else if (!strcmp(ext, "yml")) snprintf(ft, n, "yaml");
	else if (!strcmp(ext, "lisp") || !strcmp(ext, "el") || !strcmp(ext, "scm") || !strcmp(ext, "clj")) snprintf(ft, n, "lisp");
	else if (!strcmp(ext, "mk")) snprintf(ft, n, "make");
	else if (!strcmp(ext, "vim")) snprintf(ft, n, "vim");
}

static bool try_open_syntax(FILE **fp, char *loaded, size_t loaded_sz, const char *ft) {
	const char *candidates[] = {
		"src/syntax/%s.vim",
		"/usr/share/vim/vim92/syntax/%s.vim",
		"/usr/share/vim/vim91/syntax/%s.vim",
		"/usr/share/vim/vim90/syntax/%s.vim",
	};
	char p[512];
	for (size_t i = 0; i < sizeof(candidates)/sizeof(candidates[0]); i++) {
		snprintf(p, sizeof(p), candidates[i], ft);
		FILE *f = fopen(p, "r");
		if (f) {
			*fp = f;
			snprintf(loaded, loaded_sz, "%s", p);
			return true;
		}
	}
	return false;
}

static void parse_syn_keyword(char *line) {
	char *tok = strtok(line, " \t\r\n");
	if (!tok || strcmp(tok, "syn") != 0) return;
	tok = strtok(NULL, " \t\r\n");
	if (!tok || strcmp(tok, "keyword") != 0) return;
	char *group = strtok(NULL, " \t\r\n");
	if (!group) return;
	char *w;
	while ((w = strtok(NULL, " \t\r\n"))) {
		if (w[0] == '"') break;
		add_keyword_rule(group, w);
	}
}

static void parse_syn_match(char *line) {
	char group[128] = {0};
	if (sscanf(line, "syn match %127s", group) != 1) return;
	char *q1 = strchr(line, '"');
	if (!q1) return;
	char *q2 = strchr(q1 + 1, '"');
	if (!q2) return;
	*q2 = '\0';
	char pat[128];
	snprintf(pat, sizeof(pat), "%s", q1 + 1);
	unescape_vim(pat);
	if (!contains_meta(pat)) {
		if (strstr(group, "Comment")) add_comment_prefix(pat);
		else add_keyword_rule(group, pat);
	}
}

static void parse_syn_region(char *line) {
	char group[128] = {0};
	if (sscanf(line, "syn region %127s", group) != 1) return;
	char *s = strstr(line, "start=");
	char *e = strstr(line, "end=");
	if (!s || !e) return;
	char *s1 = strchr(s, '"'); if (!s1) return;
	char *s2 = strchr(s1 + 1, '"'); if (!s2) return;
	char *e1 = strchr(e, '"'); if (!e1) return;
	char *e2 = strchr(e1 + 1, '"'); if (!e2) return;
	*s2 = '\0'; *e2 = '\0';
	add_region_rule(group, s1 + 1, e1 + 1);
}

void syntax_set_file(const char *path) {
	char ft[64];
	map_filetype(ft, sizeof(ft), path);
	if (!ft[0]) { clear_rules(); return; }
	FILE *f = NULL;
	char loaded[512] = {0};
	if (!try_open_syntax(&f, loaded, sizeof(loaded), ft)) { clear_rules(); return; }
	if (g_loaded && strcmp(g_loaded_path, loaded) == 0) { fclose(f); return; }

	clear_rules();
	char line[4096];
	while (fgets(line, sizeof(line), f)) {
		char *p = line;
		while (*p && isspace((unsigned char)*p)) p++;
		if (*p == '\0' || *p == '"') continue;
		if (strncmp(p, "syn keyword", 11) == 0) {
			char tmp[4096]; snprintf(tmp, sizeof(tmp), "%s", p); parse_syn_keyword(tmp);
		} else if (strncmp(p, "syn match", 9) == 0) {
			char tmp[4096]; snprintf(tmp, sizeof(tmp), "%s", p); parse_syn_match(tmp);
		} else if (strncmp(p, "syn region", 10) == 0) {
			char tmp[4096]; snprintf(tmp, sizeof(tmp), "%s", p); parse_syn_region(tmp);
		}
	}
	fclose(f);
	g_loaded = true;
	snprintf(g_loaded_path, sizeof(g_loaded_path), "%s", loaded);

	if (strcmp(ft, "c") == 0 || strcmp(ft, "cpp") == 0 || strcmp(ft, "java") == 0 || strcmp(ft, "javascript") == 0 || strcmp(ft, "typescript") == 0 || strcmp(ft, "go") == 0 || strcmp(ft, "rust") == 0) {
		add_comment_prefix("//");
	}
	if (strcmp(ft, "sh") == 0 || strcmp(ft, "python") == 0 || strcmp(ft, "yaml") == 0 || strcmp(ft, "conf") == 0) {
		add_comment_prefix("#");
	}
}

void syntax_begin_viewport(void) {
	g_active_region = -1;
}

void syntax_prime_viewport_state(const char *buf, size_t len) {
	g_active_region = -1;
	if (!g_loaded || g_region_count == 0 || !buf || len == 0) return;
	for (size_t i = 0; i < len; i++) {
		if (g_active_region >= 0) {
			RegionRule *rr = &g_regions[g_active_region];
			size_t endlen = strlen(rr->end);
			if (endlen && i + endlen <= len && strncmp(buf + i, rr->end, endlen) == 0) {
				i += endlen - 1;
				g_active_region = -1;
			}
			continue;
		}
		for (size_t r = 0; r < g_region_count; r++) {
			RegionRule *rr = &g_regions[r];
			size_t stlen = strlen(rr->start);
			if (stlen && i + stlen <= len && strncmp(buf + i, rr->start, stlen) == 0) {
				g_active_region = (int)r;
				i += stlen - 1;
				break;
			}
		}
	}
}

static const char *keyword_color(const char *s, size_t n) {
	for (size_t i = 0; i < g_kw_count; i++) {
		if (!g_kw[i].word) continue;
		if (strlen(g_kw[i].word) == n && strncmp(g_kw[i].word, s, n) == 0) return g_kw[i].color;
	}
	return NULL;
}

static bool starts_with_comment(const char *s, size_t len, size_t *toklen) {
	for (size_t i = 0; i < g_comment_count; i++) {
		size_t n = strlen(g_comment_prefix[i]);
		if (n && len >= n && strncmp(s, g_comment_prefix[i], n) == 0) {
			*toklen = n;
			return true;
		}
	}
	return false;
}

void syntax_render_line(const char *s, size_t len, int max_cols) {
	int col = 0;
	size_t i = 0;
	while (i < len && col < max_cols) {
		if (g_active_region >= 0) {
			RegionRule *rr = &g_regions[g_active_region];
			out(rr->color);
			size_t endlen = strlen(rr->end);
			if (endlen && i + endlen <= len && strncmp(s + i, rr->end, endlen) == 0) {
				for (size_t k = 0; k < endlen && col < max_cols; k++, col++) write(STDOUT_FILENO, &s[i++], 1);
				g_active_region = -1;
				out("\x1b[39m");
				continue;
			}
			write(STDOUT_FILENO, &s[i++], 1);
			col++;
			continue;
		}

		for (size_t r = 0; r < g_region_count; r++) {
			RegionRule *rr = &g_regions[r];
			size_t stlen = strlen(rr->start);
			if (stlen && i + stlen <= len && strncmp(s + i, rr->start, stlen) == 0) {
				g_active_region = (int)r;
				break;
			}
		}
		if (g_active_region >= 0) continue;

		size_t cmt_len = 0;
		if (starts_with_comment(s + i, len - i, &cmt_len)) {
			out("\x1b[90m");
			while (i < len && col < max_cols) { write(STDOUT_FILENO, &s[i++], 1); col++; }
			out("\x1b[39m");
			break;
		}

		if (isdigit((unsigned char)s[i])) {
			out("\x1b[35m");
			while (i < len && (isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '.') && col < max_cols) {
				write(STDOUT_FILENO, &s[i++], 1); col++;
			}
			out("\x1b[39m");
			continue;
		}

		if (isalpha((unsigned char)s[i]) || s[i] == '_') {
			size_t j = i;
			while (j < len && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
			const char *c = keyword_color(s + i, j - i);
			if (c) out(c);
			for (; i < j && col < max_cols; i++, col++) write(STDOUT_FILENO, &s[i], 1);
			if (c) out("\x1b[39m");
			continue;
		}

		char ch = s[i++];
		if (ch == '\t') {
			int spaces = 4 - (col % 4);
			while (spaces-- > 0 && col < max_cols) { write(STDOUT_FILENO, " ", 1); col++; }
		} else {
			write(STDOUT_FILENO, &ch, 1);
			col++;
		}
	}
	out("\x1b[39m");
}
