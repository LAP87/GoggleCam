/*
 * gogglecam_capture.c — on-device camera capture daemon for GoggleCam.
 *
 * Grabs MJPEG from an MJPEG webcam (usbfs UVC by default, optional V4L2 or
 * a length-prefixed MJPEG file for host development/simulation), decodes to
 * ARGB8888 with the stock libjpeg.so, and publishes into the shared-memory
 * canvas consumed by the in-UI overlay mod.
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "canvas/canvas_shm.h"
#include "capture/recorder.h"
#include "decode/mjpeg_decode.h"
#include "mod/mod_core.h"
#include "uvc/uvc_capture.h"
#include "uvc/uvc_proto.h"
#include "uvc/v4l2_capture.h"

typedef struct {
    gc_mjpeg_decoder_t *dec;
    gc_canvas_writer_t writer;
    int writer_open;
    uint32_t *argb;
    int width;
    int height;
    int configured_width;
    int configured_height;
    const char *log_path;
    const char *status_path;
    const char *source_name;
    char control_dir[256];
    char out_dir[256];
    char rec_path[512];
    char last_shot[512];
    gc_avi_writer_t *avi;
    uint64_t frames;
    uint64_t bytes;
    uint64_t drops;
    uint64_t shots;
    uint64_t rec_frames;
    uint64_t t_start_us;
    long last_log_ms;
    uint32_t fps_x100;
    double last_fps;
} gc_app_t;

static volatile sig_atomic_t g_stop;

static void gc_on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static uint64_t gc_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

static long gc_now_ms(void)
{
    return (long)(gc_now_us() / 1000ull);
}

static void gc_log(const char *path, const char *fmt, ...)
{
    if (!path || !*path)
        return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if ((size_t)n >= sizeof line - 1)
        n = (int)sizeof line - 2;
    line[n++] = '\n';
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        (void)write(fd, line, (size_t)n);
        close(fd);
    }
}

static void gc_write_status(gc_app_t *a)
{
    if (!a->status_path || !*a->status_path)
        return;
    char tmp[1536];
    snprintf(tmp, sizeof tmp,
             "source=%s frames=%llu drops=%llu bytes=%llu width=%d height=%d "
             "fps=%.2f shm=%d shots=%llu last_shot=%s rec=%d rec_frames=%llu rec_file=%s\n",
             a->source_name ? a->source_name : "?",
             (unsigned long long)a->frames,
             (unsigned long long)a->drops,
             (unsigned long long)a->bytes,
             a->width, a->height, a->last_fps, a->writer_open,
             (unsigned long long)a->shots, a->last_shot,
             a->avi ? 1 : 0, (unsigned long long)a->rec_frames, a->rec_path);
    int fd = open(a->status_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        (void)write(fd, tmp, strlen(tmp));
        close(fd);
    }
}

static int gc_mkdir_p(const char *path)
{
    if (!path || !*path)
        return -1;
    if (mkdir(path, 0775) == 0)
        return 0;
    if (errno == EEXIST)
        return 0;
    return -1;
}

/* Build a unique path <dir>/<prefix>-YYYYmmdd-HHMMSS[-N].<ext> and create it.
 * Returns fd (>=0) with O_EXCL, or -1. */
static int gc_create_unique(const char *dir, const char *prefix, const char *ext,
                            char *path, size_t pathlen)
{
    if (gc_mkdir_p(dir) != 0)
        return -1;
    time_t t = time(NULL);
    struct tm tm;
    if (localtime_r(&t, &tm) == NULL)
        memset(&tm, 0, sizeof tm);
    char ts[32];
    strftime(ts, sizeof ts, "%Y%m%d-%H%M%S", &tm);
    for (int n = 0; n < 1000; n++) {
        int w = n == 0
            ? snprintf(path, pathlen, "%s/%s-%s.%s", dir, prefix, ts, ext)
            : snprintf(path, pathlen, "%s/%s-%s-%d.%s", dir, prefix, ts, n, ext);
        if (w < 0 || (size_t)w >= pathlen)
            return -1;
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd >= 0)
            return fd;
        if (errno != EEXIST)
            return -1;
    }
    return -1;
}

static int gc_write_all(int fd, const uint8_t *p, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

static void gc_save_screenshot(gc_app_t *a, const uint8_t *jpg, size_t len)
{
    if (!a->out_dir[0])
        return;
    char path[512];
    int fd = gc_create_unique(a->out_dir, "shot", "jpg", path, sizeof path);
    if (fd < 0) {
        gc_log(a->log_path, "screenshot open failed: %s", strerror(errno));
        return;
    }
    int rc = gc_write_all(fd, jpg, len);
    if (close(fd) != 0)
        rc = -1;
    if (rc != 0) {
        unlink(path);
        gc_log(a->log_path, "screenshot write failed: %s", strerror(errno));
        return;
    }
    a->shots++;
    snprintf(a->last_shot, sizeof a->last_shot, "%s", path);
    gc_log(a->log_path, "screenshot %s (%zu bytes)", path, len);
    gc_write_status(a);
}

static void gc_record_tick(gc_app_t *a, const uint8_t *jpg, size_t len)
{
    if (!a->control_dir[0] || !a->out_dir[0])
        return;
    char flag[512];
    snprintf(flag, sizeof flag, "%s/record", a->control_dir);
    int want = access(flag, F_OK) == 0;
    if (want && !a->avi) {
        char path[512];
        int fd = gc_create_unique(a->out_dir, "rec", "avi", path, sizeof path);
        if (fd < 0) {
            gc_log(a->log_path, "record open failed: %s", strerror(errno));
            return;
        }
        close(fd);
        char err[160];
        a->avi = gc_avi_open(path, a->width, a->height, err, sizeof err);
        if (!a->avi) {
            gc_log(a->log_path, "record start failed: %s", err);
            unlink(path);
            return;
        }
        a->rec_frames = 0;
        snprintf(a->rec_path, sizeof a->rec_path, "%s", path);
        gc_log(a->log_path, "record start %s", path);
        gc_write_status(a);
    } else if (!want && a->avi) {
        uint64_t n = gc_avi_frames(a->avi);
        int rc = gc_avi_close(a->avi);
        a->avi = NULL;
        gc_log(a->log_path, "record stop %s frames=%llu rc=%d",
               a->rec_path, (unsigned long long)n, rc);
        gc_write_status(a);
    }
    if (a->avi) {
        if (gc_avi_write_frame(a->avi, jpg, len) == 0) {
            a->rec_frames++;
        } else {
            gc_log(a->log_path, "record write failed; closing %s", a->rec_path);
            gc_avi_close(a->avi);
            a->avi = NULL;
            gc_write_status(a);
        }
    }
}

static void gc_control_tick(gc_app_t *a, const uint8_t *jpg, size_t len)
{
    if (!a->control_dir[0])
        return;
    char req[512];
    snprintf(req, sizeof req, "%s/shot.req", a->control_dir);
    if (access(req, F_OK) == 0) {
        gc_save_screenshot(a, jpg, len);
        unlink(req);
    }
    gc_record_tick(a, jpg, len);
}

static void gc_on_jpeg(const uint8_t *jpg, size_t len, void *user)
{
    gc_app_t *a = (gc_app_t *)user;
    if (!a || !jpg || !len)
        return;
    a->bytes += len;
    if (!a->argb) {
        a->drops++;
        return;
    }
    int nw = 0, nh = 0;
    if (gc_mjpeg_decoder_decode(a->dec, jpg, len, a->argb,
                                a->configured_width, a->configured_height,
                                a->configured_width, &nw, &nh) != 0) {
        a->drops++;
        long now_ms = gc_now_ms();
        if (now_ms - a->last_log_ms >= 1000) {
            a->last_log_ms = now_ms;
            gc_log(a->log_path,
                   "decode failed: %s (frame %llu, %zu bytes, head=%02x %02x %02x %02x)",
                   gc_mjpeg_decoder_last_error(a->dec),
                   (unsigned long long)a->frames, len, jpg[0], jpg[1], jpg[2], jpg[3]);
        }
        return;
    }
    a->width = a->configured_width > 0 ? a->configured_width : nw;
    a->height = a->configured_height > 0 ? a->configured_height : nh;
    if (a->width < 1 || a->height < 1)
        return;

    uint64_t now = gc_now_us();
    if (!a->t_start_us)
        a->t_start_us = now;
    uint64_t elapsed = now - a->t_start_us;
    if (elapsed >= 1000000ull) {
        double fps = (double)a->frames * 1000000.0 / (double)elapsed;
        a->last_fps = fps;
        a->fps_x100 = (uint32_t)(fps * 100.0 + 0.5);
    }
    if (gc_canvas_publish(&a->writer, a->argb, (uint32_t)a->width,
                          (uint32_t)a->height, (uint32_t)a->configured_width,
                          a->fps_x100, now) == 0) {
        a->frames++;
    } else {
        a->drops++;
    }
    gc_control_tick(a, jpg, len);
    long now_ms = gc_now_ms();
    if (now_ms - a->last_log_ms >= 2000) {
        a->last_log_ms = now_ms;
        gc_log(a->log_path,
               "frames=%llu drops=%llu bytes=%llu fps=%.2f %dx%d",
               (unsigned long long)a->frames, (unsigned long long)a->drops,
               (unsigned long long)a->bytes, a->last_fps, a->width, a->height);
        gc_write_status(a);
    }
}

static int gc_open_output(gc_app_t *a, const char *shm_path)
{
    char err[256];
    if (gc_canvas_writer_open(&a->writer, shm_path,
                              (uint32_t)a->configured_width,
                              (uint32_t)a->configured_height,
                              err, sizeof err) != 0) {
        fprintf(stderr, "gogglecam_capture: canvas open failed: %s\n", err);
        return -1;
    }
    a->writer_open = 1;
    a->argb = (uint32_t *)calloc((size_t)a->configured_width *
                                     (size_t)a->configured_height,
                                 sizeof(uint32_t));
    if (!a->argb) {
        fprintf(stderr, "gogglecam_capture: argb allocation failed\n");
        return -1;
    }
    a->dec = gc_mjpeg_decoder_new(err, sizeof err);
    if (!a->dec) {
        fprintf(stderr, "gogglecam_capture: decoder init failed: %s\n", err);
        return -1;
    }
    return 0;
}

static int gc_read_exact(int fd, void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, p + got, len - got);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return got == 0 ? 0 : -1; /* 0 = clean EOF at boundary */
        got += (size_t)n;
    }
    return 1;
}

static int gc_run_file(gc_app_t *a, const char *input, int loop,
                       uint64_t max_frames, int duration_s)
{
    int fd = strcmp(input, "-") == 0 ? dup(STDIN_FILENO) : open(input, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "gogglecam_capture: open %s: %s\n", input,
                strerror(errno));
        return -1;
    }
    /* Peek first 4 bytes of a seekable file to decide raw single JPEG vs
     * [u32le len][JPEG].  Pipes/stdin are always treated as framed. */
    int raw_single = 0;
    off_t start_pos = lseek(fd, 0, SEEK_CUR);
    if (start_pos >= 0) {
        uint8_t head[4];
        ssize_t hn = read(fd, head, sizeof head);
        if (hn < 4) {
            close(fd);
            return -1;
        }
        raw_single = (head[0] == 0xff && head[1] == 0xd8);
        if (lseek(fd, start_pos, SEEK_SET) < 0) {
            close(fd);
            return -1;
        }
    }
    uint8_t *buf = NULL;
    size_t cap = 0;
    int rc = 0;
    long start_ms = gc_now_ms();
    do {
        if (raw_single) {
            struct stat st;
            if (fstat(fd, &st) != 0) {
                rc = -1;
                break;
            }
            if ((size_t)st.st_size > cap) {
                uint8_t *nb = realloc(buf, (size_t)st.st_size);
                if (!nb) { rc = -1; break; }
                buf = nb;
                cap = (size_t)st.st_size;
            }
            size_t got = 0;
            while (got < (size_t)st.st_size) {
                ssize_t n = read(fd, buf + got, (size_t)st.st_size - got);
                if (n <= 0)
                    break;
                got += (size_t)n;
            }
            if (got > 0)
                gc_on_jpeg(buf, got, a);
            if (loop && lseek(fd, 0, SEEK_SET) < 0)
                break;
        } else {
            for (;;) {
                if (g_stop)
                    break;
                if (duration_s > 0 && gc_now_ms() - start_ms >= duration_s * 1000L)
                    break;
                if (max_frames && a->frames >= max_frames)
                    break;
                uint8_t lb[4];
                int r = gc_read_exact(fd, lb, 4);
                if (r == 0)
                    break;
                if (r < 0) { rc = -1; break; }
                uint32_t len = (uint32_t)lb[0] | ((uint32_t)lb[1] << 8) |
                               ((uint32_t)lb[2] << 16) | ((uint32_t)lb[3] << 24);
                if (len == 0 || len > GC_UVC_MAX_FRAME_BYTES) {
                    rc = -1;
                    break;
                }
                if (len > cap) {
                    uint8_t *nb = realloc(buf, len);
                    if (!nb) { rc = -1; break; }
                    buf = nb;
                    cap = len;
                }
                r = gc_read_exact(fd, buf, len);
                if (r != 1) { rc = -1; break; }
                gc_on_jpeg(buf, len, a);
            }
            if (rc != 0 || g_stop)
                break;
            if (max_frames && a->frames >= max_frames)
                break;
            if (duration_s > 0 && gc_now_ms() - start_ms >= duration_s * 1000L)
                break;
            if (!loop || lseek(fd, 0, SEEK_SET) < 0)
                break;
        }
    } while (loop && !g_stop &&
             !(max_frames && a->frames >= max_frames) &&
             !(duration_s > 0 && gc_now_ms() - start_ms >= duration_s * 1000L));
    free(buf);
    close(fd);
    return rc;
}

#define USB_ROOT "/sys/bus/usb/devices"

typedef struct {
    gc_app_t *app;
    int fps;
    const gc_uvc_controls_t *controls;
    gc_uvc_capture_t *cap;
} gc_search_t;

static int gc_try_camera(const char *path, int vid, int pid, void *user)
{
    (void)vid; (void)pid;
    gc_search_t *search = user;
    if (g_stop) return 1;
    char err[256] = {0};
    gc_app_t *a = search->app;
    gc_uvc_capture_t *cap = gc_uvc_capture_open(path, a->configured_width,
                                                a->configured_height, search->fps, err, sizeof err);
    if (cap) {
        if (search->controls)
            gc_uvc_capture_set_controls(cap, search->controls);
        if (gc_uvc_capture_start(cap, gc_on_jpeg, a, err, sizeof err) == 0) {
            search->cap = cap;
            return 1;
        }
        gc_uvc_capture_close(cap);
    }
    fprintf(stderr, "gogglecam_capture: %s: %s\n", path, err);
    return 0;
}

static int gc_list_camera(const char *path, int vid, int pid, void *user)
{
    (void)user;
    printf("%04x:%04x %s MJPEG isochronous\n", vid, pid, path);
    return 0;
}

static int gc_run_usbfs(gc_app_t *a, const char *device, int want_vid,
                        int want_pid, int fps,
                        const gc_uvc_controls_t *controls,
                        uint64_t max_frames, int duration_s, int wait_device_s)
{
    long wait_until = gc_now_ms() + (long)wait_device_s * 1000L;
    long last_wait_log_ms = 0;
    gc_search_t search = { a, fps, controls, NULL };
    for (;;) {
        if (g_stop) return -1;
        if (device)
            gc_try_camera(device, 0, 0, &search);
        else if (gc_uvc_scan(USB_ROOT, want_vid, want_pid, gc_try_camera, &search) <= 0)
            fprintf(stderr, "gogglecam_capture: no matching MJPEG webcam found (check host mode and sysfs access)\n");
        if (search.cap) break;
        if (wait_device_s <= 0 || gc_now_ms() >= wait_until)
            return -1;
        if (gc_state_file_exists("capture-off"))
            return -1;
        long now_ms = gc_now_ms();
        if (now_ms - last_wait_log_ms >= 5000) {
            last_wait_log_ms = now_ms;
            gc_log(a->log_path, "waiting for UVC device (%s)", device ? device : "auto");
            gc_write_status(a);
        }
        usleep(500000);
    }
    gc_uvc_capture_t *cap = search.cap;
    printf("gogglecam_capture: %s\n", gc_uvc_capture_description(cap));
    if (controls && gc_uvc_capture_controls_result(cap)[0])
        printf("gogglecam_capture: controls %s\n", gc_uvc_capture_controls_result(cap));
    fflush(stdout);
    gc_log(a->log_path, "start %s", gc_uvc_capture_description(cap));
    if (controls && gc_uvc_capture_controls_result(cap)[0])
        gc_log(a->log_path, "controls %s", gc_uvc_capture_controls_result(cap));

    long start_ms = gc_now_ms();
    int rc = 0;
    while (!g_stop) {
        if (gc_state_file_exists("capture-off"))
            break;
        if (duration_s > 0 && gc_now_ms() - start_ms >= duration_s * 1000L)
            break;
        if (max_frames && a->frames >= max_frames)
            break;
        if (gc_uvc_capture_poll(cap) < 0) {
            gc_log(a->log_path, "USB fatal error; stopping");
            rc = -1;
            break;
        }
    }
    uint64_t uok = 0, uerr = 0, pkts = 0, fok = 0, fdrop = 0;
    gc_uvc_capture_stats(cap, &uok, &uerr, &pkts, &fok, &fdrop);
    printf("gogglecam_capture: stop frames=%llu drops=%llu urbs_ok=%llu "
           "urbs_err=%llu packets=%llu\n",
           (unsigned long long)fok, (unsigned long long)fdrop,
           (unsigned long long)uok, (unsigned long long)uerr,
           (unsigned long long)pkts);
    gc_log(a->log_path,
           "stop frames=%llu drops=%llu urbs_ok=%llu urbs_err=%llu packets=%llu",
           (unsigned long long)fok, (unsigned long long)fdrop,
           (unsigned long long)uok, (unsigned long long)uerr,
           (unsigned long long)pkts);
    gc_uvc_capture_close(cap);
    return rc;
}

static int gc_run_v4l2(gc_app_t *a, const char *device, int fps,
                       const gc_uvc_controls_t *controls,
                       uint64_t max_frames, int duration_s)
{
    if (!device || !*device)
        device = "/dev/video0";
    char err[256];
    gc_v4l2_capture_t *cap = gc_v4l2_capture_open(device, a->configured_width,
                                                  a->configured_height, fps,
                                                  err, sizeof err);
    if (!cap) {
        fprintf(stderr, "gogglecam_capture: V4L2 open failed: %s\n", err);
        return -1;
    }
    if (controls)
        gc_v4l2_capture_set_controls(cap, controls);
    if (gc_v4l2_capture_start(cap, gc_on_jpeg, a, err, sizeof err) != 0) {
        fprintf(stderr, "gogglecam_capture: V4L2 start failed: %s\n", err);
        gc_v4l2_capture_close(cap);
        return -1;
    }
    printf("gogglecam_capture: %s\n", gc_v4l2_capture_description(cap));
    if (controls && gc_v4l2_capture_controls_result(cap)[0]) {
        printf("gogglecam_capture: controls %s\n",
               gc_v4l2_capture_controls_result(cap));
        gc_log(a->log_path, "controls %s", gc_v4l2_capture_controls_result(cap));
    }
    fflush(stdout);
    long start_ms = gc_now_ms();
    int rc = 0;
    while (!g_stop) {
        if (gc_state_file_exists("capture-off"))
            break;
        if (duration_s > 0 && gc_now_ms() - start_ms >= duration_s * 1000L)
            break;
        if (max_frames && a->frames >= max_frames)
            break;
        if (gc_v4l2_capture_poll(cap) < 0) {
            rc = -1;
            break;
        }
    }
    gc_v4l2_capture_close(cap);
    return rc;
}

static void usage(void)
{
    fprintf(stderr,
            "usage: gogglecam_capture [options]\n"
            "  --source usbfs|v4l2|file   capture backend (default usbfs)\n"
            "  --device PATH              /dev/bus/usb/BBB/DDD or /dev/videoN\n"
            "  --input PATH               length-prefixed MJPEG frames for --source file\n"
            "  --vid HEX --pid HEX        filter by vendor and/or product\n"
            "  --list                     list MJPEG USB candidates without opening them\n"
            "  --any-uvc                  scan all brands (default)\n"
            "  --width N --height N       canvas/capture size (default 640x480)\n"
            "  --fps N                    requested capture fps (default 30)\n"
            "  --dynamic-fps 0|1          allow camera to drop fps in low light (UVC AE priority)\n"
            "  --ae-mode N                UVC CT AE mode (1 manual, 2 auto, 4 shutter, 8 aperture)\n"
            "  --exposure N               manual exposure in 100us units (usbfs)\n"
            "  --powerline N             0 off, 1 = 50 Hz, 2 = 60 Hz (usbfs)\n"
            "  --gain N                   raw UVC gain value (usbfs)\n"
            "  --shm PATH                 shared canvas path\n"
            "  --log PATH --status PATH   optional log/status files\n"
            "  --control-dir PATH         watch shot.req and record flag for capture controls\n"
            "  --out-dir PATH             directory for screenshots and recordings\n"
            "  --duration SEC             stop after SEC seconds\n"
            "  --max-frames N             stop after N decoded frames\n"
            "  --wait-device SEC          wait up to SEC s for the UVC device (usbfs)\n"
            "  --loop                     loop --source file\n");
}

int main(int argc, char **argv)
{
    const char *source = "usbfs";
    const char *device = NULL;
    const char *input = NULL;
    char default_shm[256];
    snprintf(default_shm, sizeof default_shm, "%s/cam-canvas.shm",
             gc_mod_state_dir());
    const char *shm_path = default_shm;
    const char *log_path = NULL;
    const char *status_path = NULL;
    const char *control_dir = NULL;
    const char *out_dir = NULL;
    int width = 640, height = 480, fps = 30;
    int want_vid = 0, want_pid = 0, list = 0, loop = 0;
    int duration_s = 0;
    int wait_device_s = 0;
    uint64_t max_frames = 0;
    gc_uvc_controls_t controls;
    gc_uvc_controls_default(&controls);
    /* Keep constant frame rate by default: C920 drops from 30 to 15 fps in
     * low light unless CT_AE_PRIORITY_CONTROL is 0. */
    controls.dynamic_fps = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int has_arg = i + 1 < argc;
        const char *v = has_arg ? argv[i + 1] : NULL;
#define NEED_ARG() (v ? (i++, v) : NULL)
        if (!strcmp(a, "--source")) source = NEED_ARG();
        else if (!strcmp(a, "--device")) device = NEED_ARG();
        else if (!strcmp(a, "--input")) input = NEED_ARG();
        else if (!strcmp(a, "--shm")) shm_path = NEED_ARG();
        else if (!strcmp(a, "--log")) log_path = NEED_ARG();
        else if (!strcmp(a, "--status")) status_path = NEED_ARG();
        else if (!strcmp(a, "--control-dir")) control_dir = NEED_ARG();
        else if (!strcmp(a, "--out-dir")) out_dir = NEED_ARG();
        else if (!strcmp(a, "--width")) { const char *v2 = NEED_ARG(); if (v2) width = atoi(v2); }
        else if (!strcmp(a, "--height")) { const char *v2 = NEED_ARG(); if (v2) height = atoi(v2); }
        else if (!strcmp(a, "--fps") || !strcmp(a, "--vid") || !strcmp(a, "--pid")) {
            int rate = !strcmp(a, "--fps");
            const char *value = NEED_ARG();
            char *end;
            if (!value) return 2;
            long number = strtol(value, &end, rate ? 10 : 16);
            if (*end || number < 1 || number > (rate ? 10000000 : 65535)) {
                fprintf(stderr, "invalid value for %s\n", a);
                return 2;
            }
            if (rate) fps = (int)number;
            else if (!strcmp(a, "--vid")) want_vid = (int)number;
            else want_pid = (int)number;
        }
        else if (!strcmp(a, "--dynamic-fps")) { const char *v2 = NEED_ARG(); if (v2) controls.dynamic_fps = atoi(v2); }
        else if (!strcmp(a, "--ae-mode")) { const char *v2 = NEED_ARG(); if (v2) controls.ae_mode = atoi(v2); }
        else if (!strcmp(a, "--exposure")) { const char *v2 = NEED_ARG(); if (v2) controls.exposure_abs = atoi(v2); }
        else if (!strcmp(a, "--powerline")) { const char *v2 = NEED_ARG(); if (v2) controls.power_line = atoi(v2); }
        else if (!strcmp(a, "--gain")) { const char *v2 = NEED_ARG(); if (v2) controls.gain = atoi(v2); }
        else if (!strcmp(a, "--duration")) { const char *v2 = NEED_ARG(); if (v2) duration_s = atoi(v2); }
        else if (!strcmp(a, "--max-frames")) { const char *v2 = NEED_ARG(); if (v2) max_frames = strtoull(v2, NULL, 10); }
        else if (!strcmp(a, "--wait-device")) { const char *v2 = NEED_ARG(); if (v2) wait_device_s = atoi(v2); }
        else if (!strcmp(a, "--any-uvc")) continue;
        else if (!strcmp(a, "--list")) { list = 1; continue; }
        else if (!strcmp(a, "--loop")) loop = 1;
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(); return 0; }
        else { fprintf(stderr, "unknown arg: %s\n", a); usage(); return 2; }
#undef NEED_ARG
        if (!has_arg && strcmp(a, "--any-uvc") && strcmp(a, "--loop") &&
            strcmp(a, "--help") && strcmp(a, "-h")) {
            fprintf(stderr, "missing value for %s\n", a);
            return 2;
        }
    }
    if (fps < 1) fps = 30;
    if (device && (want_vid || want_pid || list)) {
        fprintf(stderr, "--device cannot be combined with --list or USB filters\n");
        return 2;
    }
    if (list) {
        int count = gc_uvc_scan(USB_ROOT, want_vid, want_pid, gc_list_camera, NULL);
        if (count < 0) { perror(USB_ROOT); return 1; }
        if (!count) fprintf(stderr, "No matching MJPEG webcams found.\n");
        return 0;
    }
    if (width < 1) width = 640;
    if (height < 1) height = 480;
    if ((uint32_t)width > GC_CANVAS_MAX_W || (uint32_t)height > GC_CANVAS_MAX_H) {
        fprintf(stderr, "gogglecam_capture: size %dx%d exceeds canvas max %ux%u\n",
                width, height, GC_CANVAS_MAX_W, GC_CANVAS_MAX_H);
        return 2;
    }
    signal(SIGINT, gc_on_signal);
    signal(SIGTERM, gc_on_signal);
    signal(SIGPIPE, SIG_IGN);

    gc_app_t app;
    memset(&app, 0, sizeof app);
    app.configured_width = width;
    app.configured_height = height;
    app.width = width;
    app.height = height;
    app.log_path = log_path;
    app.status_path = status_path;
    app.source_name = source;
    if (control_dir)
        snprintf(app.control_dir, sizeof app.control_dir, "%s", control_dir);
    if (out_dir) {
        snprintf(app.out_dir, sizeof app.out_dir, "%s", out_dir);
        gc_mkdir_p(app.out_dir);
    }
    if (gc_open_output(&app, shm_path) != 0)
        return 1;
    gc_write_status(&app);

    int rc = 0;
    if (!strcmp(source, "file")) {
        if (!input) {
            fprintf(stderr, "gogglecam_capture: --input required for file source\n");
            rc = 2;
        } else {
            rc = gc_run_file(&app, input, loop, max_frames, duration_s);
        }
    } else if (!strcmp(source, "v4l2")) {
        rc = gc_run_v4l2(&app, device, fps, &controls, max_frames, duration_s);
    } else {
        rc = gc_run_usbfs(&app, device, want_vid, want_pid, fps,
                          &controls, max_frames, duration_s, wait_device_s);
    }
    if (app.avi) {
        uint64_t n = gc_avi_frames(app.avi);
        int arc = gc_avi_close(app.avi);
        app.avi = NULL;
        gc_log(log_path, "record stop %s frames=%llu rc=%d", app.rec_path,
               (unsigned long long)n, arc);
    }
    gc_write_status(&app);
    gc_log(log_path, "exit rc=%d frames=%llu drops=%llu shots=%llu",
           rc, (unsigned long long)app.frames, (unsigned long long)app.drops,
           (unsigned long long)app.shots);
    if (app.dec)
        gc_mjpeg_decoder_free(app.dec);
    if (app.writer_open)
        gc_canvas_writer_close(&app.writer);
    free(app.argb);
    return rc == 0 ? 0 : 1;
}
