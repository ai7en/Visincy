#ifndef VS_CONFIG_H
#define VS_CONFIG_H

#include <stddef.h>

#define VS_MAX_CONSOLES 64

#define VS_DEFAULT_LOCAL_ROOT "ux0:Roms"
#define VS_DEFAULT_CLOUD_ROOT "GameRoms"

typedef enum { VS_BACKEND_WEBDAV = 0, VS_BACKEND_SMB = 1 } vs_backend_kind;

typedef struct {
    char name[64];        /* console folder name on the cloud, e.g. "psx" */
    char local_path[256]; /* custom local folder; empty = <local_root>/<name> */
} vs_console_cfg;

typedef struct {
    char local_root[256]; /* default: ux0:Roms */
    char cloud_root[128]; /* default: GameRoms (relative to the share/WebDAV URL) */
    vs_backend_kind backend;
    int font_size; /* UI font level 0..3 (small..extra large), default 1 */

    char dav_url[256];
    char dav_user[64];
    char dav_pass[64];
    int dav_insecure; /* 1 = do not verify TLS certificate (self-signed servers) */

    char smb_url[256]; /* smb://host/share[/subdir] */
    char smb_user[64];
    char smb_pass[64];

    vs_console_cfg consoles[VS_MAX_CONSOLES];
    int nconsoles;
} vs_config;

void vs_config_defaults(vs_config *c);
int vs_config_load(vs_config *c, const char *path); /* 0 ok, -1 no file (defaults kept) */
int vs_config_save(const vs_config *c, const char *path);

/* Local directory for a console: custom override if set, otherwise
 * <local_root>/<console>. */
void vs_config_local_dir(const vs_config *c, const char *console, char *out, size_t n);

/* Returns custom path or "" if the console uses the default location. */
const char *vs_config_custom_path(const vs_config *c, const char *console);

/* Set (or clear with NULL/"") the custom local folder for a console.
 * Returns 0 ok, -1 table full / bad name. */
int vs_config_set_console_path(vs_config *c, const char *console, const char *path);

/* Console names are cloud folder names: they must be a single safe segment. */
int vs_console_name_ok(const char *name);

#endif
