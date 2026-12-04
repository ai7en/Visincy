#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vs_util.h"

static void set_str(char *dst, size_t n, const char *v)
{
    snprintf(dst, n, "%s", v);
}

void vs_config_defaults(vs_config *c)
{
    memset(c, 0, sizeof *c);
    set_str(c->local_root, sizeof c->local_root, VS_DEFAULT_LOCAL_ROOT);
    set_str(c->cloud_root, sizeof c->cloud_root, VS_DEFAULT_CLOUD_ROOT);
    c->backend = VS_BACKEND_WEBDAV;
    c->font_size = 1;
}

int vs_console_name_ok(const char *name)
{
    return name && *name && strlen(name) < sizeof(((vs_console_cfg *)0)->name) &&
           !strchr(name, '/') && vs_path_safe(name);
}

static vs_console_cfg *find_console(vs_config *c, const char *name, int create)
{
    int i;
    for (i = 0; i < c->nconsoles; i++)
        if (strcmp(c->consoles[i].name, name) == 0)
            return &c->consoles[i];
    if (!create || c->nconsoles >= VS_MAX_CONSOLES || !vs_console_name_ok(name))
        return NULL;
    memset(&c->consoles[c->nconsoles], 0, sizeof c->consoles[0]);
    set_str(c->consoles[c->nconsoles].name, sizeof c->consoles[0].name, name);
    return &c->consoles[c->nconsoles++];
}

const char *vs_config_custom_path(const vs_config *c, const char *console)
{
    int i;
    for (i = 0; i < c->nconsoles; i++)
        if (strcmp(c->consoles[i].name, console) == 0)
            return c->consoles[i].local_path;
    return "";
}

int vs_config_set_console_path(vs_config *c, const char *console, const char *path)
{
    vs_console_cfg *cc = find_console(c, console, path && *path);
    if (!cc)
        return (path && *path) ? -1 : 0; /* clearing a missing entry is fine */
    set_str(cc->local_path, sizeof cc->local_path, path ? path : "");
    vs_strip_trailing_slash(cc->local_path);
    return 0;
}

void vs_config_local_dir(const vs_config *c, const char *console, char *out, size_t n)
{
    const char *custom = vs_config_custom_path(c, console);
    if (custom && *custom)
        set_str(out, n, custom);
    else
        vs_join(out, n, c->local_root, console);
}

static char *trim(char *s)
{
    char *e;
    while (isspace((unsigned char)*s))
        s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = 0;
    return s;
}

int vs_config_load(vs_config *c, const char *path)
{
    FILE *f = fopen(path, "r");
    char line[1024];
    char section[96] = "";

    vs_config_defaults(c);
    if (!f)
        return -1;

    while (fgets(line, sizeof line, f)) {
        char *s = trim(line), *eq, *k, *v;
        if (!*s || *s == '#' || *s == ';')
            continue;
        if (*s == '[') {
            char *r = strchr(s, ']');
            if (r) {
                *r = 0;
                set_str(section, sizeof section, s + 1);
            }
            continue;
        }
        eq = strchr(s, '=');
        if (!eq)
            continue;
        *eq = 0;
        k = trim(s);
        v = trim(eq + 1);

        if (strcmp(section, "general") == 0) {
            if (!strcmp(k, "local_root"))
                set_str(c->local_root, sizeof c->local_root, v);
            else if (!strcmp(k, "cloud_root"))
                set_str(c->cloud_root, sizeof c->cloud_root, v);
            else if (!strcmp(k, "backend"))
                c->backend = !strcmp(v, "smb") ? VS_BACKEND_SMB : VS_BACKEND_WEBDAV;
            else if (!strcmp(k, "font_size")) {
                int f = atoi(v);
                c->font_size = f < 0 ? 0 : (f > 3 ? 3 : f);
            }
        } else if (strcmp(section, "webdav") == 0) {
            if (!strcmp(k, "url"))
                set_str(c->dav_url, sizeof c->dav_url, v);
            else if (!strcmp(k, "user"))
                set_str(c->dav_user, sizeof c->dav_user, v);
            else if (!strcmp(k, "pass"))
                set_str(c->dav_pass, sizeof c->dav_pass, v);
            else if (!strcmp(k, "insecure"))
                c->dav_insecure = atoi(v) != 0;
        } else if (strcmp(section, "smb") == 0) {
            if (!strcmp(k, "url"))
                set_str(c->smb_url, sizeof c->smb_url, v);
            else if (!strcmp(k, "user"))
                set_str(c->smb_user, sizeof c->smb_user, v);
            else if (!strcmp(k, "pass"))
                set_str(c->smb_pass, sizeof c->smb_pass, v);
        } else if (strncmp(section, "console.", 8) == 0) {
            if (!strcmp(k, "local_path"))
                vs_config_set_console_path(c, section + 8, v);
        }
    }
    fclose(f);
    vs_strip_trailing_slash(c->cloud_root);
    return 0;
}

int vs_config_save(const vs_config *c, const char *path)
{
    char tmp[1024];
    FILE *f;
    int i;

    vs_mkdirs_parent(path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f)
        return -1;

    fprintf(f, "[general]\nlocal_root=%s\ncloud_root=%s\nbackend=%s\nfont_size=%d\n\n", c->local_root,
            c->cloud_root, c->backend == VS_BACKEND_SMB ? "smb" : "webdav", c->font_size);
    fprintf(f, "[webdav]\nurl=%s\nuser=%s\npass=%s\ninsecure=%d\n\n", c->dav_url, c->dav_user,
            c->dav_pass, c->dav_insecure);
    fprintf(f, "[smb]\nurl=%s\nuser=%s\npass=%s\n\n", c->smb_url, c->smb_user, c->smb_pass);
    for (i = 0; i < c->nconsoles; i++) {
        if (!c->consoles[i].local_path[0])
            continue;
        fprintf(f, "[console.%s]\nlocal_path=%s\n\n", c->consoles[i].name,
                c->consoles[i].local_path);
    }
    if (fclose(f) != 0)
        return -1;
    remove(path); /* rename() onto an existing file is not reliable on every FS */
    return rename(tmp, path);
}
