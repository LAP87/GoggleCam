/* SPDX-License-Identifier: MIT */
#include "gc_test.h"
#define main preview
#include "../tinkerglass/view.c"
#undef main

static uint32_t pixels[TG_UI_W * TG_UI_H];
static uint8_t jpeg[100000];
static size_t size;
static int ui_token, step, scans, closed, frames, lost, live;
struct gc_uvc_capture { gc_uvc_capture_cb deliver; viewer *app; };

tg_ui *tg_ui_open_popup_at(const char *name, int x, int y, int w, int h)
{
    CHECK(x >= 0 && y >= 0 && x+w <= TG_UI_W && y+h <= TG_UI_H, "popup bounds");
    return (tg_ui *)&ui_token;
}
uint32_t *tg_ui_pixels(tg_ui *ui) { return pixels; }
void tg_ui_rect(tg_ui *ui, int x, int y, int w, int h, int r, uint32_t color)
{
    for (int j = y; j < y+h; j++)
        for (int i = x; i < x+w; i++) pixels[j*TG_UI_W+i] = color;
}
int tg_ui_text(tg_ui *ui, int font, int x, int y, const char *s, uint32_t color)
{
    if (strstr(s, "Live 320x240")) live++;
    if (strstr(s, "Video lost")) lost++;
    return 0;
}
int tg_ui_present(tg_ui *ui)
{
    if (pixels[(Y+H/2)*TG_UI_W+X+W/2] != 0xff111c22) frames++;
    return 0;
}
void tg_ui_close(tg_ui *ui) { CHECK(closed == 5, "all cameras released before UI"); }
int tg_ui_key(tg_ui *ui, int timeout)
{
    static const int keys[] = {TG_UI_OK, TG_UI_OK, TG_UI_NONE, TG_UI_OK, TG_UI_OK,
        TG_UI_RIGHT, TG_UI_OK, TG_UI_RIGHT, TG_UI_OK, TG_UI_LEFT, TG_UI_BACK};
    CHECK(step < 11, "Back exits");
    if (!step) CHECK(!scans, "no automatic capture");
    return keys[step++];
}
int gc_uvc_scan(const char *root, int vid, int pid, gc_uvc_visit_fn visit, void *ctx)
{
    if (++scans == 1) return 0;
    CHECK(visit("mock", 0x1234, 1, ctx), "camera started");
    return 1;
}
gc_uvc_capture_t *gc_uvc_capture_open(const char *path, int w, int h, int fps, char *err, size_t cap)
{
    int mode = step == 7 ? 2 : step == 9 ? 0 : 1;
    CHECK(w == modes[mode].w && h == modes[mode].h && fps == TG_GOGGLECAM_FPS, "requested mode");
    return calloc(1, sizeof(gc_uvc_capture_t));
}
int gc_uvc_capture_start(gc_uvc_capture_t *c, gc_uvc_capture_cb cb, void *ctx, char *err, size_t n)
{
    c->deliver = cb;
    c->app = ctx;
    return 0;
}
int gc_uvc_capture_poll(gc_uvc_capture_t *c)
{
    viewer *app = c->app;
    if (step == 3) return -1;
    if (step == 4) app->last -= TG_GOGGLECAM_STALL_MS + 1;
    else {
        app->last -= 100;
        c->deliver(jpeg, size, app);
    }
    return 0;
}
void gc_uvc_capture_close(gc_uvc_capture_t *c) { free(c); closed++; }

int main(void)
{
    FILE *f = fopen("build/preview.fixture", "rb");
    CHECK(f && fseek(f, 4, SEEK_SET) == 0, "fixture");
    size = fread(jpeg, 1, sizeof jpeg, f);
    fclose(f);
    CHECK(preview() == 0, "viewer exited");
    CHECK(frames == 4 && live == 4 && lost == 2 && scans == 6, "preview, unplug, stall, retry");
    puts("test_tinkerglass: OK");
}
