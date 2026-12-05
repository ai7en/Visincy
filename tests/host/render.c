/* Host harness: renders the gfx module into a PPM with a software vita2d,
 * counts draw calls per frame. Usage: render out.ppm [font_level] */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vita2d.h"
#include "../../src/vita/gfx.h"

unsigned long host_draw_calls;
uint32_t host_fb[960 * 544];

static void blend(int x, int y, unsigned c, float extra)
{
    uint32_t *d;
    float a = ((c >> 24) & 255) / 255.f * extra;
    int r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255, dr, dg, db;
    if (x < 0 || y < 0 || x >= 960 || y >= 544) return;
    d = &host_fb[y * 960 + x];
    dr = *d & 255; dg = (*d >> 8) & 255; db = (*d >> 16) & 255;
    dr = (int)(r * a + dr * (1 - a)); dg = (int)(g * a + dg * (1 - a)); db = (int)(b * a + db * (1 - a));
    *d = 0xFF000000u | (db << 16) | (dg << 8) | dr;
}
vita2d_texture *vita2d_create_empty_texture(unsigned w, unsigned h)
{
    vita2d_texture *t = calloc(1, sizeof *t);
    t->w = w; t->h = h; t->data = calloc(w * h, 4);
    return t;
}
void *vita2d_texture_get_datap(const vita2d_texture *t) { return t->data; }
unsigned vita2d_texture_get_stride(const vita2d_texture *t) { return t->w * 4; }
unsigned vita2d_texture_get_width(const vita2d_texture *t) { return t->w; }
void vita2d_texture_set_filters(vita2d_texture *t, int a, int b) { (void)t; (void)a; (void)b; }
void vita2d_free_texture(vita2d_texture *t) { free(t->data); free(t); }
vita2d_texture *vita2d_load_PNG_file(const char *f) { (void)f; return NULL; }
void vita2d_draw_texture_tint_part_scale(const vita2d_texture *t, float x, float y, float tx, float ty,
                                         float tw, float th, float sx, float sy, unsigned c)
{
    int ox, oy, W = (int)(tw * sx + 0.5f), H = (int)(th * sy + 0.5f);
    host_draw_calls++;
    for (oy = 0; oy < H; oy++)
        for (ox = 0; ox < W; ox++) {
            int u = (int)(tx + ox / sx), v = (int)(ty + oy / sy);
            uint32_t p;
            unsigned tint = c, m;
            float a;
            if (u >= t->w || v >= t->h) continue;
            p = t->data[v * t->w + u];
            a = ((p >> 24) & 255) / 255.f;
            m = ((((p & 255) * (tint & 255)) / 255)) | (((((p >> 8) & 255) * ((tint >> 8) & 255)) / 255) << 8) |
                (((((p >> 16) & 255) * ((tint >> 16) & 255)) / 255) << 16) | (255u << 24);
            blend((int)x + ox, (int)y + oy, m, a * ((tint >> 24) & 255) / 255.f);
        }
}
void vita2d_draw_texture_tint_scale(const vita2d_texture *t, float x, float y, float sx, float sy, unsigned c)
{
    vita2d_draw_texture_tint_part_scale(t, x, y, 0, 0, (float)t->w, (float)t->h, sx, sy, c);
}
void vita2d_draw_rectangle(float x, float y, float w, float h, unsigned c)
{
    int i, j;
    host_draw_calls++;
    for (j = 0; j < (int)h; j++) for (i = 0; i < (int)w; i++) blend((int)x + i, (int)y + j, c, 1.f);
}
void vita2d_draw_line(float x0, float y0, float x1, float y1, unsigned c)
{
    int n = (int)fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)), i;
    host_draw_calls++;
    for (i = 0; i <= n; i++) blend((int)(x0 + (x1 - x0) * i / n), (int)(y0 + (y1 - y0) * i / n), c, 1.f);
}
void vita2d_draw_fill_circle(float x, float y, float r, unsigned c)
{
    int i, j;
    host_draw_calls++;
    for (j = -(int)r; j <= (int)r; j++) for (i = -(int)r; i <= (int)r; i++)
        if (i * i + j * j <= r * r) blend((int)x + i, (int)y + j, c, 1.f);
}
vita2d_pgf *vita2d_load_default_pgf(void) { return calloc(1, sizeof(vita2d_pgf)); }
void vita2d_free_pgf(vita2d_pgf *p) { free(p); }
int vita2d_pgf_text_width(vita2d_pgf *p, float s, const char *t) { (void)p; return (int)(strlen(t) * 9 * s); }
void vita2d_pgf_draw_text(vita2d_pgf *p, int x, int y, unsigned c, float s, const char *t)
{ /* text stand-in: little bars so layout is visible */
    int i, n = (int)strlen(t), w = (int)(8 * s), h = (int)(12 * s);
    (void)p;
    if ((c >> 24) < 200) return; /* skip shadow */
    for (i = 0; i < n; i++) if (t[i] != ' ') {
        int a, b;
        for (b = 0; b < h; b++) for (a = 0; a < w - 2; a++) blend(x + i * (int)(9 * s) + a, y - h + b, c, 0.75f);
    }
}

int main(int argc, char **argv)
{
    int i, lvl = argc > 2 ? atoi(argv[2]) : 1;
    unsigned long frame_calls[2];
    FILE *f;
    static const gfx_hint H[] = {{GH_CROSS, "Open"}, {GH_SQUARE, "Device folder"}, {GH_TRIANGLE, "Reset folder"},
                                 {GH_SELECT, "Add console"}, {GH_LR, "Refresh"}, {GH_START, "Settings"}};
    gfx_init();
    gfx_set_font(lvl);
    gfx_set_footer_rows(gfx_hints_rows(H, 6));
    printf("footer rows: %d\n", gfx_hints_rows(H, 6));
    for (int pass = 0; pass < 2; pass++) { /* pass 0 builds the slice cache */
        host_draw_calls = 0;
        gfx_background(4000);
        {
            int x = gfx_L.hdr_x, y = gfx_L.hdr_y, w = gfx_L.hdr_w, h = gfx_L.hdr_h;
            gfx_panel(x, y, w, h, 20);
            gfx_text_fit(x + 22, y + 10 + (int)(20 * gfx_L.scale), COL_TXT, gfx_L.scale * 1.12f, w - 44, "Consoles");
            gfx_text_fit(x + 22, y + 32 + (int)(20 * gfx_L.scale), COL_DIM, gfx_L.scale * 0.85f, w - 44, "WebDAV | cloud: GameRoms | device: ux0:Roms");
        }
        gfx_panel(gfx_L.list_x, gfx_L.list_y, gfx_L.list_w, gfx_L.list_h, 24);
        for (i = 0; i < gfx_L.rows; i++) {
            int top = gfx_L.list_y + gfx_L.pad + i * gfx_L.row_h, b = gfx_baseline(top, gfx_L.row_h, gfx_L.scale);
            char nm[32];
            if (i == 2) gfx_pill_selected(gfx_L.list_x + gfx_L.pad, top, gfx_L.list_w - 2 * gfx_L.pad, gfx_L.row_h - 3);
            gfx_rrect_outline(gfx_L.list_x + 28, top + 4, gfx_L.row_h - 12, gfx_L.row_h - 12, 5, GFX_RGBA(255, 255, 255, 150));
            if (i % 3 == 0) gfx_rrect(gfx_L.list_x + 31, top + 7, gfx_L.row_h - 18, gfx_L.row_h - 18, 3, COL_ACCENT);
            gfx_circle(gfx_L.list_x + 70, top + gfx_L.row_h / 2 - 2, 5, i % 2 ? COL_OK : COL_DEV);
            snprintf(nm, sizeof nm, "Game %d.zip", i);
            gfx_text(gfx_L.list_x + 90, b, COL_TXT, gfx_L.scale, nm);
        }
        gfx_scrollbar(gfx_L.list_x + gfx_L.list_w - 11, gfx_L.list_y + 14, gfx_L.list_h - 28, 60, 5, gfx_L.rows);
        gfx_hints_draw(H, 6);
        /* popup on top, like the busy dialog */
        if (argc > 3) { frame_calls[pass] = host_draw_calls; if (pass == 0) memset(host_fb, 0, sizeof host_fb); continue; }
        vita2d_draw_rectangle(0, 0, 960, 544, GFX_RGBA(6, 4, 20, 150));
        gfx_panel_strong(160, 180, 640, 170, 30);
        gfx_progress(188, 260, 584, 14, 0.4f);
        frame_calls[pass] = host_draw_calls;
        if (pass == 0) memset(host_fb, 0, sizeof host_fb);
    }
    printf("font level %d: rows=%d  draw calls per frame (steady state): %lu\n", lvl, gfx_L.rows, frame_calls[1]);
    f = fopen(argv[1], "wb");
    fprintf(f, "P6\n960 544\n255\n");
    for (i = 0; i < 960 * 544; i++) { fputc(host_fb[i] & 255, f); fputc((host_fb[i] >> 8) & 255, f); fputc((host_fb[i] >> 16) & 255, f); }
    fclose(f);
    return 0;
}
