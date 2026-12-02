#include "games.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "vs_util.h"

typedef struct {
    vs_file *v;
    int n, cap;
} flist;

static int flist_add(flist *l, const char *rel, int64_t size)
{
    if (l->n >= VS_MAX_FILES)
        return 0; /* silently capped, protects RAM */
    if (l->n == l->cap) {
        int nc = l->cap ? l->cap * 2 : 256;
        vs_file *nv = realloc(l->v, (size_t)nc * sizeof *nv);
        if (!nv)
            return -1;
        l->v = nv;
        l->cap = nc;
    }
    snprintf(l->v[l->n].rel, sizeof l->v[l->n].rel, "%s", rel);
    l->v[l->n].size = size;
    l->n++;
    return 0;
}

static int cmp_file(const void *a, const void *b)
{
    return strcmp(((const vs_file *)a)->rel, ((const vs_file *)b)->rel);
}

/* ---- local ---- */

static void local_walk(const char *base, const char *rel, int depth, flist *l)
{
    char dirpath[1024];
    DIR *d;
    struct dirent *e;

    if (rel[0])
        vs_join(dirpath, sizeof dirpath, base, rel);
    else
        snprintf(dirpath, sizeof dirpath, "%s", base);
    d = opendir(dirpath);
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char childrel[512], full[1024];
        struct stat st;
        if (e->d_name[0] == '.')
            continue;
        if (rel[0])
            snprintf(childrel, sizeof childrel, "%s/%s", rel, e->d_name);
        else
            snprintf(childrel, sizeof childrel, "%s", e->d_name);
        vs_join(full, sizeof full, base, childrel);
        if (stat(full, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < VS_MAX_DEPTH)
                local_walk(base, childrel, depth + 1, l);
        } else if (S_ISREG(st.st_mode)) {
            flist_add(l, childrel, (int64_t)st.st_size);
        }
    }
    closedir(d);
}

int vs_scan_local(const char *dir, vs_file **out, int *n)
{
    flist l = {0};
    local_walk(dir, "", 0, &l);
    if (l.n > 1)
        qsort(l.v, (size_t)l.n, sizeof *l.v, cmp_file);
    *out = l.v;
    *n = l.n;
    return 0;
}

/* ---- remote ---- */

static int remote_walk(vs_backend *b, const char *base, const char *rel, int depth, flist *l)
{
    char path[1024];
    vs_entry *ents = NULL;
    int n = 0, i, rc;

    if (rel[0])
        vs_join(path, sizeof path, base, rel);
    else
        snprintf(path, sizeof path, "%s", base);
    rc = b->list(b->ctx, path, &ents, &n);
    if (rc != 0)
        return rc;
    for (i = 0; i < n; i++) {
        char childrel[512];
        /* Names come from the network: never trust them. */
        if (ents[i].name[0] == '.' || !vs_path_safe(ents[i].name) || strchr(ents[i].name, '/'))
            continue;
        if (rel[0])
            snprintf(childrel, sizeof childrel, "%s/%s", rel, ents[i].name);
        else
            snprintf(childrel, sizeof childrel, "%s", ents[i].name);
        if (ents[i].is_dir) {
            if (depth < VS_MAX_DEPTH) {
                rc = remote_walk(b, base, childrel, depth + 1, l);
                if (rc != 0)
                    break;
            }
        } else {
            flist_add(l, childrel, ents[i].size);
        }
    }
    free(ents);
    return rc;
}

int vs_scan_remote(vs_backend *b, const char *cloud_root, const char *console, vs_file **out,
                   int *n)
{
    flist l = {0};
    char base[512];
    int rc;
    vs_join(base, sizeof base, cloud_root, console);
    rc = remote_walk(b, base, "", 0, &l);
    if (rc != 0) {
        free(l.v);
        *out = NULL;
        *n = 0;
        return rc;
    }
    if (l.n > 1)
        qsort(l.v, (size_t)l.n, sizeof *l.v, cmp_file);
    *out = l.v;
    *n = l.n;
    return 0;
}

/* ---- console lists ---- */

static int cmp_name(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

int vs_list_remote_consoles(vs_backend *b, const char *cloud_root, char (**out)[64], int *n)
{
    vs_entry *ents = NULL;
    int cnt = 0, i, k = 0, rc;
    char(*names)[64];

    *out = NULL;
    *n = 0;
    rc = b->list(b->ctx, cloud_root, &ents, &cnt);
    if (rc != 0)
        return rc;
    names = calloc((size_t)(cnt ? cnt : 1), 64);
    if (!names) {
        free(ents);
        return -1;
    }
    for (i = 0; i < cnt; i++)
        if (ents[i].is_dir && vs_console_name_ok(ents[i].name) && ents[i].name[0] != '.')
            snprintf(names[k++], 64, "%s", ents[i].name);
    free(ents);
    if (k > 1)
        qsort(names, (size_t)k, 64, cmp_name);
    *out = names;
    *n = k;
    return 0;
}

int vs_list_local_consoles(const char *local_root, char (**out)[64], int *n)
{
    DIR *d = opendir(local_root);
    struct dirent *e;
    int cap = 16, k = 0;
    char(*names)[64] = calloc((size_t)cap, 64);

    *out = NULL;
    *n = 0;
    if (!names)
        return -1;
    if (!d) {
        free(names);
        return 0;
    }
    while ((e = readdir(d)) != NULL) {
        char full[1024];
        struct stat st;
        if (e->d_name[0] == '.' || !vs_console_name_ok(e->d_name))
            continue;
        vs_join(full, sizeof full, local_root, e->d_name);
        if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode))
            continue;
        if (k == cap) {
            char(*nn)[64] = realloc(names, (size_t)cap * 2 * 64);
            if (!nn)
                break;
            names = nn;
            cap *= 2;
        }
        snprintf(names[k++], 64, "%s", e->d_name);
    }
    closedir(d);
    if (k > 1)
        qsort(names, (size_t)k, 64, cmp_name);
    *out = names;
    *n = k;
    return 0;
}

/* ---- diff ---- */

int vs_diff(const vs_file *local, int nl, const vs_file *remote, int nr, vs_game **out, int *n)
{
    vs_game *g = calloc((size_t)(nl + nr + 1), sizeof *g);
    int i = 0, j = 0, k = 0;
    if (!g)
        return -1;
    while (i < nl || j < nr) {
        int c;
        if (i >= nl)
            c = 1;
        else if (j >= nr)
            c = -1;
        else
            c = strcmp(local[i].rel, remote[j].rel);

        if (c < 0) {
            snprintf(g[k].rel, sizeof g[k].rel, "%s", local[i].rel);
            g[k].local_size = local[i].size;
            g[k].remote_size = -1;
            g[k].status = VS_DEVICE_ONLY;
            i++;
        } else if (c > 0) {
            snprintf(g[k].rel, sizeof g[k].rel, "%s", remote[j].rel);
            g[k].local_size = -1;
            g[k].remote_size = remote[j].size;
            g[k].status = VS_CLOUD_ONLY;
            j++;
        } else {
            snprintf(g[k].rel, sizeof g[k].rel, "%s", local[i].rel);
            g[k].local_size = local[i].size;
            g[k].remote_size = remote[j].size;
            g[k].status = local[i].size == remote[j].size ? VS_SYNCED : VS_DIFFER;
            i++;
            j++;
        }
        k++;
    }
    *out = g;
    *n = k;
    return 0;
}

const char *vs_status_label(vs_status s)
{
    switch (s) {
    case VS_SYNCED:
        return "synced";
    case VS_CLOUD_ONLY:
        return "cloud only";
    case VS_DEVICE_ONLY:
        return "device only";
    default:
        return "differs";
    }
}
