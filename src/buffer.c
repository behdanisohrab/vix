/*
 * vix - Vi eXtended
 * Copyright (c) 2026 Sohrab Behdani
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "buffer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_cont(unsigned char c) {
	return (c & 0xc0u) == 0x80u;
}

static size_t utf8_char_len(unsigned char lead) {
	if ((lead & 0x80u) == 0x00u) return 1;
	if ((lead & 0xe0u) == 0xc0u) return 2;
	if ((lead & 0xf0u) == 0xe0u) return 3;
	if ((lead & 0xf8u) == 0xf0u) return 4;
	return 1;
}

static bool reserve(Buffer *b, size_t need) {
	if (need <= b->cap) return true;
	size_t cap = b->cap ? b->cap : 1024;
	while (cap < need) cap *= 2;
	char *p = realloc(b->data, cap);
	if (!p) return false;
	b->data = p;
	b->cap = cap;
	return true;
}

bool buffer_init(Buffer *b) {
	memset(b, 0, sizeof(*b));
	b->kind = BUFFER_NORMAL;
	return reserve(b, 1);
}

void buffer_free(Buffer *b) {
	free(b->data);
	memset(b, 0, sizeof(*b));
}

bool buffer_load(Buffer *b, const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		return false;
	}
	long n = ftell(f);
	if (n < 0) {
		fclose(f);
		return false;
	}
	rewind(f);
	if (!reserve(b, (size_t)n + 1)) {
		fclose(f);
		return false;
	}
	size_t got = fread(b->data, 1, (size_t)n, f);
	fclose(f);
	if (got != (size_t)n) return false;
	b->len = got;
	b->data[b->len] = '\0';
	b->cursor = 0;
	b->modified = false;
	if (path != b->path) snprintf(b->path, sizeof(b->path), "%s", path);
	return true;
}

bool buffer_save(Buffer *b, const char *path) {
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	size_t wrote = fwrite(b->data, 1, b->len, f);
	fclose(f);
	if (wrote != b->len) return false;
	b->modified = false;
	if (path != b->path) snprintf(b->path, sizeof(b->path), "%s", path);
	return true;
}

bool buffer_insert(Buffer *b, const char *s, size_t n) {
	if (!reserve(b, b->len + n + 1)) return false;
	memmove(b->data + b->cursor + n, b->data + b->cursor, b->len - b->cursor);
	memcpy(b->data + b->cursor, s, n);
	b->cursor += n;
	b->len += n;
	b->data[b->len] = '\0';
	b->modified = true;
	return true;
}

bool buffer_delete(Buffer *b, size_t n) {
	if (b->cursor >= b->len) return false;
	if (b->cursor + n > b->len) n = b->len - b->cursor;
	memmove(b->data + b->cursor, b->data + b->cursor + n, b->len - (b->cursor + n));
	b->len -= n;
	b->data[b->len] = '\0';
	b->modified = true;
	return true;
}

void buffer_move_left(Buffer *b) {
	b->cursor = buffer_prev_char_start(b, b->cursor);
}

void buffer_move_right(Buffer *b) {
	b->cursor = buffer_next_char_start(b, b->cursor);
}

size_t buffer_prev_char_start(const Buffer *b, size_t pos) {
	if (pos == 0) return 0;
	if (pos > b->len) pos = b->len;
	size_t i = pos - 1;
	while (i > 0 && is_cont((unsigned char)b->data[i])) i--;
	return i;
}

size_t buffer_next_char_start(const Buffer *b, size_t pos) {
	if (pos >= b->len) return b->len;
	unsigned char lead = (unsigned char)b->data[pos];
	size_t n = utf8_char_len(lead);
	if (n == 1) return pos + 1;
	if (pos + n > b->len) return pos + 1;
	for (size_t i = 1; i < n; i++) {
		if (!is_cont((unsigned char)b->data[pos + i])) return pos + 1;
	}
	return pos + n;
}

bool buffer_replace(Buffer *b, const char *data, size_t len, size_t cursor) {
	if (!reserve(b, len + 1)) return false;
	if (len) memcpy(b->data, data, len);
	b->len = len;
	b->data[len] = '\0';
	b->cursor = cursor > len ? len : cursor;
	b->modified = true;
	return true;
}

char *buffer_slice(const Buffer *b, size_t start, size_t end, size_t *out_len) {
	if (start > b->len) start = b->len;
	if (end > b->len) end = b->len;
	if (end < start) end = start;
	size_t len = end - start;
	char *s = malloc(len + 1);
	if (!s) return NULL;
	if (len) memcpy(s, b->data + start, len);
	s[len] = '\0';
	if (out_len) *out_len = len;
	return s;
}
