/* SPDX-License-Identifier: MIT */
#include "tg_ui.h"
#include "tg_gogglecam_contract.h"
#include "uvc/uvc_capture.h"
#include "decode/mjpeg_decode.h"
#include <stdio.h>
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
    char title[80];
    if (v->native_w)
        snprintf(title, sizeof title, "GoggleCam   %dx%d   /   Live %dx%d",
                 modes[v->mode].w, modes[v->mode].h, v->native_w, v->native_h);
    else
        snprintf(title, sizeof title, "GoggleCam   /   Request %dx%d",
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
    tg_ui_text(v->ui, TG_FONT_SMALL, X, Y+H+12, "LEFT/RIGHT  size     OK  start     BACK  close", 0xffb3c9ce);
    return tg_ui_present(v->ui);
}

static void frame(const uint8_t *data, size_t len, void *ctx)
{
    viewer *v = ctx;
    if (v->failed || now_ms() - v->last < 1000 / TG_GOGGLECAM_FPS) return;
    int w, h;
    if (gc_mjpeg_decoder_decode(v->jpeg, data, len, tg_ui_pixels(v->ui) + Y*TG_UI_W + X,
                                W, H, TG_UI_W, &w, &h) != 0) return;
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

int main(void)
{
    viewer v = { .mode = 1, .ui = tg_ui_open_popup_at("gogglecam", X-20, Y-64, W+40, H+122) };
    if (!v.ui) return 1;
    char err[192] = {0};
    v.jpeg = gc_mjpeg_decoder_new(err, sizeof err);
    if (v.jpeg) gc_mjpeg_decoder_fit(v.jpeg, 1);
    const char *message = v.jpeg ? "Connect a powered USB webcam." : "JPEG decoder unavailable.";
    if (!v.jpeg) fprintf(stderr, "GoggleCam: %s\n", err);
    while (!v.failed) {
        if (message && card(&v, message)) { v.failed = 1; break; }
        message = NULL;
        int key = tg_ui_key(v.ui, v.camera ? 2 : 200);
        if (key == TG_UI_BACK || key == TG_UI_EXIT) break;
        if (v.jpeg && (key == TG_UI_LEFT || key == TG_UI_RIGHT)) {
            if (v.camera) gc_uvc_capture_close(v.camera);
            v.camera = NULL;
            v.mode = (v.mode + (key == TG_UI_LEFT ? MODES - 1 : 1)) % MODES;
            message = "Press OK to start this size.";
            continue;
        }
        if (key == TG_UI_OK && v.jpeg) {
            if (v.camera) gc_uvc_capture_close(v.camera);
            v.camera = NULL;
            if (card(&v, "Looking for MJPEG cameras...")) break;
            int n = gc_uvc_scan(TG_GOGGLECAM_USB_ROOT, 0, 0, connect_camera, &v);
            if (!v.camera) {
                message = n < 0 ? "USB scan unavailable." :
                          n ? "Camera could not start." : "No MJPEG webcam found.";
                continue;
            }
            v.last = now_ms();
        }
        /* Never leave a stale camera frame on screen after a stall. */
        if (v.camera && (gc_uvc_capture_poll(v.camera) < 0 || now_ms() - v.last > TG_GOGGLECAM_STALL_MS)) {
            if (card(&v, "Video lost. Check USB and retry.")) break;
            gc_uvc_capture_close(v.camera);
            v.camera = NULL;
        }
    }
    if (v.camera) gc_uvc_capture_close(v.camera);
    if (v.jpeg) gc_mjpeg_decoder_free(v.jpeg);
    tg_ui_close(v.ui);
    return v.failed;
}
