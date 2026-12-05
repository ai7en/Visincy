#ifndef VS_GFX_H
#define VS_GFX_H

#include <stdint.h>

/* "Liquid retro glass" look on top of vita2d:
 *  - animated neon-glow background with a retro perspective grid,
 *  - translucent glass panels (dark acrylic tint + sheen + border + soft shadow),
 *  - every shape has rounded, anti-aliased corners,
 *  - font size levels 0..3 (small .. extra large) that re-flow the layout. */

#define GFX_RGBA(r, g, b, a) ((unsigned)(((a) << 24) | ((b) << 16) | ((g) << 8) | (r)))

#define COL_TXT GFX_RGBA(240, 244, 255, 255)
#define COL_DIM GFX_RGBA(170, 180, 215, 255)
#define COL_ACCENT GFX_RGBA(120, 210, 255, 255)
#define COL_OK GFX_RGBA(120, 235, 165, 255)
#define COL_CLOUD GFX_RGBA(125, 200, 255, 255)
#define COL_DEV GFX_RGBA(255, 205, 110, 255)
#define COL_DIFF GFX_RGBA(255, 125, 155, 255)

typedef struct {
    float scale;            /* text scale for the current font level */
    int row_h;              /* list row height */
    int hdr_x, hdr_y, hdr_w, hdr_h;
    int list_x, list_y, list_w, list_h, pad;
    int foot_y, foot_h;
    int rows;               /* how many list rows fit */
} gfx_layout;

extern gfx_layout gfx_L;

void gfx_init(void);
void gfx_shutdown(void);

#define GFX_FONT_LEVELS 4
void gfx_set_font(int level);
const char *gfx_font_name(int level);

/* text: y is the baseline */
void gfx_text(int x, int y, unsigned col, float scale, const char *s);
void gfx_text_fit(int x, int y, unsigned col, float scale, int maxw, const char *s);
int gfx_text_w(float scale, const char *s);
void gfx_text_center(int cx, int y, unsigned col, float scale, const char *s);
/* baseline for text vertically centred in a row starting at `top` */
int gfx_baseline(int top, int row_h, float scale);

/* shapes (all rounded) */
void gfx_rrect(int x, int y, int w, int h, int r, unsigned col);
void gfx_rrect_grad(int x, int y, int w, int h, int r, unsigned ctop, unsigned cbot);
void gfx_rrect_outline(int x, int y, int w, int h, int r, unsigned col);
void gfx_circle(int cx, int cy, int r, unsigned col);

/* glass */
void gfx_panel(int x, int y, int w, int h, int r);        /* standard glass card */
void gfx_panel_strong(int x, int y, int w, int h, int r); /* popups: more opaque */
void gfx_pill_selected(int x, int y, int w, int h);       /* highlighted list row */
void gfx_scrollbar(int x, int y, int h, int total, int first, int visible);
void gfx_progress(int x, int y, int w, int h, float frac);

/* bottom hint bar: button icons + labels, scales with the font, wraps to 2+ rows */
typedef enum { GH_CROSS, GH_CIRCLE, GH_SQUARE, GH_TRIANGLE, GH_START, GH_SELECT, GH_LR, GH_DPAD_LR } gfx_icon;
typedef struct {
    gfx_icon icon;
    const char *label;
} gfx_hint;
int gfx_hints_rows(const gfx_hint *h, int n);   /* rows needed at the current font size */
void gfx_set_footer_rows(int rows);             /* re-flows the layout (list gets shorter) */
void gfx_hints_draw(const gfx_hint *h, int n);

/* scene */
void gfx_background(uint64_t t_ms);
void gfx_splash(uint64_t t_ms); /* logo + title, t from the start of the splash */

#endif
