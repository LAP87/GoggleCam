/* mod_core.c — see mod_core.h.  MIT, original GoggleCam code. */
#include "mod_core.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../compositor/pip_compose.h"
#include "../canvas/canvas_shm.h"

static int gc_str_ieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void gc_set_str(char *dst, size_t cap, const char *src)
{
    if (!cap)
        return;
    snprintf(dst, cap, "%s", src ? src : "");
}

const char *gc_mod_state_dir(void)
{
    const char *d = getenv("GOGGLECAM_DIR");
    if (d && *d)
        return d;
    /* G2 (e3t_zv900) fw 19109 denies su:s0 access to /data/local/tmp; /data
     * root is writable from the root shell.  Some N3 builds (fw 1000+/build
     * 38448) also deny /data/local/tmp to su:s0; /data/local/gogglecam is
     * system_data_file, accessible to both su and dji_glasses.  Keep the
     * OpenDJI tmp convention on hosts without /system/build.prop. */
    static char dir[128];
    static int resolved;
    if (!resolved) {
        snprintf(dir, sizeof dir, "%s", GC_MOD_DIR);
        FILE *f = fopen("/system/build.prop", "r");
        if (f) {
            int is_g2 = 0;
            char line[256];
            while (fgets(line, sizeof line, f)) {
                if (strstr(line, "ro.product.name=e3t_zv900") ||
                    strstr(line, "ro.product.device=e3t_zv900")) {
                    is_g2 = 1;
                    break;
                }
            }
            fclose(f);
            if (is_g2) {
                snprintf(dir, sizeof dir, "/data/gogglecam");
            } else if (access("/data/local/tmp", X_OK | W_OK) != 0) {
                snprintf(dir, sizeof dir, "/data/local/gogglecam");
            }
        }
        resolved = 1;
    }
    return dir;
}

int gc_state_file_exists(const char *name)
{
    char path[256];
    snprintf(path, sizeof path, "%s/%s", gc_mod_state_dir(), name ? name : "");
    return access(path, F_OK) == 0;
}

void gc_mod_config_defaults(gc_mod_config_t *cfg)
{
    if (!cfg)
        return;
    memset(cfg, 0, sizeof *cfg);
    cfg->enabled = 0;
    cfg->corner = GC_PIP_TOP_RIGHT;
    cfg->mode = GC_PIP_MODE_PIP;
    cfg->margin = 24;
    cfg->width_px = 0;
    cfg->border_px = 3;
    cfg->alpha = 255;
    cfg->border_color = 0xFF2FD3C8u;
    cfg->bg_color = 0xFF000000u;
    snprintf(cfg->shm_path, sizeof cfg->shm_path, "%s/cam-canvas.shm",
             gc_mod_state_dir());
}

static int gc_parse_int(const char *v, int *out)
{
    if (!v || !*v)
        return 0;
    char *end = NULL;
    unsigned long n = strtoul(v, &end, 0);
    if (end == v)
        return 0;
    *out = (int)n;
    return 1;
}

int gc_mod_config_parse(const char *text, gc_mod_config_t *cfg)
{
    if (!text || !cfg)
        return 0;
    int keys = 0;
    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[256];
        if (len >= sizeof line)
            len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = 0;
        /* strip leading whitespace and trailing CR/space */
        char *s = line;
        while (*s == ' ' || *s == '\t')
            s++;
        char *e = s + strlen(s);
        while (e > s && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'))
            *--e = 0;
        if (*s && *s != '#' && *s != ';') {
            char *eq = strchr(s, '=');
            if (eq) {
                *eq = 0;
                char *k = s;
                char *v = eq + 1;
                while (*v == ' ' || *v == '\t')
                    v++;
                char *ke = k + strlen(k);
                while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t'))
                    *--ke = 0;
                int iv;
                if (gc_str_ieq(k, "pip") || gc_str_ieq(k, "enabled")) {
                    if (gc_str_ieq(v, "1") || gc_str_ieq(v, "on") ||
                        gc_str_ieq(v, "true") || gc_str_ieq(v, "yes")) {
                        cfg->enabled = 1; keys++;
                    } else if (gc_str_ieq(v, "0") || gc_str_ieq(v, "off") ||
                               gc_str_ieq(v, "false") || gc_str_ieq(v, "no")) {
                        cfg->enabled = 0; keys++;
                    }
                } else if (gc_str_ieq(k, "corner")) {
                    if (gc_str_ieq(v, "top-right")) cfg->corner = GC_PIP_TOP_RIGHT;
                    else if (gc_str_ieq(v, "top-left")) cfg->corner = GC_PIP_TOP_LEFT;
                    else if (gc_str_ieq(v, "bottom-right")) cfg->corner = GC_PIP_BOTTOM_RIGHT;
                    else if (gc_str_ieq(v, "bottom-left")) cfg->corner = GC_PIP_BOTTOM_LEFT;
                    else if (gc_str_ieq(v, "center")) cfg->corner = GC_PIP_CENTER;
                    else if (gc_parse_int(v, &iv)) cfg->corner = iv;
                    keys++;
                } else if (gc_str_ieq(k, "mode")) {
                    if (gc_str_ieq(v, "full") || gc_str_ieq(v, "fullscreen"))
                        cfg->mode = GC_PIP_MODE_FULL;
                    else if (gc_str_ieq(v, "pip"))
                        cfg->mode = GC_PIP_MODE_PIP;
                    else if (gc_parse_int(v, &iv))
                        cfg->mode = iv ? GC_PIP_MODE_FULL : GC_PIP_MODE_PIP;
                    keys++;
                } else if (gc_str_ieq(k, "margin")) {
                    if (gc_parse_int(v, &iv)) { cfg->margin = iv; keys++; }
                } else if (gc_str_ieq(k, "width") || gc_str_ieq(k, "width_px")) {
                    if (gc_parse_int(v, &iv)) { cfg->width_px = iv; keys++; }
                } else if (gc_str_ieq(k, "border") || gc_str_ieq(k, "border_px")) {
                    if (gc_parse_int(v, &iv)) { cfg->border_px = iv; keys++; }
                } else if (gc_str_ieq(k, "alpha")) {
                    if (gc_parse_int(v, &iv)) { cfg->alpha = iv; keys++; }
                } else if (gc_str_ieq(k, "border_color")) {
                    if (gc_parse_int(v, &iv)) {
                        cfg->border_color = (uint32_t)iv;
                        keys++;
                    }
                } else if (gc_str_ieq(k, "bg_color")) {
                    if (gc_parse_int(v, &iv)) {
                        cfg->bg_color = (uint32_t)iv;
                        keys++;
                    }
                } else if (gc_str_ieq(k, "shm") || gc_str_ieq(k, "shm_path")) {
                    gc_set_str(cfg->shm_path, sizeof cfg->shm_path, v);
                    keys++;
                }
            }
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    return keys;
}

void gc_mod_config_load(const char *conf_path, const char *flag_on,
                        const char *flag_off, gc_mod_config_t *cfg)
{
    gc_mod_config_defaults(cfg);
    FILE *f = fopen(conf_path, "r");
    if (f) {
        char buf[4096];
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        gc_mod_config_parse(buf, cfg);
    }
    if (flag_off && access(flag_off, F_OK) == 0)
        cfg->enabled = 0;
    else if (flag_on && access(flag_on, F_OK) == 0)
        cfg->enabled = 1;
}

static int gc_hexval(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

int gc_maps_find_surfaces(const char *text, unsigned long *out, int max)
{
    if (!text || !out || max <= 0)
        return 0;
    int count = 0;
    const char *p = text;
    while (*p && count < max) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        size_t i = 0;
        unsigned long start = 0;
        while (i < len && gc_hexval(p[i]) >= 0) {
            start = (start << 4) | (unsigned long)gc_hexval(p[i]);
            i++;
        }
        if (i > 0 && i < len && p[i] == '-') {
            i++;
            size_t j = i;
            unsigned long end = 0;
            while (j < len && gc_hexval(p[j]) >= 0) {
                end = (end << 4) | (unsigned long)gc_hexval(p[j]);
                j++;
            }
            if (j > i && end > start && (end - start) == GC_SCREEN_BYTES) {
                /* need rw permissions at the start of the perms field */
                const char *perms = p + j;
                while ((size_t)(perms - p) < len && *perms == ' ')
                    perms++;
                int rw = ((size_t)(perms - p) + 2 <= len &&
                          perms[0] == 'r' && perms[1] == 'w');
                int has_name = 0;
                for (size_t k = 0; k + 6 <= len; k++) {
                    if (!memcmp(p + k, "dmabuf", 6) ||
                        !memcmp(p + k, "ion", 3) ||
                        !memcmp(p + k, "gralloc", 7)) {
                        has_name = 1;
                        break;
                    }
                }
                if (rw && has_name)
                    out[count++] = start;
            }
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    return count;
}
