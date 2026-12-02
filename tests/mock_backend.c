/* Directory-backed fake "cloud" used by the PC tests. */
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../src/core/backend.h"
#include "../src/core/vs_util.h"

typedef struct {
    char root[512];
} mock_ctx;

static void full(const mock_ctx *m, const char *p, char *out, size_t n)
{
    if (p && *p)
        vs_join(out, n, m->root, p);
    else
        snprintf(out, n, "%s", m->root);
}

static int m_list(void *c, const char *dir, vs_entry **out, int *n)
{
    char path[1024];
    DIR *d;
    struct dirent *e;
    int cap = 8, k = 0;
    vs_entry *v;

    *out = NULL;
    *n = 0;
    full(c, dir, path, sizeof path);
    d = opendir(path);
    if (!d)
        return 0; /* missing dir = empty */
    v = calloc((size_t)cap, sizeof *v);
    while ((e = readdir(d)) != NULL) {
        char fp[1536];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        vs_join(fp, sizeof fp, path, e->d_name);
        if (stat(fp, &st) != 0)
            continue;
        if (k == cap) {
            cap *= 2;
            v = realloc(v, (size_t)cap * sizeof *v);
        }
        snprintf(v[k].name, sizeof v[k].name, "%s", e->d_name);
        v[k].is_dir = S_ISDIR(st.st_mode);
        v[k].size = v[k].is_dir ? 0 : (int64_t)st.st_size;
        k++;
    }
    closedir(d);
    *out = v;
    *n = k;
    return 0;
}

static int copy(FILE *s, FILE *d, int64_t total, vs_progress_cb cb, void *ud)
{
    char buf[4096];
    size_t r;
    int64_t done = 0;
    while ((r = fread(buf, 1, sizeof buf, s)) > 0) {
        if (fwrite(buf, 1, r, d) != r)
            return -EIO;
        done += (int64_t)r;
        if (cb && cb(ud, done, total))
            return VS_ERR_CANCELLED;
    }
    return 0;
}

static int m_download(void *c, const char *remote, FILE *dst, vs_progress_cb cb, void *ud)
{
    char p[1024];
    struct stat st;
    FILE *f;
    int rc;
    full(c, remote, p, sizeof p);
    if (stat(p, &st) != 0)
        return -ENOENT;
    f = fopen(p, "rb");
    if (!f)
        return -EIO;
    rc = copy(f, dst, (int64_t)st.st_size, cb, ud);
    fclose(f);
    return rc;
}

static int m_upload(void *c, const char *remote, FILE *src, int64_t size, vs_progress_cb cb,
                    void *ud)
{
    char p[1024];
    FILE *f;
    int rc;
    full(c, remote, p, sizeof p);
    f = fopen(p, "wb");
    if (!f)
        return -EIO;
    rc = copy(src, f, size, cb, ud);
    fclose(f);
    if (rc)
        remove(p);
    return rc;
}

static int m_remove(void *c, const char *remote)
{
    char p[1024];
    full(c, remote, p, sizeof p);
    return remove(p) == 0 ? 0 : -errno;
}

static int m_mkdirs(void *c, const char *remote_dir)
{
    char p[1024];
    full(c, remote_dir, p, sizeof p);
    return vs_mkdirs(p);
}

static void m_close(void *c)
{
    free(c);
}

vs_backend *mock_backend_new(const char *root)
{
    vs_backend *b = calloc(1, sizeof *b);
    mock_ctx *m = calloc(1, sizeof *m);
    snprintf(m->root, sizeof m->root, "%s", root);
    b->ctx = m;
    b->name = "mock";
    b->list = m_list;
    b->download = m_download;
    b->upload = m_upload;
    b->remove = m_remove;
    b->mkdirs = m_mkdirs;
    b->close = m_close;
    return b;
}
