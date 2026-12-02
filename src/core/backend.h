#ifndef VS_BACKEND_H
#define VS_BACKEND_H

#include <stdint.h>
#include <stdio.h>

/* Return non-zero from a progress callback to cancel the transfer. */
typedef int (*vs_progress_cb)(void *ud, int64_t done, int64_t total);

typedef struct {
    char name[256]; /* single path segment, already URL-decoded */
    int64_t size;
    int is_dir;
} vs_entry;

/* Abstract cloud storage. Paths are always relative to the backend root,
 * use '/' and never start with '/'. Implementations: WebDAV (libcurl),
 * SMB (libsmb2) and a directory-backed mock used by the PC tests. */
typedef struct vs_backend {
    void *ctx;
    const char *name;

    /* List one directory. A missing directory is NOT an error: return 0
     * with *n == 0. Caller frees *out with free(). */
    int (*list)(void *ctx, const char *dir, vs_entry **out, int *n);
    int (*download)(void *ctx, const char *remote, FILE *dst, vs_progress_cb cb, void *ud);
    int (*upload)(void *ctx, const char *remote, FILE *src, int64_t size, vs_progress_cb cb,
                  void *ud);
    int (*remove)(void *ctx, const char *remote);
    int (*mkdirs)(void *ctx, const char *remote_dir);
    void (*close)(void *ctx);
} vs_backend;

#define VS_ERR_CANCELLED (-100)

#endif
