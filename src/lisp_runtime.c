/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "lisp_runtime.h"

#include "app.h"
#include "command.h"
#include "keymap.h"
#include "vix.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern FILE *popen(const char *command, const char *type);
extern int pclose(FILE *stream);

typedef enum {
	NIL,
	BOOL,
	INT,
	STR,
	SYM,
	FUNC,
	BUILTIN
} VType;

typedef struct Node Node;
typedef struct Value Value;
typedef struct Env Env;
typedef struct Runtime Runtime;

typedef Value *(*BuiltinFn)(Runtime *rt, Value **args, int argc);

struct Node {
	int is_list;
	int quoted;
	char *atom;
	Node **items;
	int len;
};

struct Value {
	VType type;
	int b;
	long i;
	char *s;
	char **params;
	int param_len;
	Node *body;
	Env *closure;
	BuiltinFn builtin;
};

typedef struct {
	char *name;
	Value *value;
} Binding;

struct Env {
	Binding *items;
	int len;
	int cap;
	Env *parent;
};

typedef struct {
	char *event;
	Value **fns;
	int len;
	int cap;
} HandlerList;

typedef struct {
	char *name;
	Value *value;
} Plugin;

struct Runtime {
	App *app;
	Env *global;
	HandlerList *handlers;
	int handlers_len;
	int handlers_cap;
	Plugin *plugins;
	int plugins_len;
	int plugins_cap;
};

static char *xstrdup(const char *s) {
	size_t n = strlen(s);
	char *p = malloc(n + 1);
	if (!p) return NULL;
	memcpy(p, s, n + 1);
	return p;
}

static Value *v_new(VType t) {
	Value *v = calloc(1, sizeof(*v));
	if (!v) return NULL;
	v->type = t;
	return v;
}

static Value *v_nil(void) { static Value n = { .type = NIL }; return &n; }
static Value *v_bool(int b) { Value *v = v_new(BOOL); if (v) v->b = b != 0; return v; }
static Value *v_int(long i) { Value *v = v_new(INT); if (v) v->i = i; return v; }
static Value *v_str(VType t, const char *s) { Value *v = v_new(t); if (v) v->s = xstrdup(s ? s : ""); return v; }
static Value *v_builtin(BuiltinFn fn) { Value *v = v_new(BUILTIN); if (v) v->builtin = fn; return v; }

static const char *value_to_cstr(Value *v, char *buf, size_t n) {
	if (!v) return "";
	if ((v->type == STR || v->type == SYM) && v->s) return v->s;
	if (v->type == INT) {
		snprintf(buf, n, "%ld", v->i);
		return buf;
	}
	if (v->type == BOOL) return v->b ? "true" : "false";
	if (v->type == NIL) return "nil";
	return "";
}

static int truthy(Value *v) {
	if (!v || v->type == NIL) return 0;
	if (v->type == BOOL) return v->b;
	return 1;
}

static Env *env_new(Env *parent) {
	Env *e = calloc(1, sizeof(*e));
	if (!e) return NULL;
	e->parent = parent;
	return e;
}

static int env_set(Env *e, const char *name, Value *v) {
	for (int i = 0; i < e->len; i++) {
		if (strcmp(e->items[i].name, name) == 0) {
			e->items[i].value = v;
			return 1;
		}
	}
	if (e->len == e->cap) {
		int cap = e->cap ? e->cap * 2 : 16;
		Binding *p = realloc(e->items, (size_t)cap * sizeof(*p));
		if (!p) return 0;
		e->items = p;
		e->cap = cap;
	}
	e->items[e->len].name = xstrdup(name);
	e->items[e->len].value = v;
	e->len++;
	return 1;
}

static Value *env_get(Env *e, const char *name) {
	for (Env *cur = e; cur; cur = cur->parent) {
		for (int i = 0; i < cur->len; i++) {
			if (strcmp(cur->items[i].name, name) == 0) return cur->items[i].value;
		}
	}
	return v_nil();
}

static void skip_ws(const char *s, size_t *i) {
	while (s[*i]) {
		if (isspace((unsigned char)s[*i])) { (*i)++; continue; }
		if (s[*i] == ';') { while (s[*i] && s[*i] != '\n') (*i)++; continue; }
		break;
	}
}

static Node *parse_node(const char *s, size_t *i);

static Node *node_new(int is_list) {
	Node *n = calloc(1, sizeof(*n));
	if (!n) return NULL;
	n->is_list = is_list;
	return n;
}

static int node_push(Node *list, Node *item) {
	if (list->len % 8 == 0) {
		int cap = list->len + 8;
		Node **p = realloc(list->items, (size_t)cap * sizeof(*p));
		if (!p) return 0;
		list->items = p;
	}
	list->items[list->len++] = item;
	return 1;
}

static Node *parse_atom(const char *s, size_t *i) {
	if (s[*i] == '"') {
		(*i)++;
		size_t start = *i;
		size_t out = 0;
		char *buf = malloc(strlen(s + start) + 1);
		if (!buf) return NULL;
		while (s[*i] && s[*i] != '"') {
			if (s[*i] == '\\' && s[*i + 1]) {
				(*i)++;
				char c = s[*i];
				buf[out++] = (c == 'n') ? '\n' : c;
			} else {
				buf[out++] = s[*i];
			}
			(*i)++;
		}
		if (s[*i] == '"') (*i)++;
		buf[out] = '\0';
		Node *n = node_new(0);
		if (!n) { free(buf); return NULL; }
		n->quoted = 1;
		n->atom = buf;
		return n;
	}
	size_t start = *i;
	while (s[*i] && !isspace((unsigned char)s[*i]) && s[*i] != '(' && s[*i] != ')') (*i)++;
	size_t nlen = *i - start;
	char *tok = malloc(nlen + 1);
	if (!tok) return NULL;
	memcpy(tok, s + start, nlen);
	tok[nlen] = '\0';
	Node *n = node_new(0);
	if (!n) { free(tok); return NULL; }
	n->atom = tok;
	return n;
}

static Node *parse_node(const char *s, size_t *i) {
	skip_ws(s, i);
	if (!s[*i]) return NULL;
	if (s[*i] == '(') {
		(*i)++;
		Node *list = node_new(1);
		if (!list) return NULL;
		for (;;) {
			skip_ws(s, i);
			if (!s[*i]) break;
			if (s[*i] == ')') { (*i)++; break; }
			Node *it = parse_node(s, i);
			if (!it || !node_push(list, it)) return list;
		}
		return list;
	}
	if (s[*i] == ')') { (*i)++; return NULL; }
	return parse_atom(s, i);
}

static Node *node_clone(const Node *n) {
	if (!n) return NULL;
	Node *c = node_new(n->is_list);
	if (!c) return NULL;
	if (!n->is_list) {
		c->atom = xstrdup(n->atom ? n->atom : "");
		c->quoted = n->quoted;
		return c;
	}
	for (int i = 0; i < n->len; i++) {
		Node *cc = node_clone(n->items[i]);
		if (!cc || !node_push(c, cc)) return c;
	}
	return c;
}

static int is_int_str(const char *s) {
	if (!s || !*s) return 0;
	if (*s == '-' || *s == '+') s++;
	if (!*s) return 0;
	for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
	return 1;
}

static Value *eval(Runtime *rt, Env *env, Node *n);

static Value *call(Runtime *rt, Value *fn, Value **args, int argc) {
	if (!fn) return v_nil();
	if (fn->type == BUILTIN) return fn->builtin(rt, args, argc);
	if (fn->type != FUNC) return v_nil();
	Env *local = env_new(fn->closure ? fn->closure : rt->global);
	if (!local) return v_nil();
	for (int i = 0; i < fn->param_len && i < argc; i++) env_set(local, fn->params[i], args[i]);
	Value *out = v_nil();
	for (Node *it = fn->body; it && it->is_list && it->len; ) {
		for (int i = 0; i < it->len; i++) out = eval(rt, local, it->items[i]);
		break;
	}
	return out;
}

static Value *eval_list(Runtime *rt, Env *env, Node *n) {
	if (!n || n->len == 0) return v_nil();
	Node *head = n->items[0];
	if (!head || head->is_list || !head->atom) return v_nil();
	const char *sym = head->atom;

	if (strcmp(sym, "def") == 0 && n->len >= 3 && !n->items[1]->is_list) {
		Value *v = eval(rt, env, n->items[2]);
		env_set(rt->global, n->items[1]->atom, v);
		return v;
	}
	if (strcmp(sym, "fn") == 0 && n->len >= 3 && n->items[1]->is_list) {
		Value *f = v_new(FUNC);
		if (!f) return v_nil();
		f->param_len = n->items[1]->len;
		f->params = calloc((size_t)f->param_len, sizeof(char*));
		for (int i = 0; i < f->param_len; i++) f->params[i] = xstrdup(n->items[1]->items[i]->atom);
		Node *body = node_new(1);
		for (int i = 2; i < n->len; i++) node_push(body, node_clone(n->items[i]));
		f->body = body;
		f->closure = env;
		return f;
	}
	if (strcmp(sym, "do") == 0) {
		Value *out = v_nil();
		for (int i = 1; i < n->len; i++) out = eval(rt, env, n->items[i]);
		return out;
	}
	if (strcmp(sym, "if") == 0 && n->len >= 3) {
		Value *cond = eval(rt, env, n->items[1]);
		if (truthy(cond)) return eval(rt, env, n->items[2]);
		if (n->len >= 4) return eval(rt, env, n->items[3]);
		return v_nil();
	}

	Value *fn = eval(rt, env, head);
	int argc = n->len - 1;
	Value **args = argc ? calloc((size_t)argc, sizeof(Value*)) : NULL;
	for (int i = 0; i < argc; i++) args[i] = eval(rt, env, n->items[i + 1]);
	Value *out = call(rt, fn, args, argc);
	free(args);
	return out;
}

static Value *eval(Runtime *rt, Env *env, Node *n) {
	if (!n) return v_nil();
	if (n->is_list) return eval_list(rt, env, n);
	if (!n->atom) return v_nil();
	if (n->quoted) return v_str(STR, n->atom);
	if (strcmp(n->atom, "nil") == 0) return v_nil();
	if (strcmp(n->atom, "true") == 0) return v_bool(1);
	if (strcmp(n->atom, "false") == 0) return v_bool(0);
	if (is_int_str(n->atom)) return v_int(strtol(n->atom, NULL, 10));
	if (strchr(n->atom, ' ') || strchr(n->atom, '\n')) return v_str(STR, n->atom);
	return env_get(env, n->atom);
}

static HandlerList *handlers_get(Runtime *rt, const char *event, int create) {
	for (int i = 0; i < rt->handlers_len; i++) {
		if (strcmp(rt->handlers[i].event, event) == 0) return &rt->handlers[i];
	}
	if (!create) return NULL;
	if (rt->handlers_len == rt->handlers_cap) {
		int cap = rt->handlers_cap ? rt->handlers_cap * 2 : 8;
		HandlerList *p = realloc(rt->handlers, (size_t)cap * sizeof(*p));
		if (!p) return NULL;
		rt->handlers = p;
		rt->handlers_cap = cap;
	}
	HandlerList *h = &rt->handlers[rt->handlers_len++];
	memset(h, 0, sizeof(*h));
	h->event = xstrdup(event);
	return h;
}

static void handlers_add(Runtime *rt, const char *event, Value *fn) {
	HandlerList *h = handlers_get(rt, event, 1);
	if (!h) return;
	if (h->len == h->cap) {
		int cap = h->cap ? h->cap * 2 : 4;
		Value **p = realloc(h->fns, (size_t)cap * sizeof(*p));
		if (!p) return;
		h->fns = p;
		h->cap = cap;
	}
	h->fns[h->len++] = fn;
}

static Plugin *plugin_get(Runtime *rt, const char *name, int create) {
	for (int i = 0; i < rt->plugins_len; i++) {
		if (strcmp(rt->plugins[i].name, name) == 0) return &rt->plugins[i];
	}
	if (!create) return NULL;
	if (rt->plugins_len == rt->plugins_cap) {
		int cap = rt->plugins_cap ? rt->plugins_cap * 2 : 8;
		Plugin *p = realloc(rt->plugins, (size_t)cap * sizeof(*p));
		if (!p) return NULL;
		rt->plugins = p;
		rt->plugins_cap = cap;
	}
	Plugin *pl = &rt->plugins[rt->plugins_len++];
	pl->name = xstrdup(name);
	pl->value = v_nil();
	return pl;
}

static int eval_file(Runtime *rt, const char *path);

static Value *b_editor_message(Runtime *rt, Value **args, int argc) {
	if (argc > 0) {
		char tmp[64];
		snprintf(rt->app->status, sizeof(rt->app->status), "%s", value_to_cstr(args[0], tmp, sizeof(tmp)));
	}
	return v_nil();
}

static Value *b_editor_command(Runtime *rt, Value **args, int argc) {
	if (argc < 1) return v_bool(0);
	char tmp_name[64];
	char tmp_argv[64];
	const char *name = value_to_cstr(args[0], tmp_name, sizeof(tmp_name));
	const char *argv = (argc >= 2) ? value_to_cstr(args[1], tmp_argv, sizeof(tmp_argv)) : "";
	const Command *cmd = commands_find(name);
	if (!cmd) return v_bool(0);
	return v_bool(cmd->fn(rt->app, argv));
}

static Value *b_editor_set_git_status(Runtime *rt, Value **args, int argc) {
	const char *s = (argc > 0 && args[0] && args[0]->s) ? args[0]->s : "";
	snprintf(rt->app->git_status, sizeof(rt->app->git_status), "%s", s);
	return v_nil();
}

static Value *b_keymap_set(Runtime *rt, Value **args, int argc) {
	(void)rt;
	if (argc < 3) return v_bool(0);
	char tmp_mode[32], tmp_key[16], tmp_cmd[128];
	const char *m = value_to_cstr(args[0], tmp_mode, sizeof(tmp_mode));
	const char *k = value_to_cstr(args[1], tmp_key, sizeof(tmp_key));
	const char *cmd = value_to_cstr(args[2], tmp_cmd, sizeof(tmp_cmd));
	if (!k[0] || !cmd[0]) return v_bool(0);
	Mode mode = MODE_NORMAL;
	if (strcmp(m, "insert") == 0) mode = MODE_INSERT;
	else if (strcmp(m, "visual") == 0) mode = MODE_VISUAL;
	char *cmd_copy = xstrdup(cmd);
	if (!cmd_copy) return v_bool(0);
	return v_bool(keymap_register((KeyBinding){ mode, k[0], cmd_copy }));
}

static Value *b_editor_set_option(Runtime *rt, Value **args, int argc) {
	if (argc < 2) return v_bool(0);
	char tmp_name[64];
	const char *name = value_to_cstr(args[0], tmp_name, sizeof(tmp_name));
	bool val = truthy(args[1]);
	if (strcmp(name, "number") == 0 || strcmp(name, "line-numbers") == 0) {
		rt->app->show_line_numbers = val;
		return v_bool(1);
	}
	if (strcmp(name, "relativenumber") == 0 || strcmp(name, "relative-line-numbers") == 0) {
		rt->app->relative_line_numbers = val;
		return v_bool(1);
	}
	return v_bool(0);
}

static Value *b_editor_get_option(Runtime *rt, Value **args, int argc) {
	if (argc < 1) return v_nil();
	char tmp_name[64];
	const char *name = value_to_cstr(args[0], tmp_name, sizeof(tmp_name));
	if (strcmp(name, "number") == 0 || strcmp(name, "line-numbers") == 0)
		return v_bool(rt->app->show_line_numbers);
	if (strcmp(name, "relativenumber") == 0 || strcmp(name, "relative-line-numbers") == 0)
		return v_bool(rt->app->relative_line_numbers);
	return v_nil();
}

static Value *b_events_subscribe(Runtime *rt, Value **args, int argc) {
	if (argc < 2 || !args[0] || !args[0]->s || !args[1]) return v_nil();
	handlers_add(rt, args[0]->s, args[1]);
	return v_nil();
}

static Value *b_events_emit(Runtime *rt, Value **args, int argc) {
	const char *event = (argc > 0 && args[0] && args[0]->s) ? args[0]->s : NULL;
	const char *arg = (argc > 1 && args[1] && args[1]->s) ? args[1]->s : NULL;
	lisp_runtime_emit(rt->app, event, arg);
	return v_nil();
}

static Value *b_plugin_register(Runtime *rt, Value **args, int argc) {
	if (argc < 2 || !args[0] || !args[0]->s) return v_nil();
	Plugin *p = plugin_get(rt, args[0]->s, 1);
	if (!p) return v_nil();
	p->value = args[1];
	return args[1];
}

static Value *b_plugin_get(Runtime *rt, Value **args, int argc) {
	if (argc < 1 || !args[0] || !args[0]->s) return v_nil();
	Plugin *p = plugin_get(rt, args[0]->s, 0);
	return p ? p->value : v_nil();
}

static Value *b_plugin_count(Runtime *rt, Value **args, int argc) {
	(void)args; (void)argc;
	return v_int(rt->plugins_len);
}

static Value *b_plugin_register_hook(Runtime *rt, Value **args, int argc) {
	if (argc < 2 || !args[0] || !args[0]->s || !args[1]) return v_nil();
	const char *event = NULL;
	if (strcmp(args[0]->s, "on_open") == 0) event = "PLUGIN_ON_OPEN";
	else if (strcmp(args[0]->s, "on_write_pre") == 0) event = "PLUGIN_ON_WRITE_PRE";
	else if (strcmp(args[0]->s, "on_write_post") == 0) event = "PLUGIN_ON_WRITE_POST";
	else if (strcmp(args[0]->s, "on_key") == 0) event = "PLUGIN_ON_KEY";
	if (!event) return v_nil();
	handlers_add(rt, event, args[1]);
	return v_nil();
}

static Value *b_plugin_load(Runtime *rt, Value **args, int argc) {
	if (argc < 1 || !args[0]) return v_bool(0);
	char tmp[128];
	const char *path = value_to_cstr(args[0], tmp, sizeof(tmp));
	return v_bool(eval_file(rt, path));
}

static Value *b_string_concat(Runtime *rt, Value **args, int argc) {
	(void)rt;
	size_t total = 1;
	for (int i = 0; i < argc; i++) {
		char tmp[64];
		total += strlen(value_to_cstr(args[i], tmp, sizeof(tmp)));
	}
	char *out = malloc(total);
	if (!out) return v_str(STR, "");
	out[0] = '\0';
	for (int i = 0; i < argc; i++) {
		char tmp[64];
		const char *part = value_to_cstr(args[i], tmp, sizeof(tmp));
		strncat(out, part, total - strlen(out) - 1);
	}
	Value *v = v_str(STR, out);
	free(out);
	return v ? v : v_nil();
}

static Value *b_string_contains(Runtime *rt, Value **args, int argc) {
	(void)rt;
	if (argc < 2) return v_bool(0);
	char a[64], b[64];
	const char *hay = value_to_cstr(args[0], a, sizeof(a));
	const char *needle = value_to_cstr(args[1], b, sizeof(b));
	return v_bool(strstr(hay, needle) != NULL);
}

static Value *b_print(Runtime *rt, Value **args, int argc) {
	(void)rt;
	char buf[1024];
	size_t pos = 0;
	for (int i = 0; i < argc && pos + 1 < sizeof(buf); i++) {
		char tmp[64];
		const char *part = value_to_cstr(args[i], tmp, sizeof(tmp));
		size_t n = strlen(part);
		if (pos + n >= sizeof(buf)) n = sizeof(buf) - pos - 1;
		memcpy(buf + pos, part, n);
		pos += n;
	}
	buf[pos] = '\0';
	write(STDERR_FILENO, buf, pos);
	write(STDERR_FILENO, "\n", 1);
	return v_nil();
}

static Value *b_shell(Runtime *rt, Value **args, int argc) {
	(void)rt;
	if (argc < 1) return v_nil();
	char cmd_buf[512];
	const char *cmd = value_to_cstr(args[0], cmd_buf, sizeof(cmd_buf));
	FILE *p = popen(cmd, "r");
	if (!p) return v_nil();
	char out[2048];
	size_t n = fread(out, 1, sizeof(out) - 1, p);
	out[n] = '\0';
	int rc = pclose(p);
	if (rc == -1 && errno) return v_nil();
	while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = '\0';
	return v_str(STR, out);
}

static Value *b_editor_buffer_path(Runtime *rt, Value **args, int argc) {
	(void)args; (void)argc;
	return v_str(STR, rt->app->buf.path[0] ? rt->app->buf.path : "");
}

static void dirname_of(const char *path, char *out, size_t out_sz) {
	if (!path || !path[0]) {
		snprintf(out, out_sz, ".");
		return;
	}
	snprintf(out, out_sz, "%s", path);
	char *slash = strrchr(out, '/');
	if (!slash) {
		snprintf(out, out_sz, ".");
		return;
	}
	if (slash == out) {
		slash[1] = '\0';
		return;
	}
	*slash = '\0';
}

static void shell_quote_single(const char *in, char *out, size_t out_sz) {
	size_t w = 0;
	if (out_sz == 0) return;
	out[w++] = '\'';
	for (size_t i = 0; in && in[i] && w + 5 < out_sz; i++) {
		if (in[i] == '\'') {
			out[w++] = '\'';
			out[w++] = '\\';
			out[w++] = '\'';
			out[w++] = '\'';
		} else {
			out[w++] = in[i];
		}
	}
	if (w + 1 < out_sz) out[w++] = '\'';
	out[w] = '\0';
}

static int run_line(const char *cmd, char *out, size_t out_sz) {
	FILE *p = popen(cmd, "r");
	if (!p) return 0;
	if (!fgets(out, (int)out_sz, p)) {
		pclose(p);
		return 0;
	}
	pclose(p);
	size_t n = strlen(out);
	while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = '\0';
	return 1;
}

static Value *b_git_status(Runtime *rt, Value **args, int argc) {
	char dir[512], qdir[1024], cmd[1400];
	char inside[16], branch[128], dirty[16];
	const char *in = NULL;
	if (argc > 0 && args[0]) {
		char tmp[64];
		in = value_to_cstr(args[0], tmp, sizeof(tmp));
	}
	if (!in || !in[0]) in = rt->app->buf.path;
	if (!in || !in[0]) return v_str(STR, "");

	dirname_of(in, dir, sizeof(dir));
	shell_quote_single(dir, qdir, sizeof(qdir));
	snprintf(cmd, sizeof(cmd), "git -C %s rev-parse --is-inside-work-tree 2>/dev/null", qdir);
	if (!run_line(cmd, inside, sizeof(inside)) || strcmp(inside, "true") != 0)
		return v_str(STR, "");
	snprintf(cmd, sizeof(cmd), "git -C %s rev-parse --abbrev-ref HEAD 2>/dev/null", qdir);
	if (!run_line(cmd, branch, sizeof(branch)) || !branch[0]) snprintf(branch, sizeof(branch), "detached");
	snprintf(cmd, sizeof(cmd), "git -C %s status --porcelain 2>/dev/null | head -n 1", qdir);
	if (!run_line(cmd, dirty, sizeof(dirty))) dirty[0] = '\0';

	char status[160];
	snprintf(status, sizeof(status), "git:%.100s %s", branch, dirty[0] ? "[dirty]" : "[clean]");
	return v_str(STR, status);
}

static int eval_file(Runtime *rt, const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n < 0) { fclose(f); return 0; }
	char *src = malloc((size_t)n + 1);
	if (!src) { fclose(f); return 0; }
	if (fread(src, 1, (size_t)n, f) != (size_t)n) { free(src); fclose(f); return 0; }
	src[n] = '\0';
	fclose(f);

	size_t last = 0;
	int line = 1;
	size_t i = 0;
	for (;;) {
		skip_ws(src, &i);
		if (!src[i]) break;
		last = i;
		Node *form = parse_node(src, &i);
		if (!form) {
			while (last < i && src[last] && src[last] != '\n') last++;
			size_t col = 1; line = 1;
			for (size_t c = 0; c < last; c++) if (src[c] == '\n') { line++; col = 1; } else col++;
			char err[256];
			snprintf(err, sizeof(err), "lisp parse error at %s:%d:%zu", path, line, col);
			app_set_status_for(rt->app, 10, "%s", err);
			break;
		}
		eval(rt, rt->global, form);
	}
	free(src);
	return 1;
}

static Value *b_plugin_autoload(Runtime *rt, Value **args, int argc) {
	const char *dir = (argc > 0 && args[0] && args[0]->s) ? args[0]->s : "lisp/plugins";
	DIR *d = opendir(dir);
	if (!d) return v_bool(0);
	struct dirent *de;
	int loaded = 0;
	while ((de = readdir(d)) != NULL) {
		size_t n = strlen(de->d_name);
		if (n < 6) continue;
		if (strcmp(de->d_name + n - 5, ".lisp") != 0) continue;
		char path[1024];
		snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
		if (eval_file(rt, path)) loaded++;
	}
	closedir(d);
	return v_int(loaded);
}

static Value *b_eq(Runtime *rt, Value **args, int argc) {
	(void)rt;
	if (argc < 2) return v_bool(0);
	if (args[0]->type != args[1]->type) return v_bool(0);
	if (args[0]->type == INT) return v_bool(args[0]->i == args[1]->i);
	if (args[0]->type == BOOL) return v_bool(args[0]->b == args[1]->b);
	if ((args[0]->type == STR || args[0]->type == SYM) && args[0]->s && args[1]->s) return v_bool(strcmp(args[0]->s, args[1]->s) == 0);
	return v_bool(args[0] == args[1]);
}

static Value *b_vix_version(Runtime *rt, Value **args, int argc) {
	(void)rt; (void)args; (void)argc;
	return v_str(STR, "0.1.0");
}

static Value *b_add(Runtime *rt, Value **args, int argc) {
	(void)rt; long sum = 0;
	for (int i = 0; i < argc; i++) sum += args[i]->type == INT ? args[i]->i : 0;
	return v_int(sum);
}
static Value *b_sub(Runtime *rt, Value **args, int argc) {
	(void)rt;
	if (argc == 0) return v_int(0);
	long r = args[0]->type == INT ? args[0]->i : 0;
	for (int i = 1; i < argc; i++) r -= args[i]->type == INT ? args[i]->i : 0;
	return v_int(r);
}
static Value *b_lt(Runtime *rt, Value **args, int argc) {
	(void)rt;
	if (argc < 2) return v_bool(0);
	long a = args[0]->type == INT ? args[0]->i : 0;
	long b = args[1]->type == INT ? args[1]->i : 0;
	return v_bool(a < b);
}
static Value *b_gt(Runtime *rt, Value **args, int argc) {
	(void)rt;
	if (argc < 2) return v_bool(0);
	long a = args[0]->type == INT ? args[0]->i : 0;
	long b = args[1]->type == INT ? args[1]->i : 0;
	return v_bool(a > b);
}

static void bind_builtins(Runtime *rt) {
	env_set(rt->global, "editor-message", v_builtin(b_editor_message));
	env_set(rt->global, "editor-command", v_builtin(b_editor_command));
	env_set(rt->global, "editor-set-git-status", v_builtin(b_editor_set_git_status));
	env_set(rt->global, "editor-set-option", v_builtin(b_editor_set_option));
	env_set(rt->global, "editor-get-option", v_builtin(b_editor_get_option));
	env_set(rt->global, "keymap-set", v_builtin(b_keymap_set));
	env_set(rt->global, "events-subscribe", v_builtin(b_events_subscribe));
	env_set(rt->global, "events-emit", v_builtin(b_events_emit));
	env_set(rt->global, "plugin-register", v_builtin(b_plugin_register));
	env_set(rt->global, "plugin-get", v_builtin(b_plugin_get));
	env_set(rt->global, "plugin-count", v_builtin(b_plugin_count));
	env_set(rt->global, "plugin-register-hook", v_builtin(b_plugin_register_hook));
	env_set(rt->global, "plugin-load", v_builtin(b_plugin_load));
	env_set(rt->global, "plugin-autoload", v_builtin(b_plugin_autoload));
	env_set(rt->global, "+", v_builtin(b_add));
	env_set(rt->global, "-", v_builtin(b_sub));
	env_set(rt->global, "<", v_builtin(b_lt));
	env_set(rt->global, ">", v_builtin(b_gt));
	env_set(rt->global, "=", v_builtin(b_eq));
	env_set(rt->global, "vix-version", v_builtin(b_vix_version));
	env_set(rt->global, "str", v_builtin(b_string_concat));
	env_set(rt->global, "str-contains", v_builtin(b_string_contains));
	env_set(rt->global, "print", v_builtin(b_print));
	env_set(rt->global, "write", v_builtin(b_print));
	env_set(rt->global, "shell", v_builtin(b_shell));
	env_set(rt->global, "editor-buffer-path", v_builtin(b_editor_buffer_path));
	env_set(rt->global, "git-status", v_builtin(b_git_status));
}

static void load_if_exists(Runtime *rt, const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return;
	fclose(f);
	if (!eval_file(rt, path)) snprintf(rt->app->status, sizeof(rt->app->status), "lisp init error: %s", path);
}

bool lisp_runtime_init(App *app) {
	Runtime *rt = calloc(1, sizeof(*rt));
	if (!rt) return false;
	rt->app = app;
	rt->global = env_new(NULL);
	if (!rt->global) { free(rt); return false; }
	bind_builtins(rt);
	app->runtime = rt;

	load_if_exists(rt, "./lisp/init.lisp");
	const char *home = getenv("HOME");
	if (home) {
		char p[1024];
		snprintf(p, sizeof(p), "%s/.config/vix/init.lisp", home);
		load_if_exists(rt, p);
	}
	const char *env = getenv("VIX_INIT");
	if (env && env[0]) load_if_exists(rt, env);
	lisp_runtime_emit(app, "INIT", NULL);
	return true;
}

void lisp_runtime_close(App *app) {
	if (!app || !app->runtime) return;
	lisp_runtime_emit(app, "QUIT", NULL);
	Runtime *rt = app->runtime;
	free(rt);
	app->runtime = NULL;
}

void lisp_runtime_emit(App *app, const char *event, const char *arg1) {
	if (!app || !app->runtime || !event) return;
	Runtime *rt = app->runtime;
	HandlerList *h = handlers_get(rt, event, 0);
	if (!h) return;
	Value *argv[2];
	argv[0] = v_str(STR, event);
	argv[1] = arg1 ? v_str(STR, arg1) : v_nil();
	for (int i = 0; i < h->len; i++)
		call(rt, h->fns[i], argv, 2);
}

bool lisp_runtime_on_key(App *app, int key) {
	if (!app || !app->runtime) return false;
	Runtime *rt = app->runtime;
	Value *fn = env_get(rt->global, "vix-on-key");
	if (!fn || fn->type == NIL) return false;
	Value *arg = v_int(key);
	Value *argv[1] = { arg };
	Value *out = call(rt, fn, argv, 1);
	return truthy(out);
}

void lisp_runtime_poll(App *app) { (void)app; }
