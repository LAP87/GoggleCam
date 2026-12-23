/*
 * gogglecam_mod.c — in-UI overlay mod for DJI Goggles N3 / Goggles 2.
 *
 * Loads via the OpenDJI odji loader (odji_mod_entry) or as a direct
 * LD_PRELOAD with GOGGLECAM_AUTOSTART=1.  Interposes
 * duss_hal_display_push_frame(), composites the latest camera frame from
 * /data/local/tmp/gogglecam/cam-canvas.shm into the stock 1920x1080 ARGB
 * dmabuf surfaces (PIP or full-screen), and repushes when the stock UI is
 * idle.  While disabled it restores the backed-up stock pixels.
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../canvas/canvas_shm.h"
#include "../compositor/pip_compose.h"
#include "mod_core.h"

#define GC_MAX_SURF 4
#define GC_SCAN_INTERVAL_MS 1000
#define GC_CONF_INTERVAL_MS 250
#define GC_WORKER_INTERVAL_US 12000
#define GC_REPUSH_MIN_MS 18

/* Minimal OpenDJI mod ABI subset (source-compatible layout). */
typedef void (*gc_odji_menu_cb)(void *user_data);
typedef struct gc_odji_mod {
    const char *name;
    const char *version;
    uint32_t api_version;
    int (*init)(void);
    void (*exit)(void);
    int (*register_menu)(const char *label, gc_odji_menu_cb cb, void *user_data);
} gc_odji_mod_t;
#define GC_ODJI_API_VERSION 1u

typedef int (*gc_push_fn)(void *, int, void *);

typedef struct {
    uint32_t *surf;
    int x, y, w, h;
    uint32_t *px;
} gc_backup_t;

static int g_started;
static volatile int g_run;
static pthread_t g_worker;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;

static gc_push_fn g_real_push;
static void *g_last_handle;
static int g_last_plane = -1;
static void *g_last_buf;
static int g_have_args;
static long g_last_push_ms;

static gc_mod_config_t g_conf;
static uint32_t *g_surfs[GC_MAX_SURF];
static int g_nsurf;
static long g_last_scan_ms;
static long g_last_conf_ms;
static gc_backup_t g_backups[GC_MAX_SURF];
static int g_nbackup;

static gc_canvas_reader_t g_reader;
static int g_reader_open;
static gc_canvas_snapshot_t g_snap;
static int g_have_snap;
static uint32_t g_snap_frame_id;
static uint32_t g_last_drawn_id;
static int g_active;
static int g_logged_state;

static void gc_state_path(char *out, size_t cap, const char *name)
{
    snprintf(out, cap, "%s/%s", gc_mod_state_dir(), name);
}

static void gc_log(const char *fmt, ...)
{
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
    char path[256];
    gc_state_path(path, sizeof path, "mod.log");
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        (void)write(fd, line, (size_t)n);
        close(fd);
    }
}

static long gc_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int gc_addr_mapped(const void *p)
{
    if (!p)
        return 0;
    long pg = sysconf(_SC_PAGESIZE);
    if (pg <= 0)
        return 1;
    unsigned char vec = 0;
    return mincore((void *)((uintptr_t)p & ~((uintptr_t)pg - 1u)),
                   (size_t)pg, &vec) == 0;
}

static gc_push_fn gc_resolve_real_push(void)
{
    void *sym = dlsym(RTLD_NEXT, "duss_hal_display_push_frame");
    if (!sym) {
        void *h = dlopen("libduml_hal.so", RTLD_LAZY | RTLD_GLOBAL);
        if (h)
            sym = dlsym(h, "duss_hal_display_push_frame");
    }
    if (!sym) {
        void *h = dlopen("libduml_hal.so", RTLD_LAZY | RTLD_NOLOAD);
        if (h)
            sym = dlsym(h, "duss_hal_display_push_frame");
    }
    return (gc_push_fn)sym;
}

static int gc_scan_surfaces(void)
{
    char buf[65536];
    int fd = open("/proc/self/maps", O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    unsigned long addrs[GC_MAX_SURF];
    int count = gc_maps_find_surfaces(buf, addrs, GC_MAX_SURF);
    for (int i = 0; i < count; i++)
        g_surfs[i] = (uint32_t *)(uintptr_t)addrs[i];
    g_nsurf = count;
    return count;
}

static int gc_surfaces_changed(const uint32_t **old, int nold)
{
    if (nold != g_nsurf)
        return 1;
    for (int i = 0; i < nold; i++) {
        if ((uint32_t *)old[i] != g_surfs[i])
            return 1;
    }
    return 0;
}

static void gc_restore_backups_locked(void)
{
    for (int i = 0; i < g_nbackup; i++) {
        gc_backup_t *b = &g_backups[i];
        if (b->surf && b->px && b->w > 0 && b->h > 0 &&
            gc_addr_mapped(b->surf)) {
            for (int y = 0; y < b->h; y++) {
                memcpy(b->surf + (size_t)(b->y + y) * GC_SCREEN_W + (size_t)b->x,
                       b->px + (size_t)y * (size_t)b->w,
                       (size_t)b->w * sizeof(uint32_t));
            }
        }
        free(b->px);
        memset(b, 0, sizeof *b);
    }
    g_nbackup = 0;
}

static void gc_take_backups_locked(int x, int y, int w, int h)
{
    /* Caller already restored/cleared old backups. */
    g_nbackup = 0;
    for (int i = 0; i < g_nsurf && g_nbackup < GC_MAX_SURF; i++) {
        uint32_t *s = g_surfs[i];
        if (!s || !gc_addr_mapped(s))
            continue;
        gc_backup_t *b = &g_backups[g_nbackup];
        b->px = (uint32_t *)malloc((size_t)w * (size_t)h * sizeof(uint32_t));
        if (!b->px) {
            gc_restore_backups_locked();
            return;
        }
        b->surf = s;
        b->x = x;
        b->y = y;
        b->w = w;
        b->h = h;
        for (int yy = 0; yy < h; yy++) {
            memcpy(b->px + (size_t)yy * (size_t)w,
                   s + (size_t)(y + yy) * GC_SCREEN_W + (size_t)x,
                   (size_t)w * sizeof(uint32_t));
        }
        g_nbackup++;
    }
}

static void gc_make_cfg(gc_pip_cfg_t *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->dst_w = GC_SCREEN_W;
    cfg->dst_h = GC_SCREEN_H;
    cfg->mode = g_conf.mode;
    cfg->corner = g_conf.corner;
    cfg->margin = g_conf.margin;
    cfg->width_px = g_conf.width_px;
    cfg->border_px = g_conf.border_px;
    cfg->border_color = g_conf.border_color;
    cfg->bg_color = g_conf.bg_color;
    cfg->alpha = g_conf.alpha;
    gc_pip_cfg_clamp(cfg);
}

static void gc_draw_locked(void)
{
    if (!g_active || !g_have_snap)
        return;
    gc_pip_cfg_t cfg;
    gc_make_cfg(&cfg);
    for (int i = 0; i < g_nsurf; i++) {
        if (g_surfs[i] && gc_addr_mapped(g_surfs[i])) {
            gc_pip_composite(g_surfs[i], &cfg, g_snap.pixels,
                             (int)g_snap.hdr.width, (int)g_snap.hdr.height,
                             (int)g_snap.hdr.width);
        }
    }
}

static int gc_cfg_equal(const gc_mod_config_t *a, const gc_mod_config_t *b)
{
    return a->enabled == b->enabled && a->corner == b->corner &&
           a->mode == b->mode && a->margin == b->margin &&
           a->width_px == b->width_px && a->border_px == b->border_px &&
           a->alpha == b->alpha && a->border_color == b->border_color &&
           a->bg_color == b->bg_color &&
           strcmp(a->shm_path, b->shm_path) == 0;
}

static void gc_close_reader_locked(void)
{
    if (g_reader_open) {
        gc_canvas_reader_close(&g_reader);
        g_reader_open = 0;
    }
    g_have_snap = 0;
}

static void gc_deactivate_locked(int repush)
{
    if (g_active)
        gc_restore_backups_locked();
    g_active = 0;
    if (repush && g_real_push && g_have_args && g_last_buf &&
        gc_addr_mapped(g_last_buf)) {
        g_real_push(g_last_handle, g_last_plane, g_last_buf);
        g_last_push_ms = gc_now_ms();
    }
}

static void gc_health_signal(void)
{
    static void (*fn)(void);
    static int probed;
    if (!probed) {
        *(void **)(&fn) = dlsym(RTLD_DEFAULT, "odji_health_signal");
        probed = 1;
    }
    if (fn)
        fn();
}

/* Interposed display push: every stock/analog frame gets the latest PIP. */
__attribute__((visibility("default")))
int duss_hal_display_push_frame(void *display_handle, int plane_id,
                                void *frame_buf)
{
    if (!g_real_push)
        g_real_push = gc_resolve_real_push();
    pthread_mutex_lock(&g_mtx);
    g_last_handle = display_handle;
    g_last_plane = plane_id;
    g_last_buf = frame_buf;
    g_have_args = 1;
    if (g_active && g_have_snap)
        gc_draw_locked();
    int rc = g_real_push ? g_real_push(display_handle, plane_id, frame_buf) : 0;
    g_last_push_ms = gc_now_ms();
    pthread_mutex_unlock(&g_mtx);
    if (rc == 0)
        gc_health_signal();
    return rc;
}

static void *gc_worker_main(void *arg)
{
    (void)arg;
    while (g_run) {
        long now = gc_now_ms();
        pthread_mutex_lock(&g_mtx);
        /* Reload config at 4 Hz. */
        if (now - g_last_conf_ms >= GC_CONF_INTERVAL_MS) {
            gc_mod_config_t nc;
            char conf_path[256], on_path[256], off_path[256];
            gc_state_path(conf_path, sizeof conf_path, "gogglecam.conf");
            gc_state_path(on_path, sizeof on_path, "pip-on");
            gc_state_path(off_path, sizeof off_path, "pip-off");
            gc_mod_config_load(conf_path, on_path, off_path, &nc);
            g_last_conf_ms = now;
            if (!gc_cfg_equal(&nc, &g_conf)) {
                int shm_changed = strcmp(nc.shm_path, g_conf.shm_path) != 0;
                int was_active = g_active;
                if (g_active) {
                    gc_restore_backups_locked();
                    g_active = 0;
                }
                if (was_active && g_real_push && g_have_args && g_last_buf &&
                    gc_addr_mapped(g_last_buf)) {
                    g_real_push(g_last_handle, g_last_plane, g_last_buf);
                    g_last_push_ms = gc_now_ms();
                }
                g_conf = nc;
                if (shm_changed)
                    gc_close_reader_locked();
                if (g_logged_state != g_conf.enabled) {
                    gc_log("config: enabled=%d corner=%d mode=%d width=%d alpha=%d",
                           g_conf.enabled, g_conf.corner, g_conf.mode,
                           g_conf.width_px, g_conf.alpha);
                    g_logged_state = g_conf.enabled;
                }
            }
        }

        if (!g_conf.enabled) {
            if (g_active)
                gc_deactivate_locked(1);
            g_last_drawn_id = 0;
            pthread_mutex_unlock(&g_mtx);
            usleep(GC_WORKER_INTERVAL_US);
            continue;
        }

        /* Rescan dmabuf surfaces once a second or when we have none. */
        if (g_nsurf == 0 || now - g_last_scan_ms >= GC_SCAN_INTERVAL_MS) {
            const uint32_t *old[GC_MAX_SURF];
            int nold = g_nsurf;
            for (int i = 0; i < nold; i++)
                old[i] = g_surfs[i];
            int had_active = g_active;
            int old_fd_snapshot_ok = g_have_snap;
            gc_scan_surfaces();
            g_last_scan_ms = now;
            if (gc_surfaces_changed(old, nold)) {
                if (had_active) {
                    gc_restore_backups_locked();
                    g_active = 0;
                    g_have_snap = old_fd_snapshot_ok; /* keep cached pixels */
                }
                gc_log("surfaces=%d", g_nsurf);
            }
        }
        if (g_nsurf == 0) {
            pthread_mutex_unlock(&g_mtx);
            usleep(GC_WORKER_INTERVAL_US);
            continue;
        }

        if (!g_reader_open) {
            char e[128];
            if (gc_canvas_reader_open(&g_reader, g_conf.shm_path, e, sizeof e) == 0) {
                g_reader_open = 1;
                gc_log("reader open %s", g_conf.shm_path);
            }
        }
        int got_new = 0;
        if (g_reader_open) {
            int rr = gc_canvas_read(&g_reader, &g_snap, 3);
            if (rr == 0) {
                if (!g_have_snap || g_snap.hdr.frame_id != g_snap_frame_id) {
                    g_snap_frame_id = g_snap.hdr.frame_id;
                    got_new = 1;
                }
                g_have_snap = 1;
            } else if (rr < 0) {
                /* File replaced/unmapped: reopen on the next tick. */
                gc_close_reader_locked();
            }
        }
        if (!g_have_snap) {
            pthread_mutex_unlock(&g_mtx);
            usleep(GC_WORKER_INTERVAL_US);
            continue;
        }

        gc_pip_cfg_t cfg;
        gc_make_cfg(&cfg);
        gc_pip_rect_t content = gc_pip_place(&cfg, (int)g_snap.hdr.width,
                                             (int)g_snap.hdr.height);
        gc_pip_rect_t outer = gc_pip_outer_rect(&cfg, &content);
        if (outer.w <= 0 || outer.h <= 0) {
            if (g_active)
                gc_deactivate_locked(0);
            pthread_mutex_unlock(&g_mtx);
            usleep(GC_WORKER_INTERVAL_US);
            continue;
        }

        if (!g_active) {
            gc_take_backups_locked(outer.x, outer.y, outer.w, outer.h);
            if (g_nbackup == 0) {
                pthread_mutex_unlock(&g_mtx);
                usleep(GC_WORKER_INTERVAL_US);
                continue;
            }
            g_active = 1;
            g_last_drawn_id = 0;
            gc_log("activate: surfaces=%d rect=%d,%d %dx%d (content %dx%d at %d,%d)",
                   g_nsurf, outer.x, outer.y, outer.w, outer.h,
                   content.w, content.h, content.x, content.y);
        }

        if (got_new || g_last_drawn_id != g_snap_frame_id) {
            gc_draw_locked();
            g_last_drawn_id = g_snap_frame_id;
            /* If the stock UI has not pushed recently, ask the display engine
             * to present the buffer again so an idle screen still updates. */
            if (g_real_push && g_have_args && g_last_buf &&
                gc_addr_mapped(g_last_buf) &&
                now - g_last_push_ms >= GC_REPUSH_MIN_MS) {
                g_real_push(g_last_handle, g_last_plane, g_last_buf);
                g_last_push_ms = gc_now_ms();
                gc_health_signal();
            }
        }
        pthread_mutex_unlock(&g_mtx);
        usleep(GC_WORKER_INTERVAL_US);
    }
    return NULL;
}

static int gc_mod_start(void)
{
    if (g_started)
        return 0;
    g_run = 1;
    g_started = 1;
    g_conf.enabled = 0;
    gc_mod_config_defaults(&g_conf);
    g_last_conf_ms = 0;
    g_last_scan_ms = 0;
    if (pthread_create(&g_worker, NULL, gc_worker_main, NULL) != 0) {
        g_started = 0;
        g_run = 0;
        return -1;
    }
    gc_log("mod start");
    return 0;
}

static void gc_mod_stop(void)
{
    if (!g_started)
        return;
    g_run = 0;
    pthread_join(g_worker, NULL);
    pthread_mutex_lock(&g_mtx);
    if (g_active)
        gc_restore_backups_locked();
    g_active = 0;
    gc_close_reader_locked();
    pthread_mutex_unlock(&g_mtx);
    g_started = 0;
    gc_log("mod stop");
}

static int gc_mod_init_export(void)
{
    return gc_mod_start();
}

static void gc_mod_exit_export(void)
{
    gc_mod_stop();
}

static int gc_register_menu(const char *label, gc_odji_menu_cb cb, void *ud)
{
    (void)cb;
    (void)ud;
    (void)label;
    return 0;
}

static const gc_odji_mod_t GC_ODJI_MOD = {
    .name = "gogglecam",
    .version = "0.1.0",
    .api_version = GC_ODJI_API_VERSION,
    .init = gc_mod_init_export,
    .exit = gc_mod_exit_export,
    .register_menu = gc_register_menu,
};

__attribute__((visibility("default")))
const gc_odji_mod_t *odji_mod_entry(void)
{
    return &GC_ODJI_MOD;
}

__attribute__((constructor))
static void gc_ctor(void)
{
    const char *a = getenv("GOGGLECAM_AUTOSTART");
    if (a && a[0] == '1')
        gc_mod_start();
}
