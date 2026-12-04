/* Minimal software stand-in for vita2d, used only by the host render harness. */
#ifndef HOST_VITA2D_H
#define HOST_VITA2D_H
#include <stdint.h>
#define SCE_GXM_TEXTURE_FILTER_POINT 0
#define SCE_GXM_TEXTURE_FILTER_LINEAR 1
typedef struct vita2d_texture { int w, h; uint32_t *data; } vita2d_texture;
typedef struct vita2d_pgf { int dummy; } vita2d_pgf;
extern unsigned long host_draw_calls;
extern uint32_t host_fb[960 * 544];
vita2d_texture *vita2d_create_empty_texture(unsigned w, unsigned h);
void *vita2d_texture_get_datap(const vita2d_texture *t);
unsigned vita2d_texture_get_stride(const vita2d_texture *t);
unsigned vita2d_texture_get_width(const vita2d_texture *t);
void vita2d_texture_set_filters(vita2d_texture *t, int a, int b);
void vita2d_free_texture(vita2d_texture *t);
vita2d_texture *vita2d_load_PNG_file(const char *f);
void vita2d_draw_texture_tint_scale(const vita2d_texture *t, float x, float y, float sx, float sy, unsigned c);
void vita2d_draw_texture_part_tint_scale(const vita2d_texture *t, float x, float y, float tx, float ty,
                                         float tw, float th, float sx, float sy, unsigned c);
void vita2d_draw_rectangle(float x, float y, float w, float h, unsigned c);
void vita2d_draw_line(float x0, float y0, float x1, float y1, unsigned c);
void vita2d_draw_fill_circle(float x, float y, float r, unsigned c);
vita2d_pgf *vita2d_load_default_pgf(void);
void vita2d_free_pgf(vita2d_pgf *p);
void vita2d_pgf_draw_text(vita2d_pgf *p, int x, int y, unsigned c, float s, const char *t);
int vita2d_pgf_text_width(vita2d_pgf *p, float s, const char *t);
#endif
