#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../src/core/config.h"
#include "../src/core/games.h"
#include "../src/core/ops.h"
#include "../src/core/vs_util.h"

vs_backend *mock_backend_new(const char *root);

static int checks;
#define CHECK(c)                                                                            \
    do {                                                                                    \
        checks++;                                                                           \
        if (!(c)) {                                                                         \
            fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);                    \
            exit(1);                                                                        \
        }                                                                                   \
    } while (0)

static char T[512];

static void wfile(const char *path, size_t size)
{
    FILE *f;
    vs_mkdirs_parent(path);
    f = fopen(path, "wb");
    CHECK(f);
    while (size--)
        fputc('x', f);
    fclose(f);
}

static int exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

static void test_util(void)
{
    char o[64];
    CHECK(vs_path_safe("game.zip"));
    CHECK(vs_path_safe("sub/game.zip"));
    CHECK(!vs_path_safe(""));
    CHECK(!vs_path_safe("/etc/passwd"));
    CHECK(!vs_path_safe("../x"));
    CHECK(!vs_path_safe("a/../../x"));
    CHECK(!vs_path_safe("a//b"));
    CHECK(!vs_path_safe("a/"));
    CHECK(!vs_path_safe("ux0:/x"));
    CHECK(!vs_path_safe("a\\b"));
    vs_join(o, sizeof o, "ux0:Roms", "psx");
    CHECK(!strcmp(o, "ux0:Roms/psx"));
    vs_join(o, sizeof o, "ux0:Roms/", "/psx");
    CHECK(!strcmp(o, "ux0:Roms/psx"));
    vs_fmt_size(1536, o, sizeof o);
    CHECK(!strcmp(o, "1.5 KB"));
}

static void test_config(void)
{
    vs_config c, d;
    char cfgp[600], out[256];

    vs_config_defaults(&c);
    CHECK(!strcmp(c.local_root, "ux0:Roms"));
    CHECK(!strcmp(c.cloud_root, "GameRoms"));
    CHECK(c.font_size == 1);

    vs_config_local_dir(&c, "psx", out, sizeof out);
    CHECK(!strcmp(out, "ux0:Roms/psx"));

    CHECK(vs_config_set_console_path(&c, "psx", "ux0:/data/RetroArch/roms/psx/") == 0);
    vs_config_local_dir(&c, "psx", out, sizeof out);
    CHECK(!strcmp(out, "ux0:/data/RetroArch/roms/psx")); /* trailing slash stripped */
    vs_config_local_dir(&c, "snes", out, sizeof out);
    CHECK(!strcmp(out, "ux0:Roms/snes")); /* others keep the default */

    CHECK(vs_config_set_console_path(&c, "../evil", "x") == -1);

    c.backend = VS_BACKEND_SMB;
    c.font_size = 3;
    snprintf(c.smb_url, sizeof c.smb_url, "smb://nas/roms");
    snprintf(c.dav_pass, sizeof c.dav_pass, "p=ss word");
    snprintf(cfgp, sizeof cfgp, "%s/cfg/config.ini", T);
    CHECK(vs_config_save(&c, cfgp) == 0);
    CHECK(vs_config_load(&d, cfgp) == 0);
    CHECK(d.backend == VS_BACKEND_SMB);
    CHECK(d.font_size == 3);
    CHECK(!strcmp(d.smb_url, "smb://nas/roms"));
    CHECK(!strcmp(d.dav_pass, "p=ss word")); /* '=' and spaces in values survive */
    CHECK(!strcmp(vs_config_custom_path(&d, "psx"), "ux0:/data/RetroArch/roms/psx"));

    /* reset to default removes the override from the file */
    vs_config_set_console_path(&d, "psx", "");
    CHECK(vs_config_save(&d, cfgp) == 0);
    CHECK(vs_config_load(&c, cfgp) == 0);
    CHECK(!strcmp(vs_config_custom_path(&c, "psx"), ""));

    /* out-of-range font size is clamped */
    {
        FILE *f = fopen(cfgp, "w");
        fputs("[general]\nfont_size=99\n", f);
        fclose(f);
        CHECK(vs_config_load(&c, cfgp) == 0 && c.font_size == 3);
        f = fopen(cfgp, "w");
        fputs("[general]\nfont_size=-4\n", f);
        fclose(f);
        CHECK(vs_config_load(&c, cfgp) == 0 && c.font_size == 0);
    }

    CHECK(vs_config_load(&c, "/nonexistent/config.ini") == -1);
    CHECK(!strcmp(c.local_root, "ux0:Roms"));
}

static int cancel_cb(void *ud, int64_t d, int64_t t)
{
    (void)ud;
    (void)t;
    return d > 0;
}

static void test_sync(void)
{
    char cloud[600], local[600], custom[600], p[1100];
    vs_config cfg;
    vs_backend *b;
    vs_file *lf, *rf;
    vs_game *g;
    int nl, nr, ng, i;
    char(*names)[64];
    int nn;

    snprintf(cloud, sizeof cloud, "%s/cloud", T);
    snprintf(local, sizeof local, "%s/roms", T);
    snprintf(custom, sizeof custom, "%s/retroarch_psx", T);

    vs_config_defaults(&cfg);
    snprintf(cfg.local_root, sizeof cfg.local_root, "%s", local);
    vs_config_set_console_path(&cfg, "psx", custom); /* custom folder for psx only */

    b = mock_backend_new(cloud);

    /* cloud: psx/a.bin(10) psx/b.bin(20) psx/sub/c.bin(5) snes/x.sfc(7) */
    snprintf(p, sizeof p, "%s/GameRoms/psx/a.bin", cloud), wfile(p, 10);
    snprintf(p, sizeof p, "%s/GameRoms/psx/b.bin", cloud), wfile(p, 20);
    snprintf(p, sizeof p, "%s/GameRoms/psx/sub/c.bin", cloud), wfile(p, 5);
    snprintf(p, sizeof p, "%s/GameRoms/psx/.hidden", cloud), wfile(p, 1);
    snprintf(p, sizeof p, "%s/GameRoms/snes/x.sfc", cloud), wfile(p, 7);
    /* device (custom dir for psx): a.bin same, b.bin different size, d.bin only here */
    snprintf(p, sizeof p, "%s/a.bin", custom), wfile(p, 10);
    snprintf(p, sizeof p, "%s/b.bin", custom), wfile(p, 21);
    snprintf(p, sizeof p, "%s/d.bin", custom), wfile(p, 3);

    CHECK(vs_list_remote_consoles(b, cfg.cloud_root, &names, &nn) == 0);
    CHECK(nn == 2 && !strcmp(names[0], "psx") && !strcmp(names[1], "snes"));
    free(names);

    CHECK(vs_scan_remote(b, cfg.cloud_root, "psx", &rf, &nr) == 0);
    CHECK(nr == 3); /* .hidden skipped, sub/c.bin included */
    vs_config_local_dir(&cfg, "psx", p, sizeof p);
    CHECK(!strcmp(p, custom));
    CHECK(vs_scan_local(p, &lf, &nl) == 0);
    CHECK(nl == 3);

    CHECK(vs_diff(lf, nl, rf, nr, &g, &ng) == 0);
    CHECK(ng == 4);
    for (i = 0; i < ng; i++) {
        if (!strcmp(g[i].rel, "a.bin"))
            CHECK(g[i].status == VS_SYNCED);
        if (!strcmp(g[i].rel, "b.bin"))
            CHECK(g[i].status == VS_DIFFER);
        if (!strcmp(g[i].rel, "d.bin"))
            CHECK(g[i].status == VS_DEVICE_ONLY);
        if (!strcmp(g[i].rel, "sub/c.bin"))
            CHECK(g[i].status == VS_CLOUD_ONLY);
    }
    free(lf);
    free(rf);
    free(g);

    /* download into the custom folder, creating the subdirectory */
    CHECK(vs_op_download(b, &cfg, "psx", "sub/c.bin", NULL, NULL) == 0);
    snprintf(p, sizeof p, "%s/sub/c.bin", custom);
    CHECK(exists(p));
    snprintf(p, sizeof p, "%s/sub/c.bin.part", custom);
    CHECK(!exists(p));
    /* snes has no override -> goes to <local_root>/snes */
    CHECK(vs_op_download(b, &cfg, "snes", "x.sfc", NULL, NULL) == 0);
    snprintf(p, sizeof p, "%s/snes/x.sfc", local);
    CHECK(exists(p));

    /* differing file is overwritten by the cloud version */
    CHECK(vs_op_download(b, &cfg, "psx", "b.bin", NULL, NULL) == 0);
    snprintf(p, sizeof p, "%s/b.bin", custom);
    {
        struct stat st;
        CHECK(stat(p, &st) == 0 && st.st_size == 20);
    }

    /* upload device-only file */
    CHECK(vs_op_upload(b, &cfg, "psx", "d.bin", NULL, NULL) == 0);
    snprintf(p, sizeof p, "%s/GameRoms/psx/d.bin", cloud);
    CHECK(exists(p));

    /* cancelled download leaves no partial file and no target */
    snprintf(p, sizeof p, "%s/GameRoms/psx/big.bin", cloud), wfile(p, 100000);
    CHECK(vs_op_download(b, &cfg, "psx", "big.bin", cancel_cb, NULL) == VS_ERR_CANCELLED);
    snprintf(p, sizeof p, "%s/big.bin", custom);
    CHECK(!exists(p));
    snprintf(p, sizeof p, "%s/big.bin.part", custom);
    CHECK(!exists(p));

    /* deletes */
    CHECK(vs_op_delete_local(&cfg, "psx", "d.bin") == 0);
    snprintf(p, sizeof p, "%s/d.bin", custom);
    CHECK(!exists(p));
    CHECK(vs_op_delete_remote(b, &cfg, "psx", "d.bin") == 0);
    snprintf(p, sizeof p, "%s/GameRoms/psx/d.bin", cloud);
    CHECK(!exists(p));

    /* path traversal is refused on every operation */
    CHECK(vs_op_download(b, &cfg, "psx", "../../evil", NULL, NULL) < 0);
    CHECK(vs_op_download(b, &cfg, "../x", "a.bin", NULL, NULL) < 0);
    CHECK(vs_op_upload(b, &cfg, "psx", "../a.bin", NULL, NULL) < 0);
    CHECK(vs_op_delete_local(&cfg, "psx", "/etc/passwd") < 0);
    CHECK(vs_op_delete_remote(b, &cfg, "psx", "a/../../b") < 0);

    /* missing cloud folder = empty, not an error */
    CHECK(vs_scan_remote(b, cfg.cloud_root, "nes", &rf, &nr) == 0 && nr == 0);
    free(rf);

    b->close(b->ctx);
    free(b);
}

int main(int argc, char **argv)
{
    char cmd[700];
    snprintf(T, sizeof T, "%s", argc > 1 ? argv[1] : "/tmp/visincy_test");
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", T);
    CHECK(system(cmd) == 0);
    CHECK(vs_mkdirs(T) == 0);

    test_util();
    test_config();
    test_sync();
    printf("OK: %d checks passed\n", checks);
    return 0;
}
