/* v4l2_capture.c — see v4l2_capture.h.  MIT, original GoggleCam code. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "v4l2_capture.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define GC_V4L2_BUFS 4

typedef struct {
    void *start;
    size_t length;
} gc_v4l2_buf_t;

struct gc_v4l2_capture {
    int fd;
    int width, height, fps;
    int streaming;
    gc_v4l2_capture_cb cb;
    void *user;
    gc_v4l2_buf_t bufs[GC_V4L2_BUFS];
    unsigned nbufs;
    uint64_t frames, bytes, dropped;
    char description[256];
    gc_uvc_controls_t controls;
    int have_controls;
    char control_result[256];
};

static void gc_err(char *err, size_t errlen, const char *fmt, ...)
{
    if (!err || !errlen)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

static int xioctl(int fd, unsigned long req, void *arg)
{
    int rc;
    do {
        rc = ioctl(fd, req, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

gc_v4l2_capture_t *gc_v4l2_capture_open(const char *dev_path,
                                        int width, int height, int fps,
                                        char *err, size_t errlen)
{
    if (!dev_path) {
        gc_err(err, errlen, "no V4L2 device path");
        return NULL;
    }
    gc_v4l2_capture_t *c = (gc_v4l2_capture_t *)calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->fd = open(dev_path, O_RDWR | O_NONBLOCK);
    if (c->fd < 0) {
        gc_err(err, errlen, "open %s: %s", dev_path, strerror(errno));
        free(c);
        return NULL;
    }
    c->width = width > 0 ? width : 640;
    c->height = height > 0 ? height : 480;
    c->fps = fps > 0 ? fps : 30;

    struct v4l2_capability cap;
    memset(&cap, 0, sizeof cap);
    if (xioctl(c->fd, VIDIOC_QUERYCAP, &cap) < 0) {
        gc_err(err, errlen, "VIDIOC_QUERYCAP: %s", strerror(errno));
        goto fail;
    }
    if (!(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) ||
        !(cap.capabilities & V4L2_CAP_STREAMING)) {
        gc_err(err, errlen, "%s lacks capture/streaming capability", dev_path);
        goto fail;
    }
    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = (unsigned)c->width;
    fmt.fmt.pix.height = (unsigned)c->height;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
    fmt.fmt.pix.field = V4L2_FIELD_ANY;
    if (xioctl(c->fd, VIDIOC_S_FMT, &fmt) < 0) {
        gc_err(err, errlen, "VIDIOC_S_FMT(MJPEG): %s", strerror(errno));
        goto fail;
    }
    if (fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_MJPEG &&
        fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_JPEG) {
        gc_err(err, errlen, "device refused MJPEG (got fourcc 0x%08x)",
               fmt.fmt.pix.pixelformat);
        goto fail;
    }
    c->width = (int)fmt.fmt.pix.width;
    c->height = (int)fmt.fmt.pix.height;

    /* Ask for the requested frame interval (V4L2 uses 1/fps timeperframe). */
    struct v4l2_streamparm parm;
    memset(&parm, 0, sizeof parm);
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    parm.parm.capture.timeperframe.numerator = 1;
    parm.parm.capture.timeperframe.denominator = (unsigned)c->fps;
    if (xioctl(c->fd, VIDIOC_S_PARM, &parm) == 0 &&
        parm.parm.capture.timeperframe.numerator &&
        parm.parm.capture.timeperframe.denominator) {
        c->fps = (int)((parm.parm.capture.timeperframe.denominator +
                        parm.parm.capture.timeperframe.numerator / 2) /
                       parm.parm.capture.timeperframe.numerator);
    }

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof req);
    req.count = GC_V4L2_BUFS;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(c->fd, VIDIOC_REQBUFS, &req) < 0) {
        gc_err(err, errlen, "VIDIOC_REQBUFS: %s", strerror(errno));
        goto fail;
    }
    if (req.count < 1) {
        gc_err(err, errlen, "no V4L2 buffers allocated");
        goto fail;
    }
    c->nbufs = req.count > GC_V4L2_BUFS ? GC_V4L2_BUFS : req.count;
    for (unsigned i = 0; i < c->nbufs; i++) {
        struct v4l2_buffer b;
        memset(&b, 0, sizeof b);
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        if (xioctl(c->fd, VIDIOC_QUERYBUF, &b) < 0) {
            gc_err(err, errlen, "VIDIOC_QUERYBUF(%u): %s", i, strerror(errno));
            goto fail;
        }
        c->bufs[i].length = b.length;
        c->bufs[i].start = mmap(NULL, b.length, PROT_READ | PROT_WRITE,
                                MAP_SHARED, c->fd, (off_t)b.m.offset);
        if (c->bufs[i].start == MAP_FAILED) {
            c->bufs[i].start = NULL;
            gc_err(err, errlen, "mmap buffer %u: %s", i, strerror(errno));
            goto fail;
        }
    }
    gc_uvc_controls_default(&c->controls);
    snprintf(c->description, sizeof c->description,
             "%s %dx%d @%dfps MJPEG V4L2 (%u buffers)", dev_path, c->width,
             c->height, c->fps, c->nbufs);
    return c;
fail:
    gc_v4l2_capture_close(c);
    return NULL;
}

void gc_v4l2_capture_set_controls(gc_v4l2_capture_t *c,
                                  const gc_uvc_controls_t *cfg)
{
    if (!c || !cfg)
        return;
    c->controls = *cfg;
    c->have_controls = 1;
}

const char *gc_v4l2_capture_controls_result(const gc_v4l2_capture_t *c)
{
    return c ? c->control_result : "";
}

static void gc_v4l2_note(gc_v4l2_capture_t *c, const char *fmt, ...)
{
    size_t len = strlen(c->control_result);
    if (len + 4 >= sizeof c->control_result)
        return;
    if (len)
        snprintf(c->control_result + len, sizeof c->control_result - len, " ");
    len = strlen(c->control_result);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->control_result + len, sizeof c->control_result - len, fmt, ap);
    va_end(ap);
}

static int gc_v4l2_set_ctrl(gc_v4l2_capture_t *c, uint32_t id, int value)
{
    struct v4l2_control ctrl;
    memset(&ctrl, 0, sizeof ctrl);
    ctrl.id = id;
    ctrl.value = value;
    int rc = xioctl(c->fd, VIDIOC_S_CTRL, &ctrl);
    return rc == 0 ? 0 : -1;
}

static void gc_v4l2_apply_controls(gc_v4l2_capture_t *c)
{
    c->control_result[0] = 0;
    if (!c->have_controls)
        return;
    const gc_uvc_controls_t *cfg = &c->controls;
    if (cfg->dynamic_fps >= 0) {
        int rc = gc_v4l2_set_ctrl(c, V4L2_CID_EXPOSURE_AUTO_PRIORITY,
                                  cfg->dynamic_fps ? 1 : 0);
        gc_v4l2_note(c, "dfps=%d%s", cfg->dynamic_fps ? 1 : 0, rc ? " ERR" : "");
    }
    if (cfg->ae_mode >= 0) {
        int v4l2_mode = 0;
        switch (cfg->ae_mode) {
        case 1: v4l2_mode = V4L2_EXPOSURE_MANUAL; break;
        case 2: v4l2_mode = V4L2_EXPOSURE_AUTO; break;
        case 4: v4l2_mode = V4L2_EXPOSURE_SHUTTER_PRIORITY; break;
        case 8: v4l2_mode = V4L2_EXPOSURE_APERTURE_PRIORITY; break;
        default: v4l2_mode = cfg->ae_mode; break;
        }
        int rc = gc_v4l2_set_ctrl(c, V4L2_CID_EXPOSURE_AUTO, v4l2_mode);
        gc_v4l2_note(c, "ae=%d%s", cfg->ae_mode, rc ? " ERR" : "");
    }
    if (cfg->exposure_abs >= 0) {
        int rc = gc_v4l2_set_ctrl(c, V4L2_CID_EXPOSURE_ABSOLUTE,
                                  cfg->exposure_abs);
        gc_v4l2_note(c, "exp=%d%s", cfg->exposure_abs, rc ? " ERR" : "");
    }
    if (cfg->power_line >= 0) {
        int rc = gc_v4l2_set_ctrl(c, V4L2_CID_POWER_LINE_FREQUENCY,
                                  cfg->power_line);
        gc_v4l2_note(c, "plf=%d%s", cfg->power_line, rc ? " ERR" : "");
    }
    if (cfg->gain >= 0) {
        int rc = gc_v4l2_set_ctrl(c, V4L2_CID_GAIN, cfg->gain);
        gc_v4l2_note(c, "gain=%d%s", cfg->gain, rc ? " ERR" : "");
    }
}

int gc_v4l2_capture_start(gc_v4l2_capture_t *c, gc_v4l2_capture_cb cb,
                          void *user, char *err, size_t errlen)
{
    if (!c || c->fd < 0)
        return -1;
    if (c->streaming)
        return 0;
    gc_v4l2_apply_controls(c);
    for (unsigned i = 0; i < c->nbufs; i++) {
        struct v4l2_buffer b;
        memset(&b, 0, sizeof b);
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = i;
        if (xioctl(c->fd, VIDIOC_QBUF, &b) < 0) {
            gc_err(err, errlen, "VIDIOC_QBUF(%u): %s", i, strerror(errno));
            return -1;
        }
    }
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(c->fd, VIDIOC_STREAMON, &type) < 0) {
        gc_err(err, errlen, "VIDIOC_STREAMON: %s", strerror(errno));
        return -1;
    }
    c->cb = cb;
    c->user = user;
    c->streaming = 1;
    return 0;
}

int gc_v4l2_capture_poll(gc_v4l2_capture_t *c)
{
    if (!c || !c->streaming)
        return -1;
    struct pollfd pfd;
    pfd.fd = c->fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int pr = poll(&pfd, 1, 100);
    if (pr < 0) {
        if (errno == EINTR)
            return 0;
        return -1;
    }
    if (pr == 0)
        return 0;
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
        return -1;
    if (!(pfd.revents & POLLIN))
        return 0;

    struct v4l2_buffer b;
    memset(&b, 0, sizeof b);
    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    b.memory = V4L2_MEMORY_MMAP;
    if (xioctl(c->fd, VIDIOC_DQBUF, &b) < 0) {
        if (errno == EAGAIN)
            return 0;
        return -1;
    }
    if (b.index < c->nbufs && b.bytesused > 0) {
        c->frames++;
        c->bytes += b.bytesused;
        if (c->cb)
            c->cb((const uint8_t *)c->bufs[b.index].start, b.bytesused, c->user);
    } else {
        c->dropped++;
    }
    if (xioctl(c->fd, VIDIOC_QBUF, &b) < 0)
        return -1;
    return 0;
}

void gc_v4l2_capture_stop(gc_v4l2_capture_t *c)
{
    if (!c)
        return;
    if (c->fd >= 0 && c->streaming) {
        enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(c->fd, VIDIOC_STREAMOFF, &type);
    }
    c->streaming = 0;
}

void gc_v4l2_capture_close(gc_v4l2_capture_t *c)
{
    if (!c)
        return;
    gc_v4l2_capture_stop(c);
    for (unsigned i = 0; i < c->nbufs; i++) {
        if (c->bufs[i].start && c->bufs[i].start != MAP_FAILED)
            munmap(c->bufs[i].start, c->bufs[i].length);
        c->bufs[i].start = NULL;
    }
    if (c->fd >= 0)
        close(c->fd);
    free(c);
}

const char *gc_v4l2_capture_description(const gc_v4l2_capture_t *c)
{
    return c ? c->description : "";
}

void gc_v4l2_capture_stats(const gc_v4l2_capture_t *c, uint64_t *frames,
                           uint64_t *bytes, uint64_t *dropped)
{
    if (!c)
        return;
    if (frames) *frames = c->frames;
    if (bytes) *bytes = c->bytes;
    if (dropped) *dropped = c->dropped;
}
