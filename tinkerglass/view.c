/* SPDX-License-Identifier: MIT */
#include "tg_ui.h"
#include "tg_gogglecam_contract.h"
#include "uvc/uvc_capture.h"
#include "decode/mjpeg_decode.h"
#include "uvc/v4l2_capture.h"
#include "yuyv.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { W = TG_GOGGLECAM_WIDTH, H = TG_GOGGLECAM_HEIGHT, X = (TG_UI_W - W)/2, Y = (TG_UI_H - H)/2 };

static const struct { int w, h; } modes[] = {
    {TG_GOGGLECAM_LOW_WIDTH, TG_GOGGLECAM_LOW_HEIGHT},
    {W, H},
    {TG_GOGGLECAM_HD_WIDTH, TG_GOGGLECAM_HD_HEIGHT}
};
enum { MODES = sizeof modes / sizeof modes[0] };

typedef struct {
    tg_ui *ui;
    gc_mjpeg_decoder_t *jpeg;
    gc_uvc_capture_t *camera;
    gc_v4l2_capture_t *video;
    int source; /* -2 auto, -1 usbfs, otherwise video node */
    int active, raw;
    long last;
    int failed, mode, native_w, native_h;
} viewer;

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static void heading(viewer *v)
{
    char title[80], source[32];
    int node = v->video ? v->active : v->source;
    if (node >= 0) snprintf(source, sizeof source, "video%d", node);
    else snprintf(source, sizeof source, "%s", v->camera || node == -1 ? "USB" : "Auto");
    if (v->native_w)
        snprintf(title, sizeof title, "%s  %s  Live %dx%d", source,
                 v->raw ? "YUYV" : "MJPEG", v->native_w, v->native_h);
    else
        snprintf(title, sizeof title, "GoggleCam   %s   %dx%d", source,
                 modes[v->mode].w, modes[v->mode].h);
    tg_ui_rect(v->ui, X, Y-54, W, 54, 0, 0xff111c22);
    tg_ui_text(v->ui, TG_FONT_STRONG, X, Y-50, title, 0xff65dace);
}

static int card(viewer *v, const char *message)
{
    tg_ui_rect(v->ui, X-20, Y-64, W+40, H+122, 18, 0xff111c22);
    v->native_w = v->native_h = 0;
    heading(v);
    tg_ui_text(v->ui, TG_FONT_BODY, X+12, Y+H/2, message, 0xffffffff);
    tg_ui_text(v->ui, TG_FONT_SMALL, X, Y+H+12, "U/D camera   L/R size   OK start   BACK exit", 0xffb3c9ce);
    return tg_ui_present(v->ui);
}

static void frame(const uint8_t *data, size_t len, void *ctx)
{
    viewer *v = ctx;
    if (v->failed || now_ms() - v->last < 1000 / TG_GOGGLECAM_FPS) return;
    int w, h;
    uint32_t *dst = tg_ui_pixels(v->ui) + Y*TG_UI_W + X;
    size_t pitch = v->video ? gc_v4l2_layout(v->video, &w, &h) : 0;
    v->raw = pitch != 0;
    if (pitch) {
        if (gc_yuyv(data, len, pitch, w, h, dst, W, H, TG_UI_W)) return;
    } else if (!v->jpeg || gc_mjpeg_decoder_decode(v->jpeg, data, len, dst,
                                                   W, H, TG_UI_W, &w, &h)) return;
    if (w != v->native_w || h != v->native_h) {
        v->native_w = w;
        v->native_h = h;
        heading(v);
    }
    v->last = now_ms();
    if (tg_ui_present(v->ui) != 0) v->failed = 1;
}

static int connect_camera(const char *path, int vid, int pid, void *ctx)
{
    viewer *v = ctx;
    char err[192] = {0};
    v->camera = gc_uvc_capture_open(path, modes[v->mode].w, modes[v->mode].h, TG_GOGGLECAM_FPS, err, sizeof err);
    if (v->camera && !gc_uvc_capture_start(v->camera, frame, v, err, sizeof err)) return 1;
    fprintf(stderr, "GoggleCam %04x:%04x: %s\n", vid, pid, err);
    if (v->camera) gc_uvc_capture_close(v->camera);
    v->camera = NULL;
    return 0;
}

static void stop(viewer *v)
{
    if (v->camera) gc_uvc_capture_close(v->camera);
    if (v->video) gc_v4l2_capture_close(v->video);
    v->camera = NULL;
    v->video = NULL;
}

static void choose(viewer *v, int delta)
{
    int nodes[TG_GOGGLECAM_MAX_NODES+2] = {-2, -1};
    int n = gc_v4l2_nodes(TG_GOGGLECAM_VIDEO_ROOT, nodes+2, TG_GOGGLECAM_MAX_NODES);
    int count = 2 + (n > 0 ? n : 0), i = 0;
    while (i < count && nodes[i] != v->source) i++;
    v->source = i == count ? -2 : nodes[(i+count+delta)%count];
}

static const char *start(viewer *v)
{
    if (v->source != -1) {
        int nodes[TG_GOGGLECAM_MAX_NODES];
        int n = gc_v4l2_nodes(TG_GOGGLECAM_VIDEO_ROOT, nodes, TG_GOGGLECAM_MAX_NODES);
        const char *failure = NULL;
        for (int i = 0; i < n; i++) {
            if (v->source >= 0 && v->source != nodes[i]) continue;
            char path[128], err[192] = {0};
            snprintf(path, sizeof path, "%s%d", TG_GOGGLECAM_VIDEO_PREFIX, nodes[i]);
            failure = "Camera busy or unsupported.";
            v->active = nodes[i];
            v->video = gc_v4l2_webcam(path, modes[v->mode].w, modes[v->mode].h,
                                      TG_GOGGLECAM_FPS, err, sizeof err);
            if (v->video) {
                int w, h;
                if (!v->jpeg && !gc_v4l2_layout(v->video, &w, &h)) {
                    failure = "JPEG decoder unavailable.";
                    stop(v);
                    continue;
                }
                if (!gc_v4l2_capture_start(v->video, frame, v, err, sizeof err)) return NULL;
            }
            if (strstr(err, "Permission denied")) failure = "Camera access denied.";
            else if (strstr(err, "unsupported camera format")) failure = "Needs MJPEG or YUYV.";
            fprintf(stderr, "GoggleCam %s: %s\n", path, err);
            stop(v);
        }
        /* Don't detach a busy kernel camera automatically. */
        if (failure) return failure;
        if (v->source >= 0) return "Selected camera unavailable.";
    }
    if (!v->jpeg) return "JPEG decoder unavailable.";
    int n = gc_uvc_scan(TG_GOGGLECAM_USB_ROOT, 0, 0, connect_camera, v);
    if (v->camera) return NULL;
    return n < 0 ? "USB scan unavailable." :
           n ? "USB camera could not start." : "No compatible camera found.";
}

int main(void)
{
    viewer v = { .mode = 1, .source = -2, .ui = tg_ui_open_popup_at("gogglecam", X-20, Y-64, W+40, H+122) };
    if (!v.ui) return 1;
    char err[192] = {0};
    v.jpeg = gc_mjpeg_decoder_new(err, sizeof err);
    if (v.jpeg) gc_mjpeg_decoder_fit(v.jpeg, 1);
    const char *message = "Connect a powered USB webcam.";
    if (!v.jpeg) fprintf(stderr, "GoggleCam: %s\n", err);
    while (!v.failed) {
        if (message && card(&v, message)) { v.failed = 1; break; }
        message = NULL;
        int key = tg_ui_key(v.ui, (v.camera || v.video) ? 2 : 200);
        if (key == TG_UI_BACK || key == TG_UI_EXIT) break;
        if (key == TG_UI_UP || key == TG_UI_DOWN || key == TG_UI_LEFT || key == TG_UI_RIGHT) {
            stop(&v);
            if (key == TG_UI_UP || key == TG_UI_DOWN) choose(&v, key == TG_UI_UP ? -1 : 1);
            else v.mode = (v.mode + (key == TG_UI_LEFT ? MODES - 1 : 1)) % MODES;
            message = "Press OK to start.";
            continue;
        }
        if (key == TG_UI_OK) {
            stop(&v);
            if (card(&v, "Looking for USB cameras...")) break;
            message = start(&v);
            if (message) continue;
            v.last = now_ms();
        }
        if (!v.camera && !v.video) continue;
        int rc = v.video ? gc_v4l2_capture_poll(v.video) : gc_uvc_capture_poll(v.camera);
        if (rc < 0 || now_ms() - v.last > TG_GOGGLECAM_STALL_MS) {
            if (card(&v, "Video lost. Check USB and retry.")) break;
            stop(&v);
        }
    }
    stop(&v);
    if (v.jpeg) gc_mjpeg_decoder_free(v.jpeg);
    tg_ui_close(v.ui);
    return v.failed;
}
