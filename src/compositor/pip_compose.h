/*
 * pip_compose.h — scale an ARGB camera frame into a PiP (or full-screen)
 * rectangle on the goggles' 1920x1080 ARGB8 GRAP0 framebuffer.
 *
 * Pixels are 0xAARRGGBB words in native little-endian memory, matching the
 * convention used by the stock DUSS ARGB8_I32 plane and OpenDJI display mods.
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef GC_PIP_COMPOSE_H
#define GC_PIP_COMPOSE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GC_PIP_TOP_RIGHT = 0,
    GC_PIP_TOP_LEFT,
    GC_PIP_BOTTOM_RIGHT,
    GC_PIP_BOTTOM_LEFT,
    GC_PIP_CENTER
} gc_pip_corner_t;

typedef enum {
    GC_PIP_MODE_PIP = 0,
    GC_PIP_MODE_FULL = 1
} gc_pip_mode_t;

typedef struct {
    int dst_w;
    int dst_h;
    int mode;         /* gc_pip_mode_t */
    int corner;       /* gc_pip_corner_t */
    int margin;       /* pixels from screen edge to outer border */
    int width_px;     /* PIP content width; 0 => dst_w / 4 */
    int border_px;    /* 0 disables the border */
    uint32_t border_color; /* 0xAARRGGBB */
    uint32_t bg_color;     /* fullscreen letterbox colour, 0xAARRGGBB */
    int alpha;        /* 0..255 source opacity; 255 = opaque */
} gc_pip_cfg_t;

typedef struct {
    int x;
    int y;
    int w;
    int h;
} gc_pip_rect_t;

void gc_pip_cfg_default(gc_pip_cfg_t *cfg, int dst_w, int dst_h);
void gc_pip_cfg_clamp(gc_pip_cfg_t *cfg);

/* Content rectangle (does not include the border). */
gc_pip_rect_t gc_pip_place(const gc_pip_cfg_t *cfg, int src_w, int src_h);

/* Outer rectangle including border, clipped to the destination frame. */
gc_pip_rect_t gc_pip_outer_rect(const gc_pip_cfg_t *cfg,
                                const gc_pip_rect_t *content);

/*
 * Composite src over dst.  dst has dst_w*dst_h words.  src has
 * src_w*src_h words with src_stride_px words per row.
 */
void gc_pip_composite(uint32_t *dst, const gc_pip_cfg_t *cfg,
                      const uint32_t *src, int src_w, int src_h,
                      int src_stride_px);

#ifdef __cplusplus
}
#endif

#endif /* GC_PIP_COMPOSE_H */
