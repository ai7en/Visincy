/* Visincy - manual ROM sync between a cloud (WebDAV / SMB) and the Vita.
 * UI: vita2d + PGF font. Network jobs run in a worker thread.
 * NOT compiled in the authoring sandbox (no VitaSDK) - see README. */
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>
#include <curl/curl.h>
#include <dirent.h>
#include <sys/stat.h>

#include "../core/config.h"
#include "../core/games.h"
#include "../core/ops.h"
#include "../core/vs_util.h"
#include "backend_factory.h"
#include "gfx.h"
#include "ime.h"

#define CONFIG_PATH "ux0:data/Visincy/config.ini"

/* newlib heap for the app (malloc). Game lists + 128KB I/O buffers are small. */
int _newlib_heap_size_user = 96 * 1024 * 1024;

#define COL_BG GFX_RGBA(9, 7, 30, 255)

static vs_config cfg;
static vs_backend *backend; /* touched only by the worker thread (or when idle) */

enum { SC_CONSOLES, SC_GAMES, SC_SETTINGS };
enum { POP_NONE, POP_ACTIONS, POP_CONFIRM, POP_CONSOLE };
enum { A_DOWNLOAD, A_UPLOAD, A_DEL_LOCAL, A_DEL_CLOUD, A_DEL_BOTH };
enum { J_REFRESH, J_SCAN, J_ACTION };

static int screen = SC_CONSOLES;

/* ---- data shown by the UI ---- */
static char consoles[128][64];
static int ncon, con_cur, con_scroll;
static char cur_console[64];
static vs_game *games;
static int ngames, g_cur, g_scroll;
static unsigned char *g_sel;
static char toast[256];
static uint64_t toast_until;

/* ---- popup ---- */
static struct {
    int kind, n, cur;
    char title[96];
    char items[10][40];
    int pending_action;
} pop;

/* ---- worker job ---- */
static struct {
    pthread_t th;
    volatile int busy, finished, cancel;
    volatile int64_t done, total;
    pthread_mutex_t mu;
    char msg[200];
    int kind, action;
    int *idx, nidx;
    char console[64];
    /* results */
    char (*r_con)[64];
    int r_ncon;
    vs_game *r_games;
    int r_ngames;
    char err[200];
} job = {.mu = PTHREAD_MUTEX_INITIALIZER};

/* ---- folder picker ---- */
static struct {
    int active;
    char cur[256]; /* "" = list of partitions */
    char names[256][96];
    int n, sel, scroll;
    char target_console[64]; /* "" = local ROM root */
} pick;

static uint64_t now_ms(void)
{
    return sceKernelGetProcessTimeWide() / 1000;
}

static void set_toast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(toast, sizeof toast, fmt, ap);
    va_end(ap);
    toast_until = now_ms() + 4000;
}

static void set_msg(const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&job.mu);
    va_start(ap, fmt);
    vsnprintf(job.msg, sizeof job.msg, fmt, ap);
    va_end(ap);
    pthread_mutex_unlock(&job.mu);
}

static void txt(int x, int y, unsigned int col, const char *fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    gfx_text(x, y, col, gfx_L.scale, b);
}

/* ================= networking init ================= */

static void net_init(void)
{
    static char pool[1024 * 1024];
    SceNetInitParam p = {pool, sizeof pool, 0};
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    sceNetInit(&p);
    sceNetCtlInit();
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

/* ================= worker ================= */

static int progress(void *ud, int64_t d, int64_t t)
{
    (void)ud;
    job.done = d;
    job.total = t;
    return job.cancel;
}

static void add_unique(char (*arr)[64], int *n, int max, const char *name)
{
    int i;
    if (!vs_console_name_ok(name))
        return;
    for (i = 0; i < *n; i++)
        if (!strcmp(arr[i], name))
            return;
    if (*n < max)
        snprintf(arr[(*n)++], 64, "%s", name);
}

static int cmp64(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static int ensure_backend(void)
{
    char err[160];
    if (backend)
        return 0;
    backend = vs_backend_open(&cfg, err, sizeof err);
    if (!backend) {
        snprintf(job.err, sizeof job.err, "%s", err);
        return -1;
    }
    return 0;
}

static int do_scan(const char *console)
{
    vs_file *lf = NULL, *rf = NULL;
    int nl = 0, nr = 0, rc;
    char dir[512];

    set_msg("Scanning %s...", console);
    vs_config_local_dir(&cfg, console, dir, sizeof dir);
    vs_scan_local(dir, &lf, &nl);
    rc = vs_scan_remote(backend, cfg.cloud_root, console, &rf, &nr);
    if (rc != 0) {
        snprintf(job.err, sizeof job.err, "Cloud listing failed (%d)", rc);
        free(lf);
        free(rf);
        return rc;
    }
    rc = vs_diff(lf, nl, rf, nr, &job.r_games, &job.r_ngames);
    free(lf);
    free(rf);
    return rc;
}

static int status_applies(int action, vs_status s)
{
    switch (action) {
    case A_DOWNLOAD:
        return s == VS_CLOUD_ONLY || s == VS_DIFFER;
    case A_UPLOAD:
        return s == VS_DEVICE_ONLY || s == VS_DIFFER;
    case A_DEL_LOCAL:
        return s != VS_CLOUD_ONLY;
    case A_DEL_CLOUD:
        return s != VS_DEVICE_ONLY;
    default:
        return 1;
    }
}

static void *worker(void *arg)
{
    (void)arg;
    job.err[0] = 0;
    job.r_con = NULL;
    job.r_games = NULL;
    job.r_ncon = job.r_ngames = 0;

    if (ensure_backend() != 0)
        goto done;

    if (job.kind == J_REFRESH) {
        char(*rc_names)[64] = NULL, (*lc_names)[64] = NULL;
        int nrc = 0, nlc = 0, i, rc;
        char(*all)[64] = calloc(128, 64);

        set_msg("Connecting to %s...", backend->name);
        rc = vs_list_remote_consoles(backend, cfg.cloud_root, &rc_names, &nrc);
        if (rc != 0) {
            snprintf(job.err, sizeof job.err, "Cannot list '%s' on the cloud (%d)", cfg.cloud_root,
                     rc);
            /* drop the connection so the next try reconnects */
            backend->close(backend->ctx);
            free(backend);
            backend = NULL;
        }
        vs_list_local_consoles(cfg.local_root, &lc_names, &nlc);
        for (i = 0; i < nrc; i++)
            add_unique(all, &job.r_ncon, 128, rc_names[i]);
        for (i = 0; i < nlc; i++)
            add_unique(all, &job.r_ncon, 128, lc_names[i]);
        for (i = 0; i < cfg.nconsoles; i++)
            add_unique(all, &job.r_ncon, 128, cfg.consoles[i].name);
        qsort(all, (size_t)job.r_ncon, 64, cmp64);
        job.r_con = all;
        free(rc_names);
        free(lc_names);
    } else if (job.kind == J_SCAN) {
        do_scan(job.console);
    } else if (job.kind == J_ACTION) {
        int i, ok = 0, fail = 0, skipped = 0;
        vs_game *cur = games; /* read-only snapshot, UI is blocked while busy */
        for (i = 0; i < job.nidx && !job.cancel; i++) {
            const vs_game *g = &cur[job.idx[i]];
            int rc = 0;
            if (!status_applies(job.action, g->status)) {
                skipped++;
                continue;
            }
            job.done = job.total = 0;
            set_msg("[%d/%d] %s", i + 1, job.nidx, g->rel);
            switch (job.action) {
            case A_DOWNLOAD:
                rc = vs_op_download(backend, &cfg, job.console, g->rel, progress, NULL);
                break;
            case A_UPLOAD:
                rc = vs_op_upload(backend, &cfg, job.console, g->rel, progress, NULL);
                break;
            case A_DEL_LOCAL:
                rc = vs_op_delete_local(&cfg, job.console, g->rel);
                break;
            case A_DEL_CLOUD:
                rc = vs_op_delete_remote(backend, &cfg, job.console, g->rel);
                break;
            case A_DEL_BOTH:
                if (g->status != VS_CLOUD_ONLY)
                    rc = vs_op_delete_local(&cfg, job.console, g->rel);
                if (rc == 0 && g->status != VS_DEVICE_ONLY)
                    rc = vs_op_delete_remote(backend, &cfg, job.console, g->rel);
                break;
            }
            if (rc == 0)
                ok++;
            else if (rc != VS_ERR_CANCELLED) {
                fail++;
                snprintf(job.err, sizeof job.err, "%s: error %d", g->rel, rc);
            }
        }
        if (job.cancel)
            snprintf(job.err, sizeof job.err, "Cancelled (%d done)", ok);
        else if (fail)
            snprintf(job.err + strlen(job.err), sizeof job.err - strlen(job.err), " | ok %d, failed %d",
                     ok, fail);
        else
            snprintf(job.err, sizeof job.err, "Done: %d ok, %d skipped", ok, skipped);
        do_scan(job.console); /* refresh statuses */
    }
done:
    job.finished = 1;
    job.busy = 0;
    return NULL;
}

static void start_job(int kind, int action)
{
    pthread_attr_t at;
    if (job.busy)
        return;
    job.kind = kind;
    job.action = action;
    job.cancel = 0;
    job.done = job.total = 0;
    job.finished = 0;
    job.busy = 1;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024); /* TLS handshake needs a big stack */
    if (pthread_create(&job.th, &at, worker, NULL) != 0) {
        job.busy = 0;
        set_toast("Cannot start worker thread");
    }
    pthread_attr_destroy(&at);
}

static void job_apply(void)
{
    pthread_join(job.th, NULL);
    job.finished = 0;
    if (job.kind == J_REFRESH) {
        if (job.r_con) {
            memcpy(consoles, job.r_con, (size_t)job.r_ncon * 64);
            ncon = job.r_ncon;
            free(job.r_con);
            job.r_con = NULL;
        }
        if (con_cur >= ncon)
            con_cur = ncon ? ncon - 1 : 0;
    } else {
        if (job.r_games || job.r_ngames == 0) {
            free(games);
            free(g_sel);
            games = job.r_games;
            ngames = job.r_ngames;
            g_sel = calloc((size_t)(ngames ? ngames : 1), 1);
            if (g_cur >= ngames)
                g_cur = ngames ? ngames - 1 : 0;
            job.r_games = NULL;
        }
        free(job.idx);
        job.idx = NULL;
    }
    if (job.err[0])
        set_toast("%s", job.err);
}

/* ================= folder picker ================= */

static void pick_load(void)
{
    pick.n = 0;
    pick.sel = pick.scroll = 0;
    if (!pick.cur[0]) {
        const char *parts[] = {"ux0:/", "uma0:/", "imc0:/", "grw0:/", "ur0:/"};
        int i;
        for (i = 0; i < 5; i++) {
            DIR *d = opendir(parts[i]);
            if (d) {
                closedir(d);
                snprintf(pick.names[pick.n++], sizeof pick.names[0], "%s", parts[i]);
            }
        }
        return;
    }
    {
        DIR *d = opendir(pick.cur);
        struct dirent *e;
        if (d) {
            while ((e = readdir(d)) != NULL && pick.n < 256) {
                char full[512];
                struct stat st;
                if (e->d_name[0] == '.')
                    continue;
                vs_join(full, sizeof full, pick.cur, e->d_name);
                if (stat(full, &st) == 0 && S_ISDIR(st.st_mode))
                    snprintf(pick.names[pick.n++], sizeof pick.names[0], "%s", e->d_name);
            }
            closedir(d);
        }
        {
            int i, j;
            char tmp[96];
            for (i = 0; i < pick.n; i++)
                for (j = i + 1; j < pick.n; j++)
                    if (strcmp(pick.names[i], pick.names[j]) > 0) {
                        strcpy(tmp, pick.names[i]);
                        strcpy(pick.names[i], pick.names[j]);
                        strcpy(pick.names[j], tmp);
                    }
        }
    }
}

static void pick_open(const char *start, const char *console)
{
    pick.active = 1;
    snprintf(pick.target_console, sizeof pick.target_console, "%s", console);
    snprintf(pick.cur, sizeof pick.cur, "%s", start && *start ? start : "ux0:/");
    pick_load();
}

static void pick_up(void)
{
    char *sl;
    vs_strip_trailing_slash(pick.cur);
    sl = strrchr(pick.cur, '/');
    if (!sl) {
        pick.cur[0] = 0; /* "ux0:" -> partition list */
    } else {
        *sl = 0;
        if (!pick.cur[0] || pick.cur[strlen(pick.cur) - 1] == ':')
            strncat(pick.cur, "/", sizeof pick.cur - strlen(pick.cur) - 1);
    }
    pick_load();
}

static void pick_finish(void)
{
    char path[256];
    snprintf(path, sizeof path, "%s", pick.cur);
    vs_strip_trailing_slash(path);
    if (!pick.cur[0])
        return; /* partition list: nothing to choose */
    if (pick.target_console[0]) {
        vs_config_set_console_path(&cfg, pick.target_console, path);
        set_toast("%s -> %s", pick.target_console, path);
    } else {
        snprintf(cfg.local_root, sizeof cfg.local_root, "%s", path);
        set_toast("ROM root: %s", path);
    }
    vs_config_save(&cfg, CONFIG_PATH);
    pick.active = 0;
}

/* ================= input ================= */

static unsigned int btn_old, btn_now, btn_press;
static uint64_t rep_next;

static void input_poll(void)
{
    SceCtrlData pad;
    unsigned int held;
    memset(&pad, 0, sizeof pad);
    sceCtrlPeekBufferPositive(0, &pad, 1);
    btn_now = pad.buttons;
    btn_press = btn_now & ~btn_old;
    /* auto-repeat for up/down */
    held = btn_now & (SCE_CTRL_UP | SCE_CTRL_DOWN);
    if (held && (btn_old & held) == held) {
        if (now_ms() >= rep_next) {
            btn_press |= held;
            rep_next = now_ms() + 70;
        }
    } else if (held) {
        rep_next = now_ms() + 350;
    }
    btn_old = btn_now;
}

static int move_cursor(int *cur, int *scroll, int n)
{
    int rows = gfx_L.rows;
    if (btn_press & SCE_CTRL_DOWN && *cur < n - 1)
        (*cur)++;
    if (btn_press & SCE_CTRL_UP && *cur > 0)
        (*cur)--;
    if (btn_press & SCE_CTRL_RTRIGGER)
        *cur = (*cur + rows < n) ? *cur + rows : (n ? n - 1 : 0);
    if (btn_press & SCE_CTRL_LTRIGGER)
        *cur = (*cur - rows > 0) ? *cur - rows : 0;
    if (*scroll > n - rows) /* font size may have changed the number of rows */
        *scroll = n - rows;
    if (*scroll < 0)
        *scroll = 0;
    if (*cur < *scroll)
        *scroll = *cur;
    if (*cur >= *scroll + rows)
        *scroll = *cur - rows + 1;
    return 0;
}

/* ================= popups ================= */

static void popup_actions(void)
{
    pop.kind = POP_ACTIONS;
    pop.cur = 0;
    pop.n = 0;
    snprintf(pop.title, sizeof pop.title, "Actions");
    strcpy(pop.items[pop.n++], "Download (cloud -> device)");
    strcpy(pop.items[pop.n++], "Upload (device -> cloud)");
    strcpy(pop.items[pop.n++], "Delete from device");
    strcpy(pop.items[pop.n++], "Delete from cloud");
    strcpy(pop.items[pop.n++], "Delete everywhere");
    strcpy(pop.items[pop.n++], "Select all cloud-only");
    strcpy(pop.items[pop.n++], "Select all device-only");
    strcpy(pop.items[pop.n++], "Select all differing");
    strcpy(pop.items[pop.n++], "Clear selection");
}

static void run_action(int action)
{
    int i, n = 0;
    if (!ngames)
        return;
    job.idx = malloc((size_t)ngames * sizeof(int));
    for (i = 0; i < ngames; i++)
        if (g_sel[i])
            job.idx[n++] = i;
    if (n == 0)
        job.idx[n++] = g_cur;
    job.nidx = n;
    snprintf(job.console, sizeof job.console, "%s", cur_console);
    start_job(J_ACTION, action);
}

static void select_status(vs_status s)
{
    int i;
    for (i = 0; i < ngames; i++)
        g_sel[i] = games[i].status == s;
}

static void popup_handle(void)
{
    if (btn_press & SCE_CTRL_CIRCLE) {
        pop.kind = POP_NONE;
        return;
    }
    if (btn_press & SCE_CTRL_DOWN && pop.cur < pop.n - 1)
        pop.cur++;
    if (btn_press & SCE_CTRL_UP && pop.cur > 0)
        pop.cur--;
    if (!(btn_press & SCE_CTRL_CROSS))
        return;

    if (pop.kind == POP_ACTIONS) {
        int c = pop.cur;
        if (c >= A_DEL_LOCAL && c <= A_DEL_BOTH) {
            int sel = 0, i;
            for (i = 0; i < ngames; i++)
                sel += g_sel[i];
            pop.pending_action = c;
            pop.kind = POP_CONFIRM;
            pop.cur = 1; /* default = No */
            pop.n = 2;
            snprintf(pop.title, sizeof pop.title, "Delete %d file(s)? This cannot be undone.",
                     sel ? sel : 1);
            strcpy(pop.items[0], "Yes, delete");
            strcpy(pop.items[1], "No");
            return;
        }
        pop.kind = POP_NONE;
        if (c <= A_UPLOAD)
            run_action(c);
        else if (c == 5)
            select_status(VS_CLOUD_ONLY);
        else if (c == 6)
            select_status(VS_DEVICE_ONLY);
        else if (c == 7)
            select_status(VS_DIFFER);
        else
            memset(g_sel, 0, (size_t)ngames);
    } else if (pop.kind == POP_CONFIRM) {
        int yes = pop.cur == 0, act = pop.pending_action;
        pop.kind = POP_NONE;
        if (yes)
            run_action(act);
    } else if (pop.kind == POP_CONSOLE) {
        /* reserved */
        pop.kind = POP_NONE;
    }
}

/* ================= screens ================= */


static unsigned int status_col(vs_status s)
{
    switch (s) {
    case VS_SYNCED:
        return COL_OK;
    case VS_CLOUD_ONLY:
        return COL_CLOUD;
    case VS_DEVICE_ONLY:
        return COL_DEV;
    default:
        return COL_DIFF;
    }
}

#define RX (gfx_L.list_x + gfx_L.pad)
#define RW (gfx_L.list_w - 2 * gfx_L.pad)

static int row_top(int i)
{
    return gfx_L.list_y + gfx_L.pad + i * gfx_L.row_h;
}

static int base(int top)
{
    return gfx_baseline(top, gfx_L.row_h, gfx_L.scale);
}

static void list_panel(void)
{
    gfx_panel(gfx_L.list_x, gfx_L.list_y, gfx_L.list_w, gfx_L.list_h, 24);
}

static void row_pill(int top)
{
    gfx_pill_selected(RX, top, RW, gfx_L.row_h - 3);
}

static void list_scrollbar(int total, int first)
{
    gfx_scrollbar(gfx_L.list_x + gfx_L.list_w - 11, gfx_L.list_y + gfx_L.pad + 4,
                  gfx_L.list_h - 2 * gfx_L.pad - 8, total, first, gfx_L.rows);
}

static void header(const char *title, const char *sub)
{
    int x = gfx_L.hdr_x, y = gfx_L.hdr_y, w = gfx_L.hdr_w, h = gfx_L.hdr_h;
    int ty = y + 10 + (int)(20 * gfx_L.scale);
    gfx_panel(x, y, w, h, 20);
    gfx_text_fit(x + 22, ty, COL_TXT, gfx_L.scale * 1.12f, w - 44, title);
    gfx_text_fit(x + 22, ty + (int)(22 * gfx_L.scale), COL_DIM, gfx_L.scale * 0.85f, w - 44, sub);
}

static const gfx_hint H_CONSOLES[] = {{GH_CROSS, "Open"}, {GH_SQUARE, "Device folder"},
                                      {GH_TRIANGLE, "Reset folder"}, {GH_SELECT, "Add console"},
                                      {GH_LR, "Refresh"}, {GH_START, "Settings"}};
static const gfx_hint H_GAMES[] = {{GH_CROSS, "Actions"}, {GH_SQUARE, "Select"}, {GH_LR, "Rescan"},
                                   {GH_CIRCLE, "Back"}};
static const gfx_hint H_SETTINGS[] = {{GH_CROSS, "Change"}, {GH_DPAD_LR, "Font size"},
                                      {GH_CIRCLE, "Save & back"}};
static const gfx_hint H_PICKER[] = {{GH_CROSS, "Open"}, {GH_CIRCLE, "Up"}, {GH_TRIANGLE, "New folder"},
                                    {GH_START, "Use this folder"}};

/* hints for whatever is on screen right now */
static int current_hints(const gfx_hint **h)
{
    if (pick.active) {
        *h = H_PICKER;
        return (int)(sizeof H_PICKER / sizeof *H_PICKER);
    }
    if (screen == SC_GAMES) {
        *h = H_GAMES;
        return (int)(sizeof H_GAMES / sizeof *H_GAMES);
    }
    if (screen == SC_SETTINGS) {
        *h = H_SETTINGS;
        return (int)(sizeof H_SETTINGS / sizeof *H_SETTINGS);
    }
    *h = H_CONSOLES;
    return (int)(sizeof H_CONSOLES / sizeof *H_CONSOLES);
}

static void footer_draw(void)
{
    const gfx_hint *h;
    int n = current_hints(&h);
    gfx_hints_draw(h, n);
}

static void draw_consoles(void)
{
    int i, rx = RX, rw = RW, col2 = rx + rw * 30 / 100;
    char sub[300];
    snprintf(sub, sizeof sub, "%s   |   cloud: %s   |   device: %s",
             backend ? backend->name : (cfg.backend == VS_BACKEND_SMB ? "SMB" : "WebDAV"),
             cfg.cloud_root, cfg.local_root);
    header("Consoles", sub);
    list_panel();
    for (i = con_scroll; i < ncon && i < con_scroll + gfx_L.rows; i++) {
        int top = row_top(i - con_scroll), b = base(top);
        const char *custom = vs_config_custom_path(&cfg, consoles[i]);
        char dir[300];
        if (i == con_cur)
            row_pill(top);
        vs_config_local_dir(&cfg, consoles[i], dir, sizeof dir);
        gfx_text_fit(rx + 20, b, COL_TXT, gfx_L.scale, col2 - rx - 46, consoles[i]);
        if (custom[0]) /* dot = custom device folder */
            gfx_circle(col2 - 18, top + gfx_L.row_h / 2 - 2, 4, COL_ACCENT);
        gfx_text_fit(col2, b, COL_DIM, gfx_L.scale * 0.9f, rx + rw - 28 - col2, dir);
    }
    if (!ncon)
        gfx_text(rx + 20, base(row_top(0)), COL_DIM, gfx_L.scale * 0.9f,
                 "No consoles found. Open Settings (START) or add one (SELECT).");
    list_scrollbar(ncon, con_scroll);
    footer_draw();
}

static void draw_games(void)
{
    int i, sel = 0, rx = RX, rw = RW, right = RX + RW - 28;
    float sc = gfx_L.scale, sm = sc * 0.9f;
    int stat_w = gfx_text_w(sm, "device only") + 8, size_w = gfx_text_w(sm, "1023.9 GB") + 8;
    int cb = gfx_L.row_h - 12, name_x, size_r;
    char sub[400], dir[300];

    if (cb < 12)
        cb = 12;
    name_x = rx + 18 + cb + 32;
    size_r = right - stat_w - 14;
    vs_config_local_dir(&cfg, cur_console, dir, sizeof dir);
    for (i = 0; i < ngames; i++)
        sel += g_sel[i];
    snprintf(sub, sizeof sub, "device: %s%s   |   %d files, %d selected", dir,
             vs_config_custom_path(&cfg, cur_console)[0] ? " (custom)" : "", ngames, sel);
    header(cur_console, sub);
    list_panel();
    for (i = g_scroll; i < ngames && i < g_scroll + gfx_L.rows; i++) {
        int top = row_top(i - g_scroll), b = base(top), cy = top + (gfx_L.row_h - 3 - cb) / 2;
        char szs[24];
        int64_t s = games[i].local_size >= 0 ? games[i].local_size : games[i].remote_size;
        unsigned scol = status_col(games[i].status);
        vs_fmt_size(s, szs, sizeof szs);
        if (i == g_cur)
            row_pill(top);
        gfx_rrect_outline(rx + 18, cy, cb, cb, 5, GFX_RGBA(255, 255, 255, 150));
        if (g_sel[i])
            gfx_rrect(rx + 21, cy + 3, cb - 6, cb - 6, 3, COL_ACCENT);
        gfx_circle(rx + 18 + cb + 14, top + gfx_L.row_h / 2 - 2, 5, scol);
        gfx_text_fit(name_x, b, COL_TXT, sc, size_r - size_w - 16 - name_x, games[i].rel);
        gfx_text(size_r - gfx_text_w(sm, szs), b, COL_DIM, sm, szs);
        gfx_text(right - stat_w, b, scol, sm, vs_status_label(games[i].status));
    }
    if (!ngames)
        gfx_text(rx + 20, base(row_top(0)), COL_DIM, sc * 0.9f, "Empty on both sides.");
    list_scrollbar(ngames, g_scroll);
    footer_draw();
}

enum { S_FONT, S_BACKEND, S_DAV_URL, S_DAV_USER, S_DAV_PASS, S_DAV_INSEC, S_SMB_URL, S_SMB_USER,
       S_SMB_PASS, S_LOCAL_ROOT, S_CLOUD_ROOT, S_COUNT };
static int set_cur, set_scroll;

static void settings_label(int i, char *label, size_t ln, char *val, size_t vn)
{
    static const char *L[] = {"Font size", "Cloud type", "WebDAV URL", "WebDAV user", "WebDAV password",
                              "Accept invalid TLS cert", "SMB URL (smb://host/share)", "SMB user",
                              "SMB password", "Device ROM root folder", "Cloud root folder"};
    snprintf(label, ln, "%s", L[i]);
    val[0] = 0;
    switch (i) {
    case S_FONT:
        snprintf(val, vn, "<  %s  >", gfx_font_name(cfg.font_size));
        break;
    case S_BACKEND:
        snprintf(val, vn, "%s", cfg.backend == VS_BACKEND_SMB ? "SMB share" : "WebDAV");
        break;
    case S_DAV_URL:
        snprintf(val, vn, "%s", cfg.dav_url);
        break;
    case S_DAV_USER:
        snprintf(val, vn, "%s", cfg.dav_user);
        break;
    case S_DAV_PASS:
        snprintf(val, vn, "%s", cfg.dav_pass[0] ? "********" : "");
        break;
    case S_DAV_INSEC:
        snprintf(val, vn, "%s", cfg.dav_insecure ? "yes (unsafe)" : "no");
        break;
    case S_SMB_URL:
        snprintf(val, vn, "%s", cfg.smb_url);
        break;
    case S_SMB_USER:
        snprintf(val, vn, "%s", cfg.smb_user);
        break;
    case S_SMB_PASS:
        snprintf(val, vn, "%s", cfg.smb_pass[0] ? "********" : "");
        break;
    case S_LOCAL_ROOT:
        snprintf(val, vn, "%s", cfg.local_root);
        break;
    case S_CLOUD_ROOT:
        snprintf(val, vn, "%s", cfg.cloud_root);
        break;
    }
}

static void edit_str(const char *title, char *dst, size_t n, int pw)
{
    char buf[300];
    if (ime_text(title, dst, buf, sizeof buf, pw))
        snprintf(dst, n, "%s", buf);
}

static void close_backend(void)
{
    if (backend) {
        backend->close(backend->ctx);
        free(backend);
        backend = NULL;
    }
}

static void settings_activate(void)
{
    switch (set_cur) {
    case S_FONT:
        cfg.font_size = (cfg.font_size + 1) % GFX_FONT_LEVELS;
        gfx_set_font(cfg.font_size);
        break;
    case S_BACKEND:
        cfg.backend = cfg.backend == VS_BACKEND_SMB ? VS_BACKEND_WEBDAV : VS_BACKEND_SMB;
        break;
    case S_DAV_URL:
        edit_str("WebDAV URL, e.g. https://dav.example.com/remote.php/webdav", cfg.dav_url,
                 sizeof cfg.dav_url, 0);
        break;
    case S_DAV_USER:
        edit_str("WebDAV user", cfg.dav_user, sizeof cfg.dav_user, 0);
        break;
    case S_DAV_PASS:
        edit_str("WebDAV password (app password recommended)", cfg.dav_pass, sizeof cfg.dav_pass, 1);
        break;
    case S_DAV_INSEC:
        cfg.dav_insecure = !cfg.dav_insecure;
        break;
    case S_SMB_URL:
        edit_str("SMB URL: smb://host/share[/dir]", cfg.smb_url, sizeof cfg.smb_url, 0);
        break;
    case S_SMB_USER:
        edit_str("SMB user", cfg.smb_user, sizeof cfg.smb_user, 0);
        break;
    case S_SMB_PASS:
        edit_str("SMB password", cfg.smb_pass, sizeof cfg.smb_pass, 1);
        break;
    case S_LOCAL_ROOT:
        pick_open(cfg.local_root, "");
        break;
    case S_CLOUD_ROOT:
        edit_str("Cloud root folder", cfg.cloud_root, sizeof cfg.cloud_root, 0);
        vs_strip_trailing_slash(cfg.cloud_root);
        break;
    }
}

static void draw_settings(void)
{
    int i, rx = RX, rw = RW, vx = rx + rw * 38 / 100;
    header("Settings", "Config: " CONFIG_PATH);
    list_panel();
    for (i = set_scroll; i < S_COUNT && i < set_scroll + gfx_L.rows; i++) {
        int top = row_top(i - set_scroll), b = base(top);
        char l[64], v[300];
        settings_label(i, l, sizeof l, v, sizeof v);
        if (i == set_cur)
            row_pill(top);
        gfx_text_fit(rx + 20, b, COL_TXT, gfx_L.scale, vx - rx - 36, l);
        gfx_text_fit(vx, b, i == set_cur ? COL_TXT : COL_DIM, gfx_L.scale * 0.95f, rx + rw - 28 - vx, v);
    }
    list_scrollbar(S_COUNT, set_scroll);
    footer_draw();
}

static void draw_popup(void)
{
    int i, rh = gfx_L.row_h, w = 600, tb = (int)(40 + 20 * gfx_L.scale);
    int h = tb + 8 + pop.n * rh + 14, x = (960 - w) / 2, y = (544 - h) / 2;
    vita2d_draw_rectangle(0, 0, 960, 544, GFX_RGBA(6, 4, 20, 150));
    gfx_panel_strong(x, y, w, h, 26);
    gfx_text_fit(x + 26, y + 20 + (int)(16 * gfx_L.scale), COL_ACCENT, gfx_L.scale * 1.05f, w - 52,
                 pop.title);
    for (i = 0; i < pop.n; i++) {
        int top = y + tb + 8 + i * rh;
        if (i == pop.cur)
            gfx_pill_selected(x + 12, top, w - 24, rh - 3);
        gfx_text_fit(x + 32, gfx_baseline(top, rh, gfx_L.scale), COL_TXT, gfx_L.scale, w - 64,
                     pop.items[i]);
    }
}

static void draw_picker(void)
{
    int i, rx = RX, rw = RW;
    header(pick.target_console[0] ? "Pick device folder for this console" : "Pick device ROM root",
           pick.cur[0] ? pick.cur : "(partitions)");
    list_panel();
    for (i = pick.scroll; i < pick.n && i < pick.scroll + gfx_L.rows; i++) {
        int top = row_top(i - pick.scroll), b = base(top), cy = top + gfx_L.row_h / 2 - 2;
        if (i == pick.sel)
            row_pill(top);
        gfx_rrect(rx + 20, cy - 8, 11, 6, 3, COL_DEV); /* folder glyph */
        gfx_rrect(rx + 20, cy - 4, 22, 14, 4, COL_DEV);
        gfx_text_fit(rx + 54, b, COL_TXT, gfx_L.scale, rw - 54 - 30, pick.names[i]);
    }
    if (!pick.n)
        gfx_text(rx + 20, base(row_top(0)), COL_DIM, gfx_L.scale * 0.9f,
                 "(no subfolders)    START selects the current folder");
    list_scrollbar(pick.n, pick.scroll);
    footer_draw();
}

static void picker_input(void)
{
    move_cursor(&pick.sel, &pick.scroll, pick.n);
    if ((btn_press & SCE_CTRL_CROSS) && pick.n) {
        char next[512];
        if (!pick.cur[0])
            snprintf(next, sizeof next, "%s", pick.names[pick.sel]);
        else
            vs_join(next, sizeof next, pick.cur, pick.names[pick.sel]);
        snprintf(pick.cur, sizeof pick.cur, "%s", next);
        pick_load();
    }
    if (btn_press & SCE_CTRL_CIRCLE) {
        if (!pick.cur[0])
            pick.active = 0;
        else
            pick_up();
    }
    if ((btn_press & SCE_CTRL_TRIANGLE) && pick.cur[0]) {
        char name[96], path[512];
        if (ime_text("New folder name", "", name, sizeof name, 0) && vs_path_safe(name) &&
            !strchr(name, '/')) {
            vs_join(path, sizeof path, pick.cur, name);
            vs_mkdirs(path);
            pick_load();
        }
    }
    if (btn_press & SCE_CTRL_START)
        pick_finish();
}

/* ================= main ================= */

static void open_console(int i)
{
    if (i < 0 || i >= ncon)
        return;
    snprintf(cur_console, sizeof cur_console, "%s", consoles[i]);
    snprintf(job.console, sizeof job.console, "%s", cur_console);
    g_cur = g_scroll = 0;
    screen = SC_GAMES;
    start_job(J_SCAN, 0);
}

static void handle_consoles(void)
{
    move_cursor(&con_cur, &con_scroll, ncon);
    if (btn_press & SCE_CTRL_CROSS)
        open_console(con_cur);
    if ((btn_press & SCE_CTRL_SQUARE) && ncon) {
        char start[300];
        vs_config_local_dir(&cfg, consoles[con_cur], start, sizeof start);
        pick_open(start, consoles[con_cur]);
    }
    if ((btn_press & SCE_CTRL_TRIANGLE) && ncon) {
        vs_config_set_console_path(&cfg, consoles[con_cur], "");
        vs_config_save(&cfg, CONFIG_PATH);
        set_toast("%s: default folder restored", consoles[con_cur]);
    }
    if (btn_press & SCE_CTRL_SELECT) {
        char name[64];
        if (ime_text("New console folder name (e.g. psx, snes, gba)", "", name, sizeof name, 0) &&
            vs_console_name_ok(name)) {
            add_unique(consoles, &ncon, 128, name);
            qsort(consoles, (size_t)ncon, 64, cmp64);
        }
    }
    if ((btn_now & SCE_CTRL_LTRIGGER) && (btn_press & SCE_CTRL_RTRIGGER))
        start_job(J_REFRESH, 0);
    if (btn_press & SCE_CTRL_START)
        screen = SC_SETTINGS;
}

static void handle_games(void)
{
    move_cursor(&g_cur, &g_scroll, ngames);
    if ((btn_press & SCE_CTRL_SQUARE) && ngames)
        g_sel[g_cur] = !g_sel[g_cur];
    if ((btn_press & SCE_CTRL_CROSS) && ngames)
        popup_actions();
    if ((btn_now & SCE_CTRL_LTRIGGER) && (btn_press & SCE_CTRL_RTRIGGER)) {
        snprintf(job.console, sizeof job.console, "%s", cur_console);
        start_job(J_SCAN, 0);
    }
    if (btn_press & SCE_CTRL_CIRCLE) {
        screen = SC_CONSOLES;
        free(games);
        free(g_sel);
        games = NULL;
        g_sel = NULL;
        ngames = 0;
    }
}

static void handle_settings(void)
{
    move_cursor(&set_cur, &set_scroll, S_COUNT);
    if (set_cur == S_FONT) {
        if ((btn_press & SCE_CTRL_LEFT) && cfg.font_size > 0)
            gfx_set_font(--cfg.font_size);
        if ((btn_press & SCE_CTRL_RIGHT) && cfg.font_size < GFX_FONT_LEVELS - 1)
            gfx_set_font(++cfg.font_size);
    }
    if (btn_press & SCE_CTRL_CROSS)
        settings_activate();
    if (btn_press & (SCE_CTRL_CIRCLE | SCE_CTRL_START)) {
        vs_config_save(&cfg, CONFIG_PATH);
        close_backend(); /* settings may have changed: reconnect */
        screen = SC_CONSOLES;
        start_job(J_REFRESH, 0);
    }
}

static void draw_busy(void)
{
    char m[200];
    float sc = gfx_L.scale;
    int w = 640, h = 130 + (int)(36 * sc), x = 160, y = (544 - h) / 2;
    int bx = x + 28, bw = w - 56, by = y + 30 + (int)(28 * sc);
    pthread_mutex_lock(&job.mu);
    snprintf(m, sizeof m, "%s", job.msg);
    pthread_mutex_unlock(&job.mu);
    vita2d_draw_rectangle(0, 0, 960, 544, GFX_RGBA(6, 4, 20, 150));
    gfx_panel_strong(x, y, w, h, 30);
    gfx_text_fit(bx, y + 20 + (int)(18 * sc), COL_TXT, sc, bw, m);
    if (job.total > 0) {
        char a[24], b[24], line[96];
        gfx_progress(bx, by, bw, 14, (float)job.done / (float)job.total);
        vs_fmt_size(job.done, a, sizeof a);
        vs_fmt_size(job.total, b, sizeof b);
        snprintf(line, sizeof line, "%s / %s    (O: cancel)", a, b);
        gfx_text(bx, by + 24 + (int)(14 * sc), COL_DIM, sc * 0.9f, line);
    } else {
        int pos = (int)((now_ms() / 3) % (uint64_t)(bw - 90));
        gfx_rrect(bx, by, bw, 14, 7, GFX_RGBA(255, 255, 255, 36));
        gfx_rrect_grad(bx + pos, by, 90, 14, 7, GFX_RGBA(120, 235, 255, 235), GFX_RGBA(170, 120, 255, 235));
        gfx_text(bx, by + 24 + (int)(14 * sc), COL_DIM, sc * 0.9f, "Please wait...    (O: cancel)");
    }
}

int main(void)
{
    vita2d_init_advanced(4 * 1024 * 1024); /* bigger temp pool for vertices */
    vita2d_set_clear_color(COL_BG);
    gfx_init();
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    net_init();

    vs_config_defaults(&cfg);
    vs_config_load(&cfg, CONFIG_PATH);
    gfx_set_font(cfg.font_size);
    if ((cfg.backend == VS_BACKEND_WEBDAV && !cfg.dav_url[0]) ||
        (cfg.backend == VS_BACKEND_SMB && !cfg.smb_url[0])) {
        screen = SC_SETTINGS;
        set_toast("Welcome! Set up your cloud first.");
    } else {
        start_job(J_REFRESH, 0);
    }

    { /* splash: shown while the first network refresh already runs; any key skips */
        uint64_t t0 = now_ms();
        while (now_ms() - t0 < 1600) {
            input_poll();
            if (btn_press & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START))
                break;
            vita2d_start_drawing();
            vita2d_clear_screen();
            gfx_splash(now_ms() - t0);
            vita2d_end_drawing();
            vita2d_swap_buffers();
        }
    }

    for (;;) {
        {
            const gfx_hint *fh;
            int fn = current_hints(&fh);
            gfx_set_footer_rows(gfx_hints_rows(fh, fn)); /* wraps to 2 rows when needed */
        }
        input_poll();

        if (job.finished)
            job_apply();

        if (job.busy) {
            if (btn_press & SCE_CTRL_CIRCLE)
                job.cancel = 1;
        } else if (pick.active) {
            picker_input();
        } else if (pop.kind) {
            popup_handle();
        } else if (screen == SC_CONSOLES) {
            handle_consoles();
        } else if (screen == SC_GAMES) {
            handle_games();
        } else {
            handle_settings();
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        gfx_background(now_ms());
        if (pick.active)
            draw_picker();
        else if (screen == SC_CONSOLES)
            draw_consoles();
        else if (screen == SC_GAMES)
            draw_games();
        else
            draw_settings();
        if (pop.kind)
            draw_popup();
        if (job.busy)
            draw_busy();
        if (toast[0] && now_ms() < toast_until) {
            float ts = gfx_L.scale * 0.95f;
            int tw = gfx_text_w(ts, toast) + 56, th = (int)(18 + 22 * ts), tx, ty;
            if (tw > 920)
                tw = 920;
            tx = (960 - tw) / 2;
            ty = gfx_L.foot_y - th - 12;
            gfx_panel_strong(tx, ty, tw, th, th / 2);
            gfx_text_fit(tx + 28, ty + th / 2 + (int)(6 * ts), COL_TXT, ts, tw - 56, toast);
        }
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }
    return 0;
}
