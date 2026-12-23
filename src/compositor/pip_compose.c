/* pip_compose.c — see pip_compose.h.  MIT, original GoggleCam code. */
#include "pip_compose.h"

#include <string.h>

static int gc_clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void gc_pip_cfg_default(gc_pip_cfg_t *cfg, int dst_w, int dst_h)
{
    if (!cfg)
        return;
    memset(cfg, 0, sizeof *cfg);
    cfg->dst_w = dst_w;
    cfg->dst_h = dst_h;
    cfg->mode = GC_PIP_MODE_PIP;
    cfg->corner = GC_PIP_TOP_RIGHT;
    cfg->margin = 24;
    cfg->width_px = 0; /* auto: dst_w / 4 */
    cfg->border_px = 3;
    cfg->border_color = 0xFF2FD3C8u; /* cyan accent, same spirit as ODJI */
    cfg->bg_color = 0xFF000000u;
    cfg->alpha = 255;
}

void gc_pip_cfg_clamp(gc_pip_cfg_t *cfg)
{
    if (!cfg)
        return;
    if (cfg->dst_w < 1) cfg->dst_w = 1;
    if (cfg->dst_h < 1) cfg->dst_h = 1;
    if (cfg->mode != GC_PIP_MODE_FULL) cfg->mode = GC_PIP_MODE_PIP;
    if (cfg->corner < GC_PIP_TOP_RIGHT || cfg->corner > GC_PIP_CENTER)
        cfg->corner = GC_PIP_TOP_RIGHT;
    if (cfg->margin < 0) cfg->margin = 0;
    if (cfg->margin > cfg->dst_w / 2) cfg->margin = cfg->dst_w / 2;
    if (cfg->margin > cfg->dst_h / 2) cfg->margin = cfg->dst_h / 2;
    if (cfg->width_px < 0) cfg->width_px = 0;
    if (cfg->border_px < 0) cfg->border_px = 0;
    if (cfg->border_px > 32) cfg->border_px = 32;
    if (cfg->alpha < 0) cfg->alpha = 0;
    if (cfg->alpha > 255) cfg->alpha = 255;
}

gc_pip_rect_t gc_pip_place(const gc_pip_cfg_t *cfg, int src_w, int src_h)
{
    gc_pip_rect_t r = {0, 0, 0, 0};
    if (!cfg || src_w <= 0 || src_h <= 0 || cfg->dst_w <= 0 || cfg->dst_h <= 0)
        return r;

    if (cfg->mode == GC_PIP_MODE_FULL) {
        int max_w = cfg->dst_w;
        int max_h = cfg->dst_h;
        int w = max_w;
        int h = (int)(((long long)w * src_h + src_w / 2) / src_w);
        if (h > max_h) {
            h = max_h;
            w = (int)(((long long)h * src_w + src_h / 2) / src_h);
        }
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        r.w = w;
        r.h = h;
        r.x = (cfg->dst_w - w) / 2;
        r.y = (cfg->dst_h - h) / 2;
        return r;
    }

    int border = cfg->border_px;
    int margin = cfg->margin;
    int avail_w = cfg->dst_w - 2 * (margin + border);
    int avail_h = cfg->dst_h - 2 * (margin + border);
    if (avail_w < 1) avail_w = 1;
    if (avail_h < 1) avail_h = 1;

    int w = cfg->width_px > 0 ? cfg->width_px : cfg->dst_w / 4;
    if (w < 1) w = 1;
    int h = (int)(((long long)w * src_h + src_w / 2) / src_w);
    if (h < 1) h = 1;

    /* Fit inside the available box, preserving aspect ratio. */
    if (w > avail_w) {
        w = avail_w;
        h = (int)(((long long)w * src_h + src_w / 2) / src_w);
        if (h < 1) h = 1;
    }
    if (h > avail_h) {
        h = avail_h;
        w = (int)(((long long)h * src_w + src_h / 2) / src_h);
        if (w < 1) w = 1;
    }

    r.w = w;
    r.h = h;
    int outer_w = w + 2 * border;
    int outer_h = h + 2 * border;
    int left = margin;
    int right = cfg->dst_w - margin - outer_w;
    int top = margin;
    int bottom = cfg->dst_h - margin - outer_h;
    if (right < left) right = left;
    if (bottom < top) bottom = top;

    switch (cfg->corner) {
    case GC_PIP_TOP_LEFT:
        r.x = left + border; r.y = top + border;
        break;
    case GC_PIP_BOTTOM_RIGHT:
        r.x = right + border; r.y = bottom + border;
        break;
    case GC_PIP_BOTTOM_LEFT:
        r.x = left + border; r.y = bottom + border;
        break;
    case GC_PIP_CENTER:
        r.x = (cfg->dst_w - w) / 2; r.y = (cfg->dst_h - h) / 2;
        break;
    case GC_PIP_TOP_RIGHT:
    default:
        r.x = right + border; r.y = top + border;
        break;
    }
    return r;
}

gc_pip_rect_t gc_pip_outer_rect(const gc_pip_cfg_t *cfg,
                                const gc_pip_rect_t *content)
{
    gc_pip_rect_t o = {0, 0, 0, 0};
    if (!cfg || !content || content->w <= 0 || content->h <= 0)
        return o;
    int border = cfg->mode == GC_PIP_MODE_FULL ? 0 : cfg->border_px;
    int x0 = content->x - border;
    int y0 = content->y - border;
    int x1 = content->x + content->w + border;
    int y1 = content->y + content->h + border;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > cfg->dst_w) x1 = cfg->dst_w;
    if (y1 > cfg->dst_h) y1 = cfg->dst_h;
    o.x = x0;
    o.y = y0;
    o.w = x1 > x0 ? x1 - x0 : 0;
    o.h = y1 > y0 ? y1 - y0 : 0;
    return o;
}

static uint32_t gc_blend_argb(uint32_t src, uint32_t dst, int alpha)
{
    if (alpha >= 255)
        return 0xFF000000u | (src & 0x00FFFFFFu);
    if (alpha <= 0)
        return dst;
    uint32_t sr = (src >> 16) & 0xFFu;
    uint32_t sg = (src >> 8) & 0xFFu;
    uint32_t sb = src & 0xFFu;
    uint32_t dr = (dst >> 16) & 0xFFu;
    uint32_t dg = (dst >> 8) & 0xFFu;
    uint32_t db = dst & 0xFFu;
    uint32_t r = (sr * (uint32_t)alpha + dr * (255u - (uint32_t)alpha) + 127u) / 255u;
    uint32_t g = (sg * (uint32_t)alpha + dg * (255u - (uint32_t)alpha) + 127u) / 255u;
    uint32_t b = (sb * (uint32_t)alpha + db * (255u - (uint32_t)alpha) + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void gc_fill_rect(uint32_t *dst, int dst_w, int dst_h,
                         int x, int y, int w, int h, uint32_t color)
{
    int x0 = gc_clampi(x, 0, dst_w);
    int y0 = gc_clampi(y, 0, dst_h);
    int x1 = gc_clampi(x + w, 0, dst_w);
    int y1 = gc_clampi(y + h, 0, dst_h);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = dst + (size_t)yy * dst_w;
        for (int xx = x0; xx < x1; xx++)
            row[xx] = color;
    }
}

void gc_pip_composite(uint32_t *dst, const gc_pip_cfg_t *cfg,
                      const uint32_t *src, int src_w, int src_h,
                      int src_stride_px)
{
    if (!dst || !cfg || !src || src_w <= 0 || src_h <= 0 ||
        src_stride_px < src_w || cfg->dst_w <= 0 || cfg->dst_h <= 0)
        return;

    gc_pip_cfg_t c = *cfg;
    gc_pip_cfg_clamp(&c);
    gc_pip_rect_t r = gc_pip_place(&c, src_w, src_h);
    if (r.w <= 0 || r.h <= 0)
        return;

    if (c.mode == GC_PIP_MODE_FULL) {
        /* Letterbox background (opaque fill unless fully transparent). */
        if (c.alpha > 0) {
            int alpha = c.alpha;
            if (alpha >= 255) {
                for (size_t i = 0; i < (size_t)c.dst_w * (size_t)c.dst_h; i++)
                    dst[i] = c.bg_color | 0xFF000000u;
            } else {
                for (size_t i = 0; i < (size_t)c.dst_w * (size_t)c.dst_h; i++)
                    dst[i] = gc_blend_argb(c.bg_color, dst[i], alpha);
            }
        }
    } else if (c.border_px > 0 && c.alpha > 0) {
        gc_fill_rect(dst, c.dst_w, c.dst_h,
                     r.x - c.border_px, r.y - c.border_px,
                     r.w + 2 * c.border_px, r.h + 2 * c.border_px,
                     c.border_color | 0xFF000000u);
    }

    int x0 = gc_clampi(r.x, 0, c.dst_w);
    int y0 = gc_clampi(r.y, 0, c.dst_h);
    int x1 = gc_clampi(r.x + r.w, 0, c.dst_w);
    int y1 = gc_clampi(r.y + r.h, 0, c.dst_h);
    for (int dy = y0; dy < y1; dy++) {
        int sy = (int)(((long long)(dy - r.y) * src_h) / r.h);
        if (sy < 0) sy = 0;
        if (sy >= src_h) sy = src_h - 1;
        const uint32_t *srow = src + (size_t)sy * src_stride_px;
        uint32_t *drow = dst + (size_t)dy * c.dst_w;
        for (int dx = x0; dx < x1; dx++) {
            int sx = (int)(((long long)(dx - r.x) * src_w) / r.w);
            if (sx < 0) sx = 0;
            if (sx >= src_w) sx = src_w - 1;
            drow[dx] = gc_blend_argb(srow[sx], drow[dx], c.alpha);
        }
    }
}
