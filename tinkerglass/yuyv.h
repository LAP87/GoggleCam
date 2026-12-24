/* SPDX-License-Identifier: MIT */
#ifndef GC_YUYV_H
#define GC_YUYV_H
#include <stdint.h>
#include <stddef.h>

static inline unsigned gc_channel(int value)
{
    return value <= 0 ? 0u : value >= 255*256 ? 255u : (unsigned)value >> 8;
}

/* Packed Y0 U Y1 V, limited-range BT.601. Use the actual row pitch, including padding. */
static inline int gc_yuyv(const uint8_t *src, size_t len, size_t pitch, int w, int h,
                          uint32_t *dst, int width, int height, int stride)
{
    if (w < 2 || (w & 1) || h < 1 || width < 1 || height < 1 || width > stride ||
        pitch < (size_t)w * 2 || len < (size_t)w * 2 ||
        (size_t)(h - 1) > (len - (size_t)w * 2) / pitch) return -1;
    int dw = width, dh = height;
    if ((int64_t)w * height > (int64_t)h * width)
        dh = (int)((int64_t)h * width / w);
    else
        dw = (int)((int64_t)w * height / h);
    if (!dw || !dh) return -1;
    int x0 = (width-dw)/2, y0 = (height-dh)/2;
    for (int y = 0; y < height; y++) {
        uint32_t *row = dst + (size_t)y * stride;
        for (int x = 0; x < width; x++) row[x] = 0xff000000u;
        if (y < y0 || y >= y0+dh) continue;
        const uint8_t *in = src + (size_t)((int64_t)(y-y0)*h/dh) * pitch;
        for (int x = 0; x < dw; x++) {
            int sx = (int)((int64_t)x*w/dw);
            const uint8_t *pair = in + (size_t)(sx & ~1)*2;
            int luma = 298 * (pair[(sx & 1)*2] - 16) + 128;
            int u = pair[1]-128, v = pair[3]-128;
            row[x0+x] = 0xff000000u | (gc_channel(luma+409*v) << 16) |
                        (gc_channel(luma-100*u-208*v) << 8) | gc_channel(luma+516*u);
        }
    }
    return 0;
}
#endif
