/* Small helpers used everywhere: allocation that never returns NULL, a
   growable byte buffer, and UTF-8. */
#ifndef NEOGUI_UTIL_H
#define NEOGUI_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

/* Out of memory is not recoverable here: these log and abort instead. */
void *xmalloc(size_t size);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t len);

typedef struct Buf {
    char *data;
    size_t len;
    size_t cap;
} Buf;

void buf_reserve(Buf *b, size_t extra);
void buf_append(Buf *b, const void *data, size_t len);
void buf_append_str(Buf *b, const char *s);
void buf_append_char(Buf *b, char c);
/* Makes data a NUL-terminated string without counting the NUL in len. */
const char *buf_cstr(Buf *b);
void buf_clear(Buf *b);
void buf_free(Buf *b);

/* Decodes one code point. Returns the bytes used (at least 1 when len > 0);
   invalid input gives U+FFFD and consumes one byte. */
size_t utf8_decode(const char *s, size_t len, uint32_t *cp);
/* Writes cp as UTF-8 and returns the byte count (1 to 4). */
size_t utf8_encode(uint32_t cp, char out[4]);

bool str_ieq(const char *a, const char *b);
bool str_starts_with(const char *s, const char *prefix);

#endif
