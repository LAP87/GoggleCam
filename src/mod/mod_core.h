/*
 * mod_core.h — pure helpers for the in-UI GoggleCam overlay mod: config
 * parsing and dmabuf surface discovery.  Kept free of device calls so the
 * host tests can exercise them directly.
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef GC_MOD_CORE_H
#define GC_MOD_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GC_SCREEN_W 1920
#define GC_SCREEN_H 1080
#define GC_SCREEN_BYTES (GC_SCREEN_W * GC_SCREEN_H * 4)

#define GC_MOD_DIR       "/data/local/tmp/gogglecam"
#define GC_MOD_CONF      GC_MOD_DIR "/gogglecam.conf"
#define GC_MOD_FLAG_ON   GC_MOD_DIR "/pip-on"
#define GC_MOD_FLAG_OFF  GC_MOD_DIR "/pip-off"
#define GC_MOD_LOG       GC_MOD_DIR "/mod.log"

typedef struct {
    int enabled;       /* pip=1/0 from config (flag file can override) */
    int corner;        /* gc_pip_corner_t */
    int mode;          /* gc_pip_mode_t */
    int margin;
    int width_px;      /* 0 = auto */
    int border_px;
    int alpha;
    uint32_t border_color;
    uint32_t bg_color;
    char shm_path[128];
} gc_mod_config_t;

/* Runtime state directory: $GOGGLECAM_DIR or GC_MOD_DIR. */
const char *gc_mod_state_dir(void);
int gc_state_file_exists(const char *name);

void gc_mod_config_defaults(gc_mod_config_t *cfg);
/* Parse key=value lines; returns number of recognised keys. */
int gc_mod_config_parse(const char *text, gc_mod_config_t *cfg);
void gc_mod_config_load(const char *conf_path, const char *flag_on,
                        const char *flag_off, gc_mod_config_t *cfg);

/*
 * Find start addresses of read/write 1920x1080x4 dmabuf/ion/gralloc
 * mappings in a /proc/self/maps dump.  Returns the number found.
 */
int gc_maps_find_surfaces(const char *text, unsigned long *out, int max);

#ifdef __cplusplus
}
#endif

#endif /* GC_MOD_CORE_H */
