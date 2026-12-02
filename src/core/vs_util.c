#include "vs_util.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

void vs_join(char *out, size_t n, const char *a, const char *b)
{
    size_t la = strlen(a);
    while (*b == '/')
        b++;
    if (la == 0)
        snprintf(out, n, "%s", b);
    else if (a[la - 1] == '/')
        snprintf(out, n, "%s%s", a, b);
    else
        snprintf(out, n, "%s/%s", a, b);
}

int vs_path_safe(const char *rel)
{
    const char *p = rel;
    if (!rel || !*rel || *rel == '/')
        return 0;
    if (strchr(rel, '\\') || strchr(rel, ':') || strchr(rel, '\n') || strchr(rel, '\r'))
        return 0;
    while (*p) {
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len == 0)
            return 0; /* empty segment ("a//b" or trailing '/') */
        if (len == 1 && p[0] == '.')
            return 0;
        if (len == 2 && p[0] == '.' && p[1] == '.')
            return 0;
        if (!e)
            break;
        p = e + 1;
        if (!*p)
            return 0; /* trailing '/' */
    }
    return 1;
}

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

int vs_mkdirs(const char *path)
{
    char tmp[1024];
    size_t i, len;

    if (!path || !*path)
        return -1;
    snprintf(tmp, sizeof tmp, "%s", path);
    len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/')
        tmp[--len] = 0;

    for (i = 1; i < len; i++) {
        if (tmp[i] == '/') {
            tmp[i] = 0;
            /* "ux0:" itself cannot be created; errors on intermediate
             * components are ignored, the final stat decides. */
            if (!is_dir(tmp))
                mkdir(tmp, 0777);
            tmp[i] = '/';
        }
    }
    if (!is_dir(tmp)) {
        if (mkdir(tmp, 0777) != 0 && errno != EEXIST)
            return -1;
    }
    return is_dir(tmp) ? 0 : -1;
}

int vs_mkdirs_parent(const char *file_path)
{
    char tmp[1024];
    char *slash;
    snprintf(tmp, sizeof tmp, "%s", file_path);
    slash = strrchr(tmp, '/');
    if (!slash)
        return 0;
    *slash = 0;
    if (!*tmp)
        return 0;
    return vs_mkdirs(tmp);
}

void vs_strip_trailing_slash(char *s)
{
    size_t l = strlen(s);
    while (l > 1 && s[l - 1] == '/')
        s[--l] = 0;
}

void vs_fmt_size(int64_t b, char *out, size_t n)
{
    const char *u[] = {"B", "KB", "MB", "GB", "TB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1024.0 && i < 4) {
        v /= 1024.0;
        i++;
    }
    if (i == 0)
        snprintf(out, n, "%lld B", (long long)b);
    else
        snprintf(out, n, "%.1f %s", v, u[i]);
}
