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

/*
 * Find a UVC device node.  If want_vid/want_pid are zero, match the Logitech
 * C920 family (046d:082d, 046d:0892, 046d:08e5, 046d:085c).  If allow_any is
 * true, fall back to the first USB device exposing Video Class interface.
 * Returns 0 and fills out (e.g. /dev/bus/usb/001/004) on success.
 */
int gc_uvc_find_device(char *out, size_t cap, int want_vid, int want_pid,
                       int allow_any);

gc_uvc_capture_t *gc_uvc_capture_open(const char *dev_path,
                                      int width, int height, int fps,
                                      char *err, size_t errlen);

/* Optional UVC camera/processing controls applied before streaming.  A field
 * set to -1 leaves the camera's current value alone.  ae_mode uses the UVC
 * CT_AE_MODE values: 1 manual, 2 auto, 4 shutter priority, 8 aperture
 * priority.  exposure_abs is in UVC 100 us units; power_line is 0 off,
 * 1 = 50 Hz, 2 = 60 Hz; gain is the raw UVC value. */
typedef struct {
    int ae_mode;
    int exposure_abs;
    int power_line;
    int gain;
    /* UVC CT_AE_PRIORITY_CONTROL: 0 = constant frame rate (exposure capped
     * to the selected frame interval), 1 = allow the camera to reduce fps
     * in low light.  C920 defaults to 1, which is what drops 30 fps to 15. */
    int dynamic_fps;
} gc_uvc_controls_t;
void gc_uvc_controls_default(gc_uvc_controls_t *cfg);
void gc_uvc_capture_set_controls(gc_uvc_capture_t *c, const gc_uvc_controls_t *cfg);
/* Human-readable result of the last control application, or "" if none. */
const char *gc_uvc_capture_controls_result(const gc_uvc_capture_t *c);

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
