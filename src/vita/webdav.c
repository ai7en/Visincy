/* WebDAV backend on top of libcurl (vdpm: curl + mbedtls).
 * NOT compiled/run in the authoring sandbox (no VitaSDK) - see README. */
#include <curl/curl.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "backend_factory.h"
#include "../core/vs_util.h"

#define CA_LIST "vs0:data/external/cert/CA_LIST.cer"

typedef struct {
    char base[256]; /* URL without trailing slash */
    char user[64], pass[64];
    int insecure;
    CURL *curl;
} dav_ctx;

typedef struct {
    char *p;
    size_t len, cap;
} sbuf;

static size_t sbuf_write(char *data, size_t sz, size_t nm, void *ud)
{
    sbuf *b = ud;
    size_t n = sz * nm;
    if (b->len + n + 1 > b->cap) {
        size_t nc = (b->cap ? b->cap * 2 : 16384);
        char *np;
        while (nc < b->len + n + 1)
            nc *= 2;
        if (nc > 16u * 1024 * 1024)
            return 0; /* listing larger than 16 MB: refuse, protects RAM */
        np = realloc(b->p, nc);
        if (!np)
            return 0;
        b->p = np;
        b->cap = nc;
    }
    memcpy(b->p + b->len, data, n);
    b->len += n;
    b->p[b->len] = 0;
    return n;
}

static size_t file_write(char *data, size_t sz, size_t nm, void *ud)
{
    return fwrite(data, sz, nm, (FILE *)ud);
}

static size_t file_read(char *data, size_t sz, size_t nm, void *ud)
{
    return fread(data, sz, nm, (FILE *)ud);
}

typedef struct {
    vs_progress_cb cb;
    void *ud;
} prog;

static int xferinfo(void *ud, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal,
                    curl_off_t ulnow)
{
    prog *p = ud;
    if (!p->cb)
        return 0;
    if (dltotal > 0 || dlnow > 0)
        return p->cb(p->ud, dlnow, dltotal);
    return p->cb(p->ud, ulnow, ultotal);
}

/* percent-encode every segment of a relative path */
static void encode_path(CURL *c, const char *path, char *out, size_t n)
{
    const char *p = path;
    size_t o = 0;
    out[0] = 0;
    while (*p) {
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char *esc = curl_easy_escape(c, p, (int)len);
        if (esc) {
            size_t el = strlen(esc);
            if (o + el + 2 < n) {
                memcpy(out + o, esc, el);
                o += el;
            }
            curl_free(esc);
        }
        if (!e)
            break;
        if (o + 2 < n)
            out[o++] = '/';
        p = e + 1;
    }
    out[o] = 0;
}

static void make_url(dav_ctx *d, const char *path, char *out, size_t n)
{
    char enc[1536];
    encode_path(d->curl, path, enc, sizeof enc);
    if (*enc)
        snprintf(out, n, "%s/%s", d->base, enc);
    else
        snprintf(out, n, "%s", d->base);
}

static void reset(dav_ctx *d)
{
    curl_easy_reset(d->curl);
    curl_easy_setopt(d->curl, CURLOPT_USERNAME, d->user);
    curl_easy_setopt(d->curl, CURLOPT_PASSWORD, d->pass);
    curl_easy_setopt(d->curl, CURLOPT_HTTPAUTH, (long)CURLAUTH_BASIC | CURLAUTH_DIGEST);
    curl_easy_setopt(d->curl, CURLOPT_CAINFO, CA_LIST);
    if (d->insecure) {
        curl_easy_setopt(d->curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(d->curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    curl_easy_setopt(d->curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(d->curl, CURLOPT_CONNECTTIMEOUT, 15L);
    /* no overall timeout: ROMs can be GBs; stall detection instead */
    curl_easy_setopt(d->curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(d->curl, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(d->curl, CURLOPT_BUFFERSIZE, 128L * 1024);
    curl_easy_setopt(d->curl, CURLOPT_USERAGENT, "Visincy/1.0");
}

static int map_err(CURLcode rc, long http)
{
    if (rc == CURLE_ABORTED_BY_CALLBACK)
        return VS_ERR_CANCELLED;
    if (rc != CURLE_OK)
        return -EIO;
    if (http == 404)
        return -ENOENT;
    if (http == 401 || http == 403)
        return -EACCES;
    return http >= 400 ? -EIO : 0;
}

/* ---- tiny XML helpers: namespace-prefix agnostic ---- */

/* find "<[prefix:]tag" (not a closing tag) at or after s; returns pointer to '<' */
static const char *find_open(const char *s, const char *tag)
{
    size_t tl = strlen(tag);
    for (; (s = strchr(s, '<')) != NULL; s++) {
        const char *q = s + 1, *colon;
        if (*q == '/' || *q == '?' || *q == '!')
            continue;
        colon = q;
        while (*colon && *colon != ':' && *colon != '>' && *colon != ' ' && *colon != '/')
            colon++;
        if (*colon == ':')
            q = colon + 1;
        if (strncasecmp(q, tag, tl) == 0 && (q[tl] == '>' || q[tl] == ' ' || q[tl] == '/'))
            return s;
    }
    return NULL;
}

/* text content between <tag>..</tag> inside [s,end) */
static int tag_text(const char *s, const char *end, const char *tag, char *out, size_t n)
{
    const char *o = find_open(s, tag), *gt, *cl;
    size_t len;
    if (!o || o >= end)
        return 0;
    gt = strchr(o, '>');
    if (!gt || gt >= end || gt[-1] == '/')
        return 0;
    cl = strchr(gt, '<');
    if (!cl || cl > end)
        return 0;
    len = (size_t)(cl - gt - 1);
    if (len >= n)
        len = n - 1;
    memcpy(out, gt + 1, len);
    out[len] = 0;
    return 1;
}

static void url_decode(char *s)
{
    char *w = s;
    while (*s) {
        if (*s == '%' && s[1] && s[2]) {
            char h[3] = {s[1], s[2], 0};
            *w++ = (char)strtol(h, NULL, 16);
            s += 3;
        } else {
            *w++ = *s++;
        }
    }
    *w = 0;
}

static const char *url_path(const char *url)
{
    const char *p = strstr(url, "://");
    p = p ? strchr(p + 3, '/') : NULL;
    return p ? p : "";
}

static int dav_list(void *ctx, const char *dir, vs_entry **out, int *n)
{
    dav_ctx *d = ctx;
    char url[2048], reqpath[1024];
    sbuf body = {0};
    struct curl_slist *hdr = NULL;
    static const char req[] = "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop>"
                              "<d:resourcetype/><d:getcontentlength/></d:prop></d:propfind>";
    long http = 0;
    CURLcode rc;
    vs_entry *v = NULL;
    int cnt = 0, cap = 0, err;
    const char *pos;

    *out = NULL;
    *n = 0;
    make_url(d, dir, url, sizeof url);
    reset(d);
    hdr = curl_slist_append(hdr, "Depth: 1");
    hdr = curl_slist_append(hdr, "Content-Type: application/xml");
    curl_easy_setopt(d->curl, CURLOPT_URL, url);
    curl_easy_setopt(d->curl, CURLOPT_CUSTOMREQUEST, "PROPFIND");
    curl_easy_setopt(d->curl, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(d->curl, CURLOPT_POSTFIELDS, req);
    curl_easy_setopt(d->curl, CURLOPT_POSTFIELDSIZE, (long)sizeof req - 1);
    curl_easy_setopt(d->curl, CURLOPT_WRITEFUNCTION, sbuf_write);
    curl_easy_setopt(d->curl, CURLOPT_WRITEDATA, &body);
    rc = curl_easy_perform(d->curl);
    curl_easy_getinfo(d->curl, CURLINFO_RESPONSE_CODE, &http);
    curl_slist_free_all(hdr);

    if (http == 404) { /* missing folder = empty */
        free(body.p);
        return 0;
    }
    err = map_err(rc, http == 207 ? 0 : http);
    if (err == 0 && http != 207)
        err = -EIO;
    if (err != 0 || !body.p) {
        free(body.p);
        return err ? err : -EIO;
    }

    /* the request path as the server will echo it back in <href> */
    snprintf(reqpath, sizeof reqpath, "%s", url_path(url));
    url_decode(reqpath);
    vs_strip_trailing_slash(reqpath);

    pos = body.p;
    while ((pos = find_open(pos, "response")) != NULL) {
        const char *next = find_open(pos + 1, "response");
        const char *end = next ? next : body.p + body.len;
        char href[1024], len[32], *slash;
        vs_entry e;
        int is_dir;

        pos = pos + 1;
        if (!tag_text(pos, end, "href", href, sizeof href))
            continue;
        url_decode(href);
        {
            const char *hp = strstr(href, "://") ? url_path(href) : href;
            char tmp[1024];
            snprintf(tmp, sizeof tmp, "%s", hp);
            vs_strip_trailing_slash(tmp);
            if (strcmp(tmp, reqpath) == 0)
                continue; /* the directory itself */
            snprintf(href, sizeof href, "%s", tmp);
        }
        slash = strrchr(href, '/');
        memset(&e, 0, sizeof e);
        snprintf(e.name, sizeof e.name, "%s", slash ? slash + 1 : href);
        if (!e.name[0])
            continue;
        is_dir = find_open(pos, "collection") && find_open(pos, "collection") < end;
        e.is_dir = is_dir;
        e.size = tag_text(pos, end, "getcontentlength", len, sizeof len) ? atoll(len) : 0;

        if (cnt == cap) {
            vs_entry *nv;
            cap = cap ? cap * 2 : 64;
            nv = realloc(v, (size_t)cap * sizeof *v);
            if (!nv) {
                free(v);
                free(body.p);
                return -ENOMEM;
            }
            v = nv;
        }
        v[cnt++] = e;
    }
    free(body.p);
    *out = v;
    *n = cnt;
    return 0;
}

static int dav_download(void *ctx, const char *remote, FILE *dst, vs_progress_cb cb, void *ud)
{
    dav_ctx *d = ctx;
    char url[2048];
    prog p = {cb, ud};
    long http = 0;
    CURLcode rc;

    make_url(d, remote, url, sizeof url);
    reset(d);
    curl_easy_setopt(d->curl, CURLOPT_URL, url);
    curl_easy_setopt(d->curl, CURLOPT_WRITEFUNCTION, file_write);
    curl_easy_setopt(d->curl, CURLOPT_WRITEDATA, dst);
    curl_easy_setopt(d->curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(d->curl, CURLOPT_XFERINFOFUNCTION, xferinfo);
    curl_easy_setopt(d->curl, CURLOPT_XFERINFODATA, &p);
    curl_easy_setopt(d->curl, CURLOPT_FAILONERROR, 1L);
    rc = curl_easy_perform(d->curl);
    curl_easy_getinfo(d->curl, CURLINFO_RESPONSE_CODE, &http);
    if (rc == CURLE_HTTP_RETURNED_ERROR)
        return map_err(CURLE_OK, http);
    return map_err(rc, http);
}

static int dav_upload(void *ctx, const char *remote, FILE *src, int64_t size, vs_progress_cb cb,
                      void *ud)
{
    dav_ctx *d = ctx;
    char url[2048];
    prog p = {cb, ud};
    long http = 0;
    CURLcode rc;

    make_url(d, remote, url, sizeof url);
    reset(d);
    curl_easy_setopt(d->curl, CURLOPT_URL, url);
    curl_easy_setopt(d->curl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(d->curl, CURLOPT_READFUNCTION, file_read);
    curl_easy_setopt(d->curl, CURLOPT_READDATA, src);
    curl_easy_setopt(d->curl, CURLOPT_INFILESIZE_LARGE, (curl_off_t)size);
    curl_easy_setopt(d->curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(d->curl, CURLOPT_XFERINFOFUNCTION, xferinfo);
    curl_easy_setopt(d->curl, CURLOPT_XFERINFODATA, &p);
    rc = curl_easy_perform(d->curl);
    curl_easy_getinfo(d->curl, CURLINFO_RESPONSE_CODE, &http);
    return map_err(rc, http);
}

static int dav_remove(void *ctx, const char *remote)
{
    dav_ctx *d = ctx;
    char url[2048];
    long http = 0;
    CURLcode rc;

    make_url(d, remote, url, sizeof url);
    reset(d);
    curl_easy_setopt(d->curl, CURLOPT_URL, url);
    curl_easy_setopt(d->curl, CURLOPT_CUSTOMREQUEST, "DELETE");
    rc = curl_easy_perform(d->curl);
    curl_easy_getinfo(d->curl, CURLINFO_RESPONSE_CODE, &http);
    return map_err(rc, http);
}

static int dav_mkdirs(void *ctx, const char *remote_dir)
{
    dav_ctx *d = ctx;
    char acc[1024];
    const char *p = remote_dir;

    acc[0] = 0;
    while (*p) {
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char url[2048];
        long http = 0;
        CURLcode rc;
        size_t al = strlen(acc);

        if (al + len + 2 >= sizeof acc)
            return -ENAMETOOLONG;
        if (al)
            acc[al++] = '/';
        memcpy(acc + al, p, len);
        acc[al + len] = 0;

        make_url(d, acc, url, sizeof url);
        reset(d);
        curl_easy_setopt(d->curl, CURLOPT_URL, url);
        curl_easy_setopt(d->curl, CURLOPT_CUSTOMREQUEST, "MKCOL");
        curl_easy_setopt(d->curl, CURLOPT_NOBODY, 1L);
        rc = curl_easy_perform(d->curl);
        curl_easy_getinfo(d->curl, CURLINFO_RESPONSE_CODE, &http);
        if (rc != CURLE_OK)
            return -EIO;
        /* 201 created; 405 already exists; 301/302 = exists (redirect to
         * the collection URL with trailing slash) */
        if (http >= 400 && http != 405) /* 409 = parent missing: impossible, we go top-down */
            return map_err(CURLE_OK, http);
        if (!e)
            break;
        p = e + 1;
    }
    return 0;
}

static void dav_close(void *ctx)
{
    dav_ctx *d = ctx;
    if (d->curl)
        curl_easy_cleanup(d->curl);
    free(d);
}

vs_backend *vs_webdav_open(const vs_config *cfg)
{
    vs_backend *b;
    dav_ctx *d;

    if (!cfg->dav_url[0])
        return NULL;
    d = calloc(1, sizeof *d);
    b = calloc(1, sizeof *b);
    if (!d || !b) {
        free(d);
        free(b);
        return NULL;
    }
    snprintf(d->base, sizeof d->base, "%s", cfg->dav_url);
    vs_strip_trailing_slash(d->base);
    snprintf(d->user, sizeof d->user, "%s", cfg->dav_user);
    snprintf(d->pass, sizeof d->pass, "%s", cfg->dav_pass);
    d->insecure = cfg->dav_insecure;
    d->curl = curl_easy_init();
    if (!d->curl) {
        free(d);
        free(b);
        return NULL;
    }
    b->ctx = d;
    b->name = "WebDAV";
    b->list = dav_list;
    b->download = dav_download;
    b->upload = dav_upload;
    b->remove = dav_remove;
    b->mkdirs = dav_mkdirs;
    b->close = dav_close;
    return b;
}
