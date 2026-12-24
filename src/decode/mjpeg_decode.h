/*
 * mjpeg_decode.h — JPEG/MJPEG frame decoder to ARGB8888.
 *
 * Host builds link the system libjpeg; device builds (GC_JPEG_DLOPEN) load
 * the stock `/system/lib64/libjpeg.so` with dlopen() and use the vendored
 * IJG 6b headers matching its ABI (JPEG_LIB_VERSION 62).
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef GC_MJPEG_DECODE_H
#define GC_MJPEG_DECODE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gc_mjpeg_decoder gc_mjpeg_decoder_t;

gc_mjpeg_decoder_t *gc_mjpeg_decoder_new(char *err, size_t errlen);
/* Fit the native aspect ratio inside the destination, padding with opaque black. */
void gc_mjpeg_decoder_fit(gc_mjpeg_decoder_t *d, int enabled);
void gc_mjpeg_decoder_free(gc_mjpeg_decoder_t *d);

/*
 * Decode one JPEG frame to 0xAARRGGBB pixels.  If dst_w/dst_h are <= 0 the
 * native JPEG size is used; otherwise nearest-neighbour scaling fills
 * dst_w x dst_h.  dst_stride_px is words per destination row.  out_w/out_h
 * (optional) receive the native JPEG dimensions.  Returns 0 on success.
 */
int gc_mjpeg_decoder_decode(gc_mjpeg_decoder_t *d,
                            const uint8_t *jpg, size_t len,
                            uint32_t *dst, int dst_w, int dst_h,
                            int dst_stride_px, int *out_w, int *out_h);

/* Human-readable reason for the last failed decode (empty string if none). */
const char *gc_mjpeg_decoder_last_error(const gc_mjpeg_decoder_t *d);

#ifdef __cplusplus
}
#endif

#endif /* GC_MJPEG_DECODE_H */
