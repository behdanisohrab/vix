/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef KATEB_BUFFER_H
#define KATEB_BUFFER_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
	BUFFER_NORMAL = 0,
	BUFFER_LAUNCHER,
	BUFFER_BROWSER,
	BUFFER_ABOUT,
	BUFFER_PREVIEW,
	BUFFER_LIST
} BufferKind;

typedef struct {
	char *data;
	size_t len;
	size_t cap;
	size_t cursor;
	bool modified;
	BufferKind kind;
	bool browser_show_hidden;
	char browser_root[512];
	char path[512];
} Buffer;

bool buffer_init(Buffer *b);
void buffer_free(Buffer *b);
bool buffer_load(Buffer *b, const char *path);
bool buffer_save(Buffer *b, const char *path);
bool buffer_insert(Buffer *b, const char *s, size_t n);
bool buffer_delete(Buffer *b, size_t n);
void buffer_move_left(Buffer *b);
void buffer_move_right(Buffer *b);
size_t buffer_prev_char_start(const Buffer *b, size_t pos);
size_t buffer_next_char_start(const Buffer *b, size_t pos);
bool buffer_replace(Buffer *b, const char *data, size_t len, size_t cursor);
char *buffer_slice(const Buffer *b, size_t start, size_t end, size_t *out_len);

#endif
