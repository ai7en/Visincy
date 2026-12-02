#ifndef VS_UTIL_H
#define VS_UTIL_H

#include <stddef.h>
#include <stdint.h>

/* Join a and b with exactly one '/' between them. */
void vs_join(char *out, size_t n, const char *a, const char *b);

/* Returns 1 if `rel` is a safe relative path: non-empty, not absolute,
 * no "..", no backslash, no drive prefix ("ux0:"), no empty/"." segments.
 * Every name received from the network MUST pass this before it is
 * joined to a local path (path traversal protection). */
int vs_path_safe(const char *rel);

/* mkdir -p. Returns 0 on success (directory exists afterwards). */
int vs_mkdirs(const char *path);

/* mkdir -p for the parent directory of a file path. */
int vs_mkdirs_parent(const char *file_path);

/* Trim trailing '/' (but keep a lone "/"). */
void vs_strip_trailing_slash(char *s);

/* Human readable size: "1.4 GB". */
void vs_fmt_size(int64_t bytes, char *out, size_t n);

#endif
