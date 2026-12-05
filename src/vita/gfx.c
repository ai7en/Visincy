/* Rendering helpers: see gfx.h. Written against the vita2d public API
 * (vita2d_draw_rectangle, vita2d_draw_fill_circle, vita2d_draw_line,
 * vita2d_pgf_*, vita2d_create_empty_texture, vita2d_draw_texture_tint_scale). */
#include "gfx.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vita2d.h>

gfx_layout gfx_L;

static void free_slices(void);

static vita2d_pgf *pgf;
static vita2d_texture *blob_tex; /* soft radial falloff, tinted at draw time */
static vita2d_texture *logo_tex; /* app0:assets/logo.png (optional) */
static int font_level = 1;
static int foot_rows = 1;

static const float k_scale[GFX_FONT_LEVELS] = {0.82f, 1.0f, 1.2f, 1.45f};
static const char *k_font_name[GFX_FONT_LEVELS] = {"Small", "Medium", "Large", "Extra large"};

/* ------------------------------------------------------------ colour utils */

static int ch(unsigned c, int shift) { return (int)((c >> shift) & 0xFF); }

/* NOTE: all channel maths is signed; unsigned subtraction here once wrapped
 * around and painted bright bands where the gradient gets darker. */
static unsigned lerp_col(unsigned a, unsigned b, float t)
{
    if (t < 0.f)
        t = 0.f;
    if (t > 1.f)
        t = 1.f;
    return GFX_RGBA((int)(ch(a, 0) + (ch(b, 0) - ch(a, 0)) * t),
                    (int)(ch(a, 8) + (ch(b, 8) - ch(a, 8)) * t),
                    (int)(ch(a, 16) + (ch(b, 16) - ch(a, 16)) * t),
                    (int)(ch(a, 24) + (ch(b, 24) - ch(a, 24)) * t));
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
    gfx_L.foot_h = 10 + foot_rows * ((int)(20 * s * 0.85f + 0.5f) + 12);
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

void gfx_set_footer_rows(int rows)
{
    if (rows < 1)
        rows = 1;
    if (rows > 4)
        rows = 4;
    if (rows != foot_rows) {
        foot_rows = rows;
        relayout();
    }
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
    free_slices();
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

/* ---------------------------------------------------------------- shapes
 * Every rounded shape is drawn from a small pre-rendered 9-slice texture:
 * 4 corners + 4 edge strips + centre = 9 draw calls, independent of the
 * radius. (An earlier per-scanline version issued thousands of draw calls
 * per frame, which overflowed the GXM rings and corrupted the picture.) */

enum { K_SOLID, K_OUTLINE, K_PANEL, K_STRONG, K_PILL };
#define M_SHADOW 10

typedef struct {
    int kind, r, m;
    vita2d_texture *tex;
} slice;

static slice slices[64];
static int nslices;

static float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

/* straight-alpha "over": dst = src over dst; colours 0..255, alpha 0..1 */
static void over(float d[4], float sr, float sg, float sb, float sa)
{
    float oa = sa + d[3] * (1.f - sa);
    if (oa <= 0.f)
        return;
    d[0] = (sr * sa + d[0] * d[3] * (1.f - sa)) / oa;
    d[1] = (sg * sa + d[1] * d[3] * (1.f - sa)) / oa;
    d[2] = (sb * sa + d[2] * d[3] * (1.f - sa)) / oa;
    d[3] = oa;
}

static float sdf_rrect(float px, float py, float cx, float cy, float hs, float r)
{
    float qx = fabsf(px - cx) - (hs - r), qy = fabsf(py - cy) - (hs - r);
    float ax = qx > 0.f ? qx : 0.f, ay = qy > 0.f ? qy : 0.f;
    float inside = qx > qy ? qx : qy;
    return sqrtf(ax * ax + ay * ay) + (inside < 0.f ? inside : 0.f) - r;
}

static slice *get_slice(int kind, int r)
{
    int i, m, c, n, x, y;
    slice *s;
    uint32_t *px;
    int stride;

    for (i = 0; i < nslices; i++)
        if (slices[i].kind == kind && slices[i].r == r)
            return &slices[i];
    if (nslices >= 64)
        return NULL;
    m = (kind == K_PANEL || kind == K_STRONG) ? M_SHADOW : 0;
    c = r + m;
    n = 2 * c + 1;
    s = &slices[nslices];
    s->kind = kind;
    s->r = r;
    s->m = m;
    s->tex = vita2d_create_empty_texture(n, n);
    if (!s->tex)
        return NULL;
    px = vita2d_texture_get_datap(s->tex);
    stride = vita2d_texture_get_stride(s->tex) / 4;

    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            float d4[4] = {0.f, 0.f, 0.f, 0.f};
            float cx = n * 0.5f, hs = r + 0.5f;
            float fx = x + 0.5f, fy = y + 0.5f;
            float d = sdf_rrect(fx, fy, cx, cx, hs, (float)r);
            float cov = clamp01(0.5f - d);
            float t = clamp01((fy - m) / (2.f * r + 1.f));

            if (kind == K_SOLID) {
                over(d4, 255, 255, 255, cov);
            } else if (kind == K_OUTLINE) {
                over(d4, 255, 255, 255, clamp01(1.f - fabsf(d + 0.5f))); /* 1px ring */
            } else if (kind == K_PILL) {
                float rr = 110 + 40 * t, gg = 205 - 95 * t, bb = 255;
                over(d4, rr, gg, bb, 0.47f * cov);
                over(d4, 255, 255, 255, 0.20f * clamp01(1.f - t * 2.f) * cov);
                over(d4, 210, 235, 255, 0.67f * clamp01((d + 1.3f)) * cov);
            } else { /* K_PANEL / K_STRONG: shadow, acrylic tint, gradient, sheen, border */
                float tint = kind == K_STRONG ? 0.78f : 0.36f;
                float w0 = kind == K_STRONG ? 0.157f : 0.133f, w1 = kind == K_STRONG ? 0.086f : 0.063f;
                float ds = sdf_rrect(fx, fy - 4.f, cx, cx, hs, (float)r);
                float sh = 0.38f * expf(-(ds > 0.f ? ds * ds : 0.f) / 32.f);
                over(d4, 0, 0, 12, sh);
                {
                    float body[4] = {0.f, 0.f, 0.f, 0.f};
                    over(body, 10, 8, 34, tint);
                    over(body, 255 - 105 * t, 255 - 85 * t, 255, w0 + (w1 - w0) * t);
                    over(body, 255, 255, 255, 0.24f * clamp01(1.f - t * 2.f));
                    over(body, 255, 255, 255, 0.28f * clamp01(d + 1.3f));
                    /* composite body (alpha scaled by coverage) over the shadow */
                    over(d4, body[0], body[1], body[2], body[3] * cov);
                }
            }
            px[y * stride + x] = GFX_RGBA((int)(d4[0] + 0.5f), (int)(d4[1] + 0.5f), (int)(d4[2] + 0.5f),
                                          (int)(d4[3] * 255.f + 0.5f));
        }
    vita2d_texture_set_filters(s->tex, SCE_GXM_TEXTURE_FILTER_POINT, SCE_GXM_TEXTURE_FILTER_POINT);
    nslices++;
    return s;
}

static void free_slices(void)
{
    int i;
    for (i = 0; i < nslices; i++)
        vita2d_free_texture(slices[i].tex);
    nslices = 0;
}

static void draw_slice(int kind, int x, int y, int w, int h, int r, unsigned tint)
{
    slice *s;
    int m, c;
    vita2d_texture *t;

    if (w <= 0 || h <= 0)
        return;
    if (r * 2 > w)
        r = w / 2;
    if (r * 2 > h)
        r = h / 2;
    if (r < 1)
        r = 1;
    s = get_slice(kind, r);
    if (!s)
        return;
    t = s->tex;
    m = s->m;
    c = r + m;
#define PART(tx, ty, tw, th, dx, dy, sx, sy) \
    vita2d_draw_texture_tint_part_scale(t, (float)(dx), (float)(dy), (float)(tx), (float)(ty), \
                                        (float)(tw), (float)(th), (float)(sx), (float)(sy), tint)
    PART(0, 0, c, c, x - m, y - m, 1, 1);
    PART(c + 1, 0, c, c, x + w - r, y - m, 1, 1);
    PART(0, c + 1, c, c, x - m, y + h - r, 1, 1);
    PART(c + 1, c + 1, c, c, x + w - r, y + h - r, 1, 1);
    if (w - 2 * r > 0) {
        PART(c, 0, 1, c, x + r, y - m, w - 2 * r, 1);
        PART(c, c + 1, 1, c, x + r, y + h - r, w - 2 * r, 1);
    }
    if (h - 2 * r > 0) {
        PART(0, c, c, 1, x - m, y + r, 1, h - 2 * r);
        PART(c + 1, c, c, 1, x + w - r, y + r, 1, h - 2 * r);
    }
    if (w - 2 * r > 0 && h - 2 * r > 0)
        PART(c, c, 1, 1, x + r, y + r, w - 2 * r, h - 2 * r);
#undef PART
}

void gfx_rrect(int x, int y, int w, int h, int r, unsigned col)
{
    draw_slice(K_SOLID, x, y, w, h, r, col);
}

void gfx_rrect_grad(int x, int y, int w, int h, int r, unsigned ct, unsigned cb)
{
    gfx_rrect(x, y, w, h, r, lerp_col(ct, cb, 0.5f));
}

void gfx_rrect_outline(int x, int y, int w, int h, int r, unsigned col)
{
    draw_slice(K_OUTLINE, x, y, w, h, r, col);
}

void gfx_circle(int cx, int cy, int r, unsigned col)
{
    vita2d_draw_fill_circle((float)cx, (float)cy, (float)r, col);
}

void gfx_panel(int x, int y, int w, int h, int r)
{
    draw_slice(K_PANEL, x, y, w, h, r, GFX_RGBA(255, 255, 255, 255));
}

void gfx_panel_strong(int x, int y, int w, int h, int r)
{
    draw_slice(K_STRONG, x, y, w, h, r, GFX_RGBA(255, 255, 255, 255));
}

void gfx_pill_selected(int x, int y, int w, int h)
{
    draw_slice(K_PILL, x, y, w, h, h / 2, GFX_RGBA(255, 255, 255, 255));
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
    gfx_rrect(x, y, fw, h, h / 2, GFX_RGBA(130, 220, 255, 240));
    gfx_rrect_outline(x, y, w, h, h / 2, GFX_RGBA(255, 255, 255, 60));
}

/* ------------------------------------------------------------- hint bar */

static int hint_icon_h(void) { return (int)(20 * gfx_L.scale * 0.85f + 0.5f); }
static float hint_scale(void) { return gfx_L.scale * 0.85f; }

static const char *icon_text(gfx_icon i)
{
    switch (i) {
    case GH_START:
        return "START";
    case GH_SELECT:
        return "SELECT";
    case GH_LR:
        return "L + R";
    case GH_DPAD_LR:
        return "<  >";
    default:
        return NULL;
    }
}

static int hint_icon_w(gfx_icon i)
{
    const char *t = icon_text(i);
    return t ? gfx_text_w(hint_scale() * 0.8f, t) + hint_icon_h() : hint_icon_h();
}

static int hint_w(const gfx_hint *h)
{
    return hint_icon_w(h->icon) + 8 + gfx_text_w(hint_scale(), h->label);
}

#define HINT_GAP 26
#define HINT_PAD 24

int gfx_hints_rows(const gfx_hint *h, int n)
{
    int i, x = 0, rows = 1, avail = gfx_L.list_w - 2 * HINT_PAD;
    for (i = 0; i < n; i++) {
        int w = hint_w(&h[i]);
        if (x > 0 && x + w > avail) {
            rows++;
            x = 0;
        }
        x += w + HINT_GAP;
    }
    return rows;
}

static void line2(int x0, int y0, int x1, int y1, unsigned col)
{
    vita2d_draw_line((float)x0, (float)y0, (float)x1, (float)y1, col);
    vita2d_draw_line((float)x0 + 1, (float)y0, (float)x1 + 1, (float)y1, col); /* 2px stroke */
}

static void draw_icon(gfx_icon ic, int x, int y, int ih)
{
    const char *t = icon_text(ic);
    int w = hint_icon_w(ic), cx = x + ih / 2, cy = y + ih / 2, g = ih / 4 + 1;

    if (t) { /* text chip: START / SELECT / L + R */
        gfx_rrect(x, y, w, ih, ih / 2, GFX_RGBA(255, 255, 255, 40));
        gfx_rrect_outline(x, y, w, ih, ih / 2, GFX_RGBA(255, 255, 255, 90));
        gfx_text(x + (w - gfx_text_w(hint_scale() * 0.8f, t)) / 2, y + ih / 2 + (int)(5 * hint_scale()),
                 COL_TXT, hint_scale() * 0.8f, t);
        return;
    }
    gfx_circle(cx, cy, ih / 2, GFX_RGBA(255, 255, 255, 36));
    gfx_rrect_outline(x, y, ih, ih, ih / 2, GFX_RGBA(255, 255, 255, 80));
    switch (ic) {
    case GH_CROSS: {
        unsigned c = GFX_RGBA(140, 175, 255, 255);
        line2(cx - g, cy - g, cx + g, cy + g, c);
        line2(cx - g, cy + g, cx + g, cy - g, c);
        break;
    }
    case GH_CIRCLE:
        gfx_rrect_outline(cx - g, cy - g, 2 * g + 1, 2 * g + 1, g, GFX_RGBA(255, 125, 135, 255));
        break;
    case GH_SQUARE:
        gfx_rrect_outline(cx - g, cy - g, 2 * g + 1, 2 * g + 1, 2, GFX_RGBA(255, 150, 215, 255));
        break;
    default: { /* GH_TRIANGLE */
        unsigned c = GFX_RGBA(120, 235, 170, 255);
        line2(cx, cy - g - 1, cx - g - 1, cy + g, c);
        line2(cx, cy - g - 1, cx + g + 1, cy + g, c);
        vita2d_draw_line((float)(cx - g - 1), (float)(cy + g), (float)(cx + g + 1), (float)(cy + g), c);
        vita2d_draw_line((float)(cx - g - 1), (float)(cy + g + 1), (float)(cx + g + 1), (float)(cy + g + 1), c);
        break;
    }
    }
}

void gfx_hints_draw(const gfx_hint *h, int n)
{
    int i, ih = hint_icon_h(), line_h = ih + 12, x0 = gfx_L.list_x + HINT_PAD;
    int avail = gfx_L.list_w - 2 * HINT_PAD, x = 0, row = 0;
    float hs = hint_scale();

    gfx_panel(gfx_L.list_x, gfx_L.foot_y, gfx_L.list_w, gfx_L.foot_h, gfx_L.foot_h > 2 * line_h ? 22 : gfx_L.foot_h / 2);
    for (i = 0; i < n; i++) {
        int w = hint_w(&h[i]), y;
        if (x > 0 && x + w > avail) {
            row++;
            x = 0;
        }
        y = gfx_L.foot_y + 5 + row * line_h + (line_h - ih) / 2;
        draw_icon(h[i].icon, x0 + x, y, ih);
        gfx_text(x0 + x + hint_icon_w(h[i].icon) + 8, y + ih / 2 + (int)(6 * hs + 0.5f), COL_TXT, hs, h[i].label);
        x += w + HINT_GAP;
    }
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

    blob(150 + 120 * sinf(t * 0.17f), 120 + 60 * cosf(t * 0.13f), 620, 620, GFX_RGBA(50, 200, 255, 135));
    blob(810 + 100 * cosf(t * 0.12f), 170 + 70 * sinf(t * 0.15f), 660, 660, GFX_RGBA(255, 70, 190, 125));
    blob(480 + 220 * sinf(t * 0.09f), 330 + 40 * cosf(t * 0.11f), 760, 560, GFX_RGBA(130, 90, 255, 105));
    blob(480, 520, 900, 260, GFX_RGBA(255, 150, 70, 90)); /* low sun glow */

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
