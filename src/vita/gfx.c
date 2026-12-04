/* Rendering helpers: see gfx.h. Written against the vita2d public API
 * (vita2d_draw_rectangle, vita2d_draw_fill_circle, vita2d_draw_line,
 * vita2d_pgf_*, vita2d_create_empty_texture, vita2d_draw_texture_tint_scale). */
#include "gfx.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vita2d.h>

gfx_layout gfx_L;

static vita2d_pgf *pgf;
static vita2d_texture *blob_tex; /* soft radial falloff, tinted at draw time */
static vita2d_texture *logo_tex; /* app0:assets/logo.png (optional) */
static int font_level = 1;

static const float k_scale[GFX_FONT_LEVELS] = {0.82f, 1.0f, 1.2f, 1.45f};
static const char *k_font_name[GFX_FONT_LEVELS] = {"Small", "Medium", "Large", "Extra large"};

/* ------------------------------------------------------------ colour utils */

static unsigned ch(unsigned c, int shift) { return (c >> shift) & 0xFF; }

static unsigned lerp_col(unsigned a, unsigned b, float t)
{
    if (t < 0.f)
        t = 0.f;
    if (t > 1.f)
        t = 1.f;
    return GFX_RGBA((int)(ch(a, 0) + (ch(b, 0) - (int)ch(a, 0)) * t),
                    (int)(ch(a, 8) + (ch(b, 8) - (int)ch(a, 8)) * t),
                    (int)(ch(a, 16) + (ch(b, 16) - (int)ch(a, 16)) * t),
                    (int)(ch(a, 24) + (ch(b, 24) - (int)ch(a, 24)) * t));
}

static unsigned scale_alpha(unsigned c, float f)
{
    return GFX_RGBA((int)ch(c, 0), (int)ch(c, 8), (int)ch(c, 16), (int)(ch(c, 24) * f));
}

static void span(int x, int y, int w, int h, unsigned col)
{
    if (w > 0 && h > 0 && ch(col, 24) > 0)
        vita2d_draw_rectangle((float)x, (float)y, (float)w, (float)h, col);
}

/* --------------------------------------------------------------- layout */

static void relayout(void)
{
    float s = k_scale[font_level];
    gfx_L.scale = s;
    gfx_L.row_h = (int)(10 + 16 * s + 0.5f);
    gfx_L.hdr_x = 14;
    gfx_L.hdr_y = 12;
    gfx_L.hdr_w = 932;
    gfx_L.hdr_h = 20 + (int)(40 * s);
    gfx_L.foot_h = 34;
    gfx_L.foot_y = 544 - 12 - gfx_L.foot_h;
    gfx_L.list_x = 14;
    gfx_L.list_w = 932;
    gfx_L.pad = 10;
    gfx_L.list_y = gfx_L.hdr_y + gfx_L.hdr_h + 10;
    gfx_L.list_h = gfx_L.foot_y - 10 - gfx_L.list_y;
    gfx_L.rows = (gfx_L.list_h - 2 * gfx_L.pad) / gfx_L.row_h;
    if (gfx_L.rows < 1)
        gfx_L.rows = 1;
}

void gfx_set_font(int level)
{
    if (level < 0)
        level = 0;
    if (level >= GFX_FONT_LEVELS)
        level = GFX_FONT_LEVELS - 1;
    font_level = level;
    relayout();
}

const char *gfx_font_name(int level)
{
    if (level < 0 || level >= GFX_FONT_LEVELS)
        level = 1;
    return k_font_name[level];
}

/* ------------------------------------------------------------------ init */

static void make_blob(void)
{
    const int N = 128;
    int x, y;
    blob_tex = vita2d_create_empty_texture(N, N);
    if (!blob_tex)
        return;
    {
        uint32_t *px = vita2d_texture_get_datap(blob_tex);
        int stride = vita2d_texture_get_stride(blob_tex) / 4;
        for (y = 0; y < N; y++)
            for (x = 0; x < N; x++) {
                float dx = (x + 0.5f - N / 2) / (N / 2), dy = (y + 0.5f - N / 2) / (N / 2);
                float d = sqrtf(dx * dx + dy * dy), a = 1.f - d;
                if (a < 0.f)
                    a = 0.f;
                a = a * a * (3.f - 2.f * a); /* smoothstep falloff = soft glow */
                px[y * stride + x] = GFX_RGBA(255, 255, 255, (int)(a * 255.f));
            }
    }
    vita2d_texture_set_filters(blob_tex, SCE_GXM_TEXTURE_FILTER_LINEAR,
                               SCE_GXM_TEXTURE_FILTER_LINEAR);
}

void gfx_init(void)
{
    pgf = vita2d_load_default_pgf();
    make_blob();
    logo_tex = vita2d_load_PNG_file("app0:assets/logo.png");
    if (logo_tex)
        vita2d_texture_set_filters(logo_tex, SCE_GXM_TEXTURE_FILTER_LINEAR,
                                   SCE_GXM_TEXTURE_FILTER_LINEAR);
    relayout();
}

void gfx_shutdown(void)
{
    if (blob_tex)
        vita2d_free_texture(blob_tex);
    if (logo_tex)
        vita2d_free_texture(logo_tex);
    if (pgf)
        vita2d_free_pgf(pgf);
    blob_tex = logo_tex = NULL;
    pgf = NULL;
}

/* ------------------------------------------------------------------ text */

int gfx_text_w(float scale, const char *s)
{
    return vita2d_pgf_text_width(pgf, scale, s);
}

void gfx_text(int x, int y, unsigned col, float scale, const char *s)
{
    vita2d_pgf_draw_text(pgf, x + 1, y + 1, GFX_RGBA(0, 0, 8, 120), scale, s); /* soft shadow */
    vita2d_pgf_draw_text(pgf, x, y, col, scale, s);
}

void gfx_text_fit(int x, int y, unsigned col, float scale, int maxw, const char *s)
{
    char b[640];
    int w, ell, n;

    snprintf(b, sizeof b, "%s", s);
    w = gfx_text_w(scale, b);
    if (w <= maxw) {
        gfx_text(x, y, col, scale, b);
        return;
    }
    ell = gfx_text_w(scale, "...");
    n = (int)strlen(b);
    n = (int)(n * (float)(maxw - ell) / (float)w); /* first guess, then refine */
    if (n < 0)
        n = 0;
    if (n > (int)strlen(b))
        n = (int)strlen(b);
    b[n] = 0;
    while (n > 0 && gfx_text_w(scale, b) > maxw - ell) {
        b[--n] = 0;
    }
    while (n > 0 && (((unsigned char)b[n - 1]) & 0xC0) == 0x80) /* do not cut UTF-8 */
        b[--n] = 0;
    if (n > 0 && ((unsigned char)b[n - 1]) >= 0xC0)
        b[--n] = 0;
    strncat(b, "...", sizeof b - strlen(b) - 1);
    gfx_text(x, y, col, scale, b);
}

void gfx_text_center(int cx, int y, unsigned col, float scale, const char *s)
{
    gfx_text(cx - gfx_text_w(scale, s) / 2, y, col, scale, s);
}

int gfx_baseline(int top, int row_h, float scale)
{
    return top + row_h / 2 + (int)(6.f * scale + 0.5f);
}

/* ---------------------------------------------------------------- shapes */

/* Rounded rectangle with a vertical colour gradient and anti-aliased corners.
 * The body is drawn without overlaps, so translucent colours stay uniform. */
void gfx_rrect_grad(int x, int y, int w, int h, int r, unsigned ct, unsigned cb)
{
    int i, yy, band, mid;

    if (w <= 0 || h <= 0)
        return;
    if (r * 2 > h)
        r = h / 2;
    if (r * 2 > w)
        r = w / 2;
    if (r < 1) {
        span(x, y, w, h, ct == cb ? ct : lerp_col(ct, cb, 0.5f));
        return;
    }
    for (i = 0; i < r; i++) {
        float dy = r - i - 0.5f;
        float insf = r - sqrtf((float)r * r - dy * dy);
        int fl = (int)insf, ins = fl + 1;
        float cov = 1.f - (insf - fl);
        int k;
        for (k = 0; k < 2; k++) {
            int row = k ? y + h - 1 - i : y + i;
            float t = h > 1 ? (float)(row - y) / (float)(h - 1) : 0.f;
            unsigned col = ct == cb ? ct : lerp_col(ct, cb, t);
            span(x + ins, row, w - 2 * ins, 1, col);
            span(x + fl, row, 1, 1, scale_alpha(col, cov)); /* AA edge pixels */
            span(x + w - 1 - fl, row, 1, 1, scale_alpha(col, cov));
        }
    }
    mid = h - 2 * r;
    if (ct == cb) {
        span(x, y + r, w, mid, ct);
        return;
    }
    band = mid / 40 + 2;
    for (yy = 0; yy < mid; yy += band) {
        int bh = yy + band > mid ? mid - yy : band;
        float t = (float)(r + yy + bh / 2) / (float)(h - 1);
        span(x, y + r + yy, w, bh, lerp_col(ct, cb, t));
    }
}

void gfx_rrect(int x, int y, int w, int h, int r, unsigned col)
{
    gfx_rrect_grad(x, y, w, h, r, col, col);
}

void gfx_rrect_outline(int x, int y, int w, int h, int r, unsigned col)
{
    int i, prev;

    if (w <= 1 || h <= 1)
        return;
    if (r * 2 > h)
        r = h / 2;
    if (r * 2 > w)
        r = w / 2;
    span(x + r, y, w - 2 * r, 1, col);
    span(x + r, y + h - 1, w - 2 * r, 1, col);
    span(x, y + r, 1, h - 2 * r, col);
    span(x + w - 1, y + r, 1, h - 2 * r, col);
    prev = r;
    for (i = 0; i < r; i++) {
        float dy = r - i - 0.5f;
        int a = (int)(r - sqrtf((float)r * r - dy * dy));
        int len = prev - a;
        if (len < 1)
            len = 1;
        span(x + a, y + i, len, 1, col);
        span(x + w - a - len, y + i, len, 1, col);
        span(x + a, y + h - 1 - i, len, 1, col);
        span(x + w - a - len, y + h - 1 - i, len, 1, col);
        prev = a;
    }
}

void gfx_circle(int cx, int cy, int r, unsigned col)
{
    vita2d_draw_fill_circle((float)cx, (float)cy, (float)r, col);
}

/* ----------------------------------------------------------------- glass */

static void glass(int x, int y, int w, int h, int r, int tint_a, int white_top, int white_bot)
{
    int k, sheen_h;

    for (k = 4; k >= 1; k--) /* soft drop shadow */
        gfx_rrect(x - k, y - k + 5, w + 2 * k, h + 2 * k, r + k, GFX_RGBA(0, 0, 12, 12));
    gfx_rrect(x, y, w, h, r, GFX_RGBA(10, 8, 34, tint_a)); /* acrylic tint: keeps text legible */
    gfx_rrect_grad(x, y, w, h, r, GFX_RGBA(255, 255, 255, white_top),
                   GFX_RGBA(150, 170, 255, white_bot));
    sheen_h = h / 3 > 46 ? 46 : h / 3;
    if (sheen_h > 6)
        gfx_rrect_grad(x + 3, y + 2, w - 6, sheen_h, r > 4 ? r - 3 : r, GFX_RGBA(255, 255, 255, 38),
                       GFX_RGBA(255, 255, 255, 0));
    gfx_rrect_outline(x, y, w, h, r, GFX_RGBA(255, 255, 255, 70));
}

void gfx_panel(int x, int y, int w, int h, int r)
{
    glass(x, y, w, h, r, 120, 34, 16);
}

void gfx_panel_strong(int x, int y, int w, int h, int r)
{
    glass(x, y, w, h, r, 205, 40, 22);
}

void gfx_pill_selected(int x, int y, int w, int h)
{
    int r = h / 2;
    gfx_rrect_grad(x, y, w, h, r, GFX_RGBA(110, 205, 255, 120), GFX_RGBA(150, 110, 255, 120));
    if (h > 10)
        gfx_rrect_grad(x + 2, y + 1, w - 4, h / 2, r > 3 ? r - 2 : r, GFX_RGBA(255, 255, 255, 50),
                       GFX_RGBA(255, 255, 255, 0));
    gfx_rrect_outline(x, y, w, h, r, GFX_RGBA(210, 235, 255, 170));
}

void gfx_scrollbar(int x, int y, int h, int total, int first, int visible)
{
    int th, ty;
    if (total <= visible || visible <= 0)
        return;
    gfx_rrect(x, y, 5, h, 2, GFX_RGBA(255, 255, 255, 30));
    th = h * visible / total;
    if (th < 18)
        th = 18;
    ty = y + (h - th) * first / (total - visible);
    gfx_rrect(x, ty, 5, th, 2, GFX_RGBA(190, 225, 255, 190));
}

void gfx_progress(int x, int y, int w, int h, float frac)
{
    int fw;
    if (frac < 0.f)
        frac = 0.f;
    if (frac > 1.f)
        frac = 1.f;
    gfx_rrect(x, y, w, h, h / 2, GFX_RGBA(255, 255, 255, 36));
    fw = (int)(w * frac);
    if (fw < h)
        fw = h; /* keep the pill shape even at 0% */
    gfx_rrect_grad(x, y, fw, h, h / 2, GFX_RGBA(120, 235, 255, 235), GFX_RGBA(170, 120, 255, 235));
    gfx_rrect_outline(x, y, w, h, h / 2, GFX_RGBA(255, 255, 255, 60));
}

/* ------------------------------------------------------------ background */

static void blob(float cx, float cy, float dw, float dh, unsigned col)
{
    if (!blob_tex)
        return;
    vita2d_draw_texture_tint_scale(blob_tex, cx - dw / 2, cy - dh / 2, dw / 128.f, dh / 128.f, col);
}

void gfx_background(uint64_t t_ms)
{
    const float t = (float)(t_ms % 3600000ull) / 1000.f;
    const unsigned top = GFX_RGBA(9, 7, 30, 255), mid = GFX_RGBA(31, 14, 68, 255),
                   bot = GFX_RGBA(10, 16, 50, 255);
    const float vy = 338.f; /* horizon of the retro grid */
    int i;

    for (i = 0; i < 17; i++) {
        float f = i / 16.f;
        unsigned c = f < 0.6f ? lerp_col(top, mid, f / 0.6f) : lerp_col(mid, bot, (f - 0.6f) / 0.4f);
        span(0, i * 32, 960, 33, c);
    }

    blob(150 + 120 * sinf(t * 0.17f), 120 + 60 * cosf(t * 0.13f), 620, 620, GFX_RGBA(50, 200, 255, 95));
    blob(810 + 100 * cosf(t * 0.12f), 170 + 70 * sinf(t * 0.15f), 660, 660, GFX_RGBA(255, 70, 190, 90));
    blob(480 + 220 * sinf(t * 0.09f), 330 + 40 * cosf(t * 0.11f), 760, 560, GFX_RGBA(130, 90, 255, 75));
    blob(480, 520, 900, 260, GFX_RGBA(255, 150, 70, 70)); /* low sun glow */

    /* retro perspective grid, drifting towards the viewer */
    {
        float phase = fmodf(t * 0.25f, 1.f);
        for (i = 0; i < 9; i++) {
            float k = (i + phase) / 9.f;
            float y = vy + (544.f - vy) * k * k;
            unsigned c = GFX_RGBA(150, 200, 255, (int)(14 + 40 * k));
            vita2d_draw_line(0, y, 960, y, c);
        }
        for (i = -10; i <= 10; i++)
            vita2d_draw_line(480, vy, 480 + i * 150.f, 544, GFX_RGBA(150, 200, 255, 26));
    }
}

void gfx_splash(uint64_t t_ms)
{
    float p = t_ms / 1000.f / 1.2f, e, a;
    int alpha, size;
    char sub[] = "ROM sync for PS Vita";

    if (p > 1.f)
        p = 1.f;
    e = 1.f - (1.f - p) * (1.f - p) * (1.f - p); /* ease-out */
    a = p * 1.4f > 1.f ? 1.f : p * 1.4f;
    alpha = (int)(255 * a);

    gfx_background(t_ms);
    size = (int)(190 * (0.88f + 0.12f * e));
    if (logo_tex) {
        float s = (float)size / (float)vita2d_texture_get_width(logo_tex);
        vita2d_draw_texture_tint_scale(logo_tex, 480.f - size / 2.f, 150.f - (size - 190) / 2.f, s, s,
                                       GFX_RGBA(255, 255, 255, alpha));
    } else {
        gfx_panel(480 - size / 2, 150, size, size, size / 4);
    }
    gfx_text_center(480, 400, GFX_RGBA(240, 244, 255, alpha), 1.9f, "Visincy");
    gfx_text_center(480, 436, GFX_RGBA(170, 180, 215, alpha), 0.95f, sub);
}
