/*
 * v4l2_capture.h — optional V4L2 MJPEG capture backend.
 *
 * Use this when the kernel already exposes /dev/videoN (for example a
 * build/image with uvcvideo built in).  The N3/G2 stock module lists have
 * no uvcvideo.ko, so usbfs is the default path there.
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef GC_V4L2_CAPTURE_H
#define GC_V4L2_CAPTURE_H

#include <stddef.h>
#include <stdint.h>

#include "uvc_capture.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gc_v4l2_capture gc_v4l2_capture_t;
typedef void (*gc_v4l2_capture_cb)(const uint8_t *jpeg, size_t len, void *user);

gc_v4l2_capture_t *gc_v4l2_capture_open(const char *dev_path,
                                        int width, int height, int fps,
                                        char *err, size_t errlen);
/* Apply optional capture controls before streaming; fields < 0 are skipped. */
void gc_v4l2_capture_set_controls(gc_v4l2_capture_t *c,
                                  const gc_uvc_controls_t *cfg);
const char *gc_v4l2_capture_controls_result(const gc_v4l2_capture_t *c);
int gc_v4l2_capture_start(gc_v4l2_capture_t *c, gc_v4l2_capture_cb cb,
                          void *user, char *err, size_t errlen);
int gc_v4l2_capture_poll(gc_v4l2_capture_t *c);
void gc_v4l2_capture_stop(gc_v4l2_capture_t *c);
void gc_v4l2_capture_close(gc_v4l2_capture_t *c);
const char *gc_v4l2_capture_description(const gc_v4l2_capture_t *c);
void gc_v4l2_capture_stats(const gc_v4l2_capture_t *c, uint64_t *frames,
                           uint64_t *bytes, uint64_t *dropped);

#ifdef __cplusplus
}
#endif

#endif /* GC_V4L2_CAPTURE_H */
