#ifndef VS_BACKEND_FACTORY_H
#define VS_BACKEND_FACTORY_H

#include "../core/backend.h"
#include "../core/config.h"

vs_backend *vs_webdav_open(const vs_config *cfg);
/* Returns NULL when built without VITASYNC_WITH_SMB. */
vs_backend *vs_smb_open(const vs_config *cfg, char *err, size_t errn);

/* Opens the backend selected in the config. On failure returns NULL and
 * fills err with a short human-readable reason. */
vs_backend *vs_backend_open(const vs_config *cfg, char *err, size_t errn);

#endif
