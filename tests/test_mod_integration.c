/*
 * Host integration test for mod_gogglecam.so.
 * Run through tests/test_mod_integration.sh with the host mod + fake HAL in
 * LD_PRELOAD and GOGGLECAM_AUTOSTART=1 / GOGGLECAM_DIR=<tmp>.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gc_test.h"
#include "canvas/canvas_shm.h"
#include "compositor/pip_compose.h"
#include "mod/mod_core.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern int duss_hal_display_push_frame(void *handle, int plane_id, void *frame_buf);
extern unsigned long gc_fake_push_calls(void);

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    CHECK(f != NULL, "open test state file");
    fputs(text, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    CHECK_EQ(argc, 2, "usage: test_mod_integration STATE_DIR");
    const char *dir = argv[1];
    char surf_path[256], conf_path[256], shm_path[256], on_path[256], off_path[256];
    snprintf(surf_path, sizeof surf_path, "%s/dmabuf_surface", dir);
    snprintf(conf_path, sizeof conf_path, "%s/gogglecam.conf", dir);
    snprintf(shm_path, sizeof shm_path, "%s/cam-canvas.shm", dir);
    snprintf(on_path, sizeof on_path, "%s/pip-on", dir);
    snprintf(off_path, sizeof off_path, "%s/pip-off", dir);

    /* 1920x1080 fake GRAP0 dmabuf mapping whose path contains "dmabuf". */
    int sfd = open(surf_path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    CHECK(sfd >= 0, "create surface file");
    CHECK_EQ(ftruncate(sfd, (off_t)GC_SCREEN_BYTES), 0, "size surface file");
    uint32_t *surf = (uint32_t *)mmap(NULL, GC_SCREEN_BYTES,
                                      PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
    CHECK(surf != MAP_FAILED, "mmap surface");
    for (size_t i = 0; i < (size_t)GC_SCREEN_W * GC_SCREEN_H; i++)
        surf[i] = 0xff112233u;

    /* Camera canvas: 64x48 solid red. */
    gc_canvas_writer_t w;
    char err[128];
    CHECK_EQ(gc_canvas_writer_open(&w, shm_path, 64, 48, err, sizeof err), 0,
             "writer open");
    uint32_t cam[64 * 48];
    for (int i = 0; i < 64 * 48; i++)
        cam[i] = 0xffff0000u;
    CHECK_EQ(gc_canvas_publish(&w, cam, 64, 48, 64, 3000, 1000), 0, "publish");

    /* Enable PiP top-right; worker reloads config every 250 ms. */
    char conf[1024];
    snprintf(conf, sizeof conf,
             "pip=1\ncorner=top-right\nmode=pip\nmargin=24\nwidth=480\n"
             "border=3\nborder_color=0xFF2FD3C8\nalpha=255\nshm=%s\n",
             shm_path);
    write_file(conf_path, conf);
    write_file(on_path, "on\n");
    unlink(off_path);

    /* Expected top-right content rect: width 480, height 360 (64:48). */
    gc_pip_cfg_t cfg;
    gc_pip_cfg_default(&cfg, GC_SCREEN_W, GC_SCREEN_H);
    cfg.width_px = 480;
    gc_pip_rect_t r = gc_pip_place(&cfg, 64, 48);
    int cx = r.x + r.w / 2;
    int cy = r.y + r.h / 2;
    int border_x = r.x - 1;
    int border_y = r.y + 10;

    long deadline = now_ms() + 3000;
    int active_seen = 0;
    while (now_ms() < deadline) {
        CHECK_EQ(duss_hal_display_push_frame(NULL, 5, &cfg), 0, "push ok");
        if (surf[(size_t)cy * GC_SCREEN_W + cx] == 0xffff0000u &&
            surf[(size_t)border_y * GC_SCREEN_W + border_x] == 0xff2fd3c8u) {
            active_seen = 1;
            break;
        }
        usleep(15000);
    }
    CHECK(active_seen, "mod drew PiP content + border");
    CHECK_EQ(surf[0], 0xff112233u, "pixel outside PiP untouched");
    CHECK(gc_fake_push_calls() > 0, "real push forwarded");

    /* Disable via pip-off flag; mod restores the backed-up sentinel pixels. */
    write_file(off_path, "off\n");
    long deadline2 = now_ms() + 3000;
    int restored = 0;
    while (now_ms() < deadline2) {
        CHECK_EQ(duss_hal_display_push_frame(NULL, 5, &cfg), 0, "push ok");
        if (surf[(size_t)cy * GC_SCREEN_W + cx] == 0xff112233u &&
            surf[(size_t)border_y * GC_SCREEN_W + border_x] == 0xff112233u) {
            restored = 1;
            break;
        }
        usleep(20000);
    }
    CHECK(restored, "mod restored stock pixels when disabled");
    for (size_t i = 0; i < (size_t)GC_SCREEN_W * GC_SCREEN_H; i++) {
        if (surf[i] != 0xff112233u) {
            fprintf(stderr, "FAIL stock pixel %zu not restored: 0x%08x\n", i,
                    surf[i]);
            return 1;
        }
    }

    munmap(surf, GC_SCREEN_BYTES);
    close(sfd);
    gc_canvas_writer_close(&w);
    unlink(surf_path);
    unlink(shm_path);
    unlink(conf_path);
    unlink(on_path);
    unlink(off_path);
    printf("test_mod_integration: OK (%d checks)\n", g_checks);
    return 0;
}
