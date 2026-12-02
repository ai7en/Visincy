#ifndef VS_OPS_H
#define VS_OPS_H

#include "backend.h"
#include "config.h"

/* All operations return 0 on success, VS_ERR_CANCELLED if the progress
 * callback asked to stop, or another negative/errno-like value. */

int vs_op_download(vs_backend *b, const vs_config *cfg, const char *console, const char *rel,
                   vs_progress_cb cb, void *ud);
int vs_op_upload(vs_backend *b, const vs_config *cfg, const char *console, const char *rel,
                 vs_progress_cb cb, void *ud);
int vs_op_delete_local(const vs_config *cfg, const char *console, const char *rel);
int vs_op_delete_remote(vs_backend *b, const vs_config *cfg, const char *console, const char *rel);

#endif
