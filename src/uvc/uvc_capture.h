/*
 * uvc_capture.h — userspace UVC isochronous capture over Linux usbfs.
 *
 * Deliberately does not depend on the kernel uvcvideo driver: the extracted
 * N3 / G2 system images carry no uvcvideo.ko, while usbfs access and the
 * stock libjpeg.so are available.  An optional V4L2 backend lives in
 * v4l2_capture.[ch] for builds where uvcvideo is built in or loaded.
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef GC_UVC_CAPTURE_H
#define GC_UVC_CAPTURE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gc_uvc_capture gc_uvc_capture_t;
typedef void (*gc_uvc_capture_cb)(const uint8_t *jpeg, size_t len, void *user);

/* Read cached descriptors only. Return candidate count or -1 on scan failure.
 * Zero IDs are wildcards. A nonzero visitor result stops enumeration. */
typedef int (*gc_uvc_visit_fn)(const char *path, int vid, int pid, void *user);
int gc_uvc_scan(const char *root, int vid, int pid, gc_uvc_visit_fn visit, void *user);

gc_uvc_capture_t *gc_uvc_capture_open(const char *dev_path,
                                      int width, int height, int fps,
                                      char *err, size_t errlen);
int gc_uvc_capture_start(gc_uvc_capture_t *c, gc_uvc_capture_cb cb, void *user,
                         char *err, size_t errlen);
/* Reap completed URBs and resubmit; returns -1 on a fatal USB error. */
int gc_uvc_capture_poll(gc_uvc_capture_t *c);
void gc_uvc_capture_stop(gc_uvc_capture_t *c);
void gc_uvc_capture_close(gc_uvc_capture_t *c);

const char *gc_uvc_capture_description(const gc_uvc_capture_t *c);
void gc_uvc_capture_stats(const gc_uvc_capture_t *c, uint64_t *urb_ok,
                          uint64_t *urb_err, uint64_t *packets,
                          uint64_t *frames_ok, uint64_t *frames_dropped);

#ifdef __cplusplus
}
#endif

#endif /* GC_UVC_CAPTURE_H */
