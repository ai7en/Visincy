#ifndef VS_GAMES_H
#define VS_GAMES_H

#include <stdint.h>

#include "backend.h"
#include "config.h"

typedef enum {
    VS_SYNCED = 0,    /* both sides, same size */
    VS_CLOUD_ONLY,    /* only in the cloud */
    VS_DEVICE_ONLY,   /* only on the device */
    VS_DIFFER         /* both sides, size differs */
} vs_status;

typedef struct {
    char rel[512]; /* path relative to the console folder */
    int64_t size;
} vs_file;

typedef struct {
    char rel[512];
    int64_t local_size;
    int64_t remote_size;
    vs_status status;
} vs_game;

#define VS_MAX_DEPTH 4
#define VS_MAX_FILES 20000

/* Scanning. Hidden entries (".xxx") are skipped. Results are sorted by rel. */
int vs_scan_local(const char *dir, vs_file **out, int *n);
int vs_scan_remote(vs_backend *b, const char *cloud_root, const char *console, vs_file **out,
                   int *n);

/* Cloud console folders (directories directly under cloud_root). */
int vs_list_remote_consoles(vs_backend *b, const char *cloud_root, char (**out)[64], int *n);
/* Local console folders under local_root. */
int vs_list_local_consoles(const char *local_root, char (**out)[64], int *n);

/* Merge two sorted file lists into a game list (case-sensitive compare). */
int vs_diff(const vs_file *local, int nl, const vs_file *remote, int nr, vs_game **out, int *n);

const char *vs_status_label(vs_status s);

#endif
