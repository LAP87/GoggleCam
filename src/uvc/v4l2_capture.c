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

    /* Some cameras expose only fixed intervals and reject S_PARM. */
    struct v4l2_streamparm parm = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
    parm.parm.capture.timeperframe.numerator = 1;
    parm.parm.capture.timeperframe.denominator = (unsigned)c->fps;
    (void)xioctl(c->fd, VIDIOC_S_PARM, &parm);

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
    snprintf(c->description, sizeof c->description,
             "%s %dx%d MJPEG V4L2 (%u buffers)", dev_path, c->width,
             c->height, c->nbufs);
    return c;
fail:
    gc_v4l2_capture_close(c);
    return NULL;
}

int gc_v4l2_capture_start(gc_v4l2_capture_t *c, gc_v4l2_capture_cb cb,
                          void *user, char *err, size_t errlen)
{
    if (!c || c->fd < 0)
        return -1;
    if (c->streaming)
        return 0;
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
