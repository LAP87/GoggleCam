/* SPDX-License-Identifier: MIT */
#include "gc_test.h"
#include "uvc/v4l2_capture.h"
#include "../tinkerglass/yuyv.h"
#include <sys/stat.h>
#include <unistd.h>

#include <linux/videodev2.h>
#include <stdarg.h>
#include <errno.h>

static int webcam, formats, received, stopped;
static unsigned used = 4;
int __wrap_ioctl(int fd, unsigned long op, ...)
{
    va_list ap;
    va_start(ap, op);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    switch (op) {
    case VIDIOC_QUERYCAP: {
        struct v4l2_capability *c = arg;
        strcpy((char *)c->driver, webcam ? "uvcvideo" : "internal");
        c->capabilities = V4L2_CAP_DEVICE_CAPS;
        c->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
        return 0;
    }
    case VIDIOC_S_FMT: {
        struct v4l2_pix_format *fmt = &((struct v4l2_format *)arg)->fmt.pix;
        formats++;
        if (fmt->pixelformat != V4L2_PIX_FMT_YUYV) { errno = EINVAL; return -1; }
        fmt->width = 2; fmt->height = 1; fmt->bytesperline = 4;
        return 0;
    }
    case VIDIOC_REQBUFS: ((struct v4l2_requestbuffers *)arg)->count = 1; return 0;
    case VIDIOC_QUERYBUF: ((struct v4l2_buffer *)arg)->length = 4; return 0;
    case VIDIOC_DQBUF: ((struct v4l2_buffer *)arg)->bytesused = used; return 0;
    case VIDIOC_STREAMOFF: stopped++; return 0;
    case VIDIOC_STREAMON: case VIDIOC_QBUF: case VIDIOC_S_PARM: return 0;
    default: return -1;
    }
}

static void receive(const uint8_t *data, size_t len, void *ctx)
{
    CHECK(len == 4 && !memcmp(data, "test", 4), "mapped frame");
    received++;
}

static void test_driver(void)
{
    char path[] = "/tmp/gc-mmap-XXXXXX", err[128];
    int fd = mkstemp(path);
    CHECK(fd >= 0 && write(fd, "test", 4) == 4, "mock video buffer");
    close(fd);
    CHECK(!gc_v4l2_webcam(path, 640, 480, 15, err, sizeof err) && !formats, "internal camera refused");
    webcam = 1;
    gc_v4l2_capture_t *c = gc_v4l2_webcam(path, 640, 480, 15, err, sizeof err);
    unlink(path);
    int w, h;
    CHECK(c && formats == 2 && gc_v4l2_layout(c, &w, &h) == 4 && w == 2 && h == 1, "raw fallback");
    CHECK(!gc_v4l2_capture_start(c, receive, NULL, err, sizeof err), "start");
    CHECK(!gc_v4l2_capture_poll(c) && received == 1, "frame delivered");
    used = 5;
    CHECK(!gc_v4l2_capture_poll(c) && received == 1, "oversized buffer dropped");
    gc_v4l2_capture_close(c);
    CHECK(stopped == 1, "stream stopped");
}

static void node(int number, int index, const char *driver)
{
    char dir[40];
    snprintf(dir, sizeof dir, "video%d", number);
    CHECK(!mkdir(dir, 0700) && !chdir(dir), "mock node");
    CHECK(!mkdir("device", 0700) && !symlink(driver, "device/driver"), "driver link");
    FILE *f = fopen("index", "w");
    CHECK(f, "index");
    fprintf(f, "%d\n", index);
    fclose(f);
    CHECK(!chdir(".."), "root");
}

int main(void)
{
    test_driver();
    char root[] = "/tmp/gc-video-XXXXXX";
    CHECK(mkdtemp(root) && !chdir(root), "sysfs root");
    node(10, 0, "../../drivers/uvcvideo");
    node(1, 0, "../../drivers/internal");
    node(3, 1, "../../drivers/uvcvideo");
    node(2, 0, "../../drivers/uvcvideo");
    int nodes[4];
    CHECK(gc_v4l2_nodes(".", nodes, 4) == 2 && nodes[0] == 2 && nodes[1] == 10, "primary USB only");
    CHECK(gc_v4l2_nodes(".", nodes, 1) == 1, "bounded list");
    for (int i = 0; i < 4; i++) {
        char dir[40];
        snprintf(dir, sizeof dir, "video%d", i ? i : 10);
        CHECK(!chdir(dir), "cleanup");
        unlink("index"); unlink("device/driver"); rmdir("device");
        CHECK(!chdir("..") && !rmdir(dir), "remove node");
    }
    CHECK(!chdir("/") && !rmdir(root), "remove root");

    uint8_t raw[] = {16,128,235,128, 9,9, 81,90,81,240};
    uint32_t out[12] = {0};
    CHECK(gc_yuyv(raw, sizeof raw, 6, 2, 2, out, 4, 2, 6) == 0, "padded source");
    CHECK(out[1] == 0xff000000 && out[2] == 0xffffffff, "both luma samples");
    CHECK(out[7] == 0xffff0000 || out[7] == 0xfffe0000, "BT.601 red");
    CHECK(out[6] == 0xff000000 && out[9] == 0xff000000 && out[10] == 0, "fit and stride");
    CHECK(gc_yuyv(raw, 9, 6, 2, 2, out, 4, 2, 6) < 0, "short final row");
    CHECK(gc_yuyv(raw, 10, 3, 2, 2, out, 4, 2, 6) < 0, "bad pitch");
    CHECK(gc_yuyv(raw, 10, 6, 3, 1, out, 4, 2, 6) < 0, "odd width");
    CHECK(gc_yuyv(raw, 10, SIZE_MAX, 2, 2, out, 4, 2, 6) < 0, "pitch overflow");
    puts("test_v4l2: OK");
}
