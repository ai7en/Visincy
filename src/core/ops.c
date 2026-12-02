#include "ops.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "vs_util.h"

static int remote_path(char *out, size_t n, const vs_config *cfg, const char *console,
                       const char *rel)
{
    char tmp[512];
    if (!vs_console_name_ok(console) || !vs_path_safe(rel))
        return -1;
    vs_join(tmp, sizeof tmp, cfg->cloud_root, console);
    vs_join(out, n, tmp, rel);
    return 0;
}

static int local_path(char *out, size_t n, const vs_config *cfg, const char *console,
                      const char *rel)
{
    char dir[512];
    if (!vs_console_name_ok(console) || !vs_path_safe(rel))
        return -1;
    vs_config_local_dir(cfg, console, dir, sizeof dir);
    vs_join(out, n, dir, rel);
    return 0;
}

int vs_op_download(vs_backend *b, const vs_config *cfg, const char *console, const char *rel,
                   vs_progress_cb cb, void *ud)
{
    char rpath[1024], lpath[1024], part[1100];
    FILE *f;
    int rc;

    if (remote_path(rpath, sizeof rpath, cfg, console, rel) ||
        local_path(lpath, sizeof lpath, cfg, console, rel))
        return -EINVAL;
    if (vs_mkdirs_parent(lpath) != 0)
        return -EIO;

    /* Download into <file>.part and rename at the end, so an interrupted
     * transfer never leaves a truncated ROM that looks complete. */
    snprintf(part, sizeof part, "%s.part", lpath);
    f = fopen(part, "wb");
    if (!f)
        return -EIO;
    rc = b->download(b->ctx, rpath, f, cb, ud);
    if (fclose(f) != 0 && rc == 0)
        rc = -EIO; /* write error (disk full) is reported only on close */
    if (rc != 0) {
        remove(part);
        return rc;
    }
    remove(lpath);
    if (rename(part, lpath) != 0) {
        remove(part);
        return -EIO;
    }
    return 0;
}

int vs_op_upload(vs_backend *b, const vs_config *cfg, const char *console, const char *rel,
                 vs_progress_cb cb, void *ud)
{
    char rpath[1024], lpath[1024], rdir[1024], *slash;
    struct stat st;
    FILE *f;
    int rc;

    if (remote_path(rpath, sizeof rpath, cfg, console, rel) ||
        local_path(lpath, sizeof lpath, cfg, console, rel))
        return -EINVAL;
    if (stat(lpath, &st) != 0 || !S_ISREG(st.st_mode))
        return -ENOENT;

    snprintf(rdir, sizeof rdir, "%s", rpath);
    slash = strrchr(rdir, '/');
    if (slash) {
        *slash = 0;
        rc = b->mkdirs(b->ctx, rdir);
        if (rc != 0)
            return rc;
    }
    f = fopen(lpath, "rb");
    if (!f)
        return -EIO;
    rc = b->upload(b->ctx, rpath, f, (int64_t)st.st_size, cb, ud);
    fclose(f);
    return rc;
}

int vs_op_delete_local(const vs_config *cfg, const char *console, const char *rel)
{
    char lpath[1024];
    if (local_path(lpath, sizeof lpath, cfg, console, rel))
        return -EINVAL;
    return remove(lpath) == 0 ? 0 : -errno;
}

int vs_op_delete_remote(vs_backend *b, const vs_config *cfg, const char *console, const char *rel)
{
    char rpath[1024];
    if (remote_path(rpath, sizeof rpath, cfg, console, rel))
        return -EINVAL;
    return b->remove(b->ctx, rpath);
}
