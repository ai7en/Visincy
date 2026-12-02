/* SMB2/3 backend on top of libsmb2 (https://github.com/sahlberg/libsmb2).
 * Enabled with -DVITASYNC_SMB=ON (CMake). NOT compiled in the authoring
 * sandbox: verify the API against the libsmb2 version you link. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "backend_factory.h"
#include "../core/vs_util.h"

#ifdef VITASYNC_WITH_SMB

#include <fcntl.h>
#include <stdint.h>
#include <smb2/smb2.h>      /* must come before libsmb2.h (SMB2_GUID_SIZE, smb2_lease_key) */
#include <smb2/libsmb2.h>

#define IOBUF (128 * 1024)

typedef struct {
    struct smb2_context *smb;
    char prefix[256]; /* path inside the share from the URL, no leading/trailing '/' */
} smb_ctx;

static void full(const smb_ctx *c, const char *p, char *out, size_t n)
{
    if (c->prefix[0] && *p)
        snprintf(out, n, "%s/%s", c->prefix, p);
    else if (c->prefix[0])
        snprintf(out, n, "%s", c->prefix);
    else
        snprintf(out, n, "%s", p);
}

static int s_list(void *ctx, const char *dir, vs_entry **out, int *n)
{
    smb_ctx *c = ctx;
    char path[1024];
    struct smb2dir *d;
    struct smb2dirent *e;
    vs_entry *v = NULL;
    int cnt = 0, cap = 0;

    *out = NULL;
    *n = 0;
    full(c, dir, path, sizeof path);
    d = smb2_opendir(c->smb, path);
    if (!d)
        return 0; /* treat as missing */
    while ((e = smb2_readdir(c->smb, d)) != NULL) {
        vs_entry en;
        if (!strcmp(e->name, ".") || !strcmp(e->name, ".."))
            continue;
        memset(&en, 0, sizeof en);
        snprintf(en.name, sizeof en.name, "%s", e->name);
        en.is_dir = e->st.smb2_type == SMB2_TYPE_DIRECTORY;
        en.size = en.is_dir ? 0 : (int64_t)e->st.smb2_size;
        if (cnt == cap) {
            vs_entry *nv;
            cap = cap ? cap * 2 : 64;
            nv = realloc(v, (size_t)cap * sizeof *v);
            if (!nv) {
                free(v);
                smb2_closedir(c->smb, d);
                return -ENOMEM;
            }
            v = nv;
        }
        v[cnt++] = en;
    }
    smb2_closedir(c->smb, d);
    *out = v;
    *n = cnt;
    return 0;
}

static int s_download(void *ctx, const char *remote, FILE *dst, vs_progress_cb cb, void *ud)
{
    smb_ctx *c = ctx;
    char path[1024];
    struct smb2_stat_64 st;
    struct smb2fh *fh;
    char *buf;
    int64_t done = 0;
    int rc = 0, r;

    full(c, remote, path, sizeof path);
    if (smb2_stat(c->smb, path, &st) != 0)
        return -ENOENT;
    fh = smb2_open(c->smb, path, O_RDONLY);
    if (!fh)
        return -EIO;
    buf = malloc(IOBUF);
    if (!buf) {
        smb2_close(c->smb, fh);
        return -ENOMEM;
    }
    while ((r = smb2_read(c->smb, fh, (uint8_t *)buf, IOBUF)) > 0) {
        if (fwrite(buf, 1, (size_t)r, dst) != (size_t)r) {
            rc = -EIO;
            break;
        }
        done += r;
        if (cb && cb(ud, done, (int64_t)st.smb2_size)) {
            rc = VS_ERR_CANCELLED;
            break;
        }
    }
    if (r < 0 && rc == 0)
        rc = -EIO;
    free(buf);
    smb2_close(c->smb, fh);
    return rc;
}

static int s_upload(void *ctx, const char *remote, FILE *src, int64_t size, vs_progress_cb cb,
                    void *ud)
{
    smb_ctx *c = ctx;
    char path[1024];
    struct smb2fh *fh;
    char *buf;
    size_t r;
    int64_t done = 0;
    int rc = 0;

    full(c, remote, path, sizeof path);
    fh = smb2_open(c->smb, path, O_WRONLY | O_CREAT | O_TRUNC);
    if (!fh)
        return -EIO;
    buf = malloc(IOBUF);
    if (!buf) {
        smb2_close(c->smb, fh);
        return -ENOMEM;
    }
    while ((r = fread(buf, 1, IOBUF, src)) > 0) {
        size_t off = 0;
        while (off < r) { /* smb2_write may write less than requested */
            int w = smb2_write(c->smb, fh, (uint8_t *)buf + off, (uint32_t)(r - off));
            if (w <= 0) {
                rc = -EIO;
                goto out;
            }
            off += (size_t)w;
        }
        done += (int64_t)r;
        if (cb && cb(ud, done, size)) {
            rc = VS_ERR_CANCELLED;
            goto out;
        }
    }
out:
    free(buf);
    smb2_close(c->smb, fh);
    if (rc != 0)
        smb2_unlink(c->smb, path); /* do not leave a truncated file in the cloud */
    return rc;
}

static int s_remove(void *ctx, const char *remote)
{
    smb_ctx *c = ctx;
    char path[1024];
    full(c, remote, path, sizeof path);
    return smb2_unlink(c->smb, path) == 0 ? 0 : -EIO;
}

static int s_mkdirs(void *ctx, const char *remote_dir)
{
    smb_ctx *c = ctx;
    char acc[1024];
    const char *p = remote_dir;
    acc[0] = 0;
    while (*p) {
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t)(e - p) : strlen(p), al = strlen(acc);
        char full_p[1100];
        struct smb2_stat_64 st;
        if (al + len + 2 >= sizeof acc)
            return -ENAMETOOLONG;
        if (al)
            acc[al++] = '/';
        memcpy(acc + al, p, len);
        acc[al + len] = 0;
        full(c, acc, full_p, sizeof full_p);
        if (smb2_stat(c->smb, full_p, &st) != 0)
            if (smb2_mkdir(c->smb, full_p) != 0)
                return -EIO;
        if (!e)
            break;
        p = e + 1;
    }
    return 0;
}

static void s_close(void *ctx)
{
    smb_ctx *c = ctx;
    if (c->smb) {
        smb2_disconnect_share(c->smb);
        smb2_destroy_context(c->smb);
    }
    free(c);
}

vs_backend *vs_smb_open(const vs_config *cfg, char *err, size_t errn)
{
    struct smb2_context *smb = smb2_init_context();
    struct smb2_url *url;
    smb_ctx *c;
    vs_backend *b;

    if (!smb) {
        snprintf(err, errn, "smb2_init_context failed");
        return NULL;
    }
    url = smb2_parse_url(smb, cfg->smb_url);
    if (!url) {
        snprintf(err, errn, "bad SMB URL (use smb://host/share[/dir])");
        smb2_destroy_context(smb);
        return NULL;
    }
    smb2_set_security_mode(smb, SMB2_NEGOTIATE_SIGNING_ENABLED);
    if (cfg->smb_user[0])
        smb2_set_user(smb, cfg->smb_user);
    if (cfg->smb_pass[0])
        smb2_set_password(smb, cfg->smb_pass);
    if (smb2_connect_share(smb, url->server, url->share, cfg->smb_user[0] ? cfg->smb_user : NULL) <
        0) {
        snprintf(err, errn, "SMB connect failed: %s", smb2_get_error(smb));
        smb2_destroy_url(url);
        smb2_destroy_context(smb);
        return NULL;
    }
    c = calloc(1, sizeof *c);
    b = calloc(1, sizeof *b);
    if (!c || !b) {
        free(c);
        free(b);
        smb2_destroy_url(url);
        smb2_destroy_context(smb);
        snprintf(err, errn, "out of memory");
        return NULL;
    }
    c->smb = smb;
    snprintf(c->prefix, sizeof c->prefix, "%s", url->path ? url->path : "");
    vs_strip_trailing_slash(c->prefix);
    smb2_destroy_url(url);

    b->ctx = c;
    b->name = "SMB";
    b->list = s_list;
    b->download = s_download;
    b->upload = s_upload;
    b->remove = s_remove;
    b->mkdirs = s_mkdirs;
    b->close = s_close;
    return b;
}

#else /* !VITASYNC_WITH_SMB */

vs_backend *vs_smb_open(const vs_config *cfg, char *err, size_t errn)
{
    (void)cfg;
    snprintf(err, errn, "this build has no SMB support (rebuild with -DVITASYNC_SMB=ON)");
    return NULL;
}

#endif

vs_backend *vs_backend_open(const vs_config *cfg, char *err, size_t errn)
{
    vs_backend *b;
    err[0] = 0;
    if (cfg->backend == VS_BACKEND_SMB)
        return vs_smb_open(cfg, err, errn);
    b = vs_webdav_open(cfg);
    if (!b)
        snprintf(err, errn, "WebDAV URL is not set");
    return b;
}
