/* uvc_capture.c — see uvc_capture.h.  MIT, original GoggleCam code. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "uvc_capture.h"
#include "uvc_proto.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define GC_URB_COUNT   12
#define GC_URB_PACKETS 32

#define GC_UVC_GET_CUR 0x81
#define GC_UVC_SET_CUR 0x01
#define GC_UVC_GET_LEN 0x85
#define GC_UVC_VS_PROBE_CONTROL  0x01
#define GC_UVC_VS_COMMIT_CONTROL 0x02

/* UVC 1.1 video probe/commit control layout (34 bytes). */
struct gc_uvc_ctrl {
    uint16_t bmHint;
    uint8_t bFormatIndex;
    uint8_t bFrameIndex;
    uint32_t dwFrameInterval;
    uint16_t wKeyFrameRate;
    uint16_t wPFrameRate;
    uint16_t wCompQuality;
    uint16_t wCompWindowSize;
    uint16_t wDelay;
    uint32_t dwMaxVideoFrameSize;
    uint32_t dwMaxPayloadTransferSize;
    uint32_t dwClockFrequency;
    uint8_t bmFramingInfo;
    uint8_t bPreferedVersion;
    uint8_t bMinVersion;
    uint8_t bMaxVersion;
} __attribute__((packed));

typedef struct {
    gc_uvc_capture_t *cap;
    struct usbdevfs_urb *urb;
    uint8_t *buffer;
    uint32_t buffer_len;
    int active;
} gc_urb_t;

struct gc_uvc_capture {
    int fd;
    int vc_iface;
    int vs_iface;
    int alt_setting;
    int claimed_vc;
    int claimed_vs;
    int streaming;
    uint8_t endpoint;
    uint16_t raw_max_packet;
    uint32_t pkt_size;
    uint8_t interval;

    gc_uvc_dev_desc_t desc;
    gc_uvc_selection_t sel;
    gc_uvc_alt_t alt;

    gc_uvc_assembler_t assembler;
    int have_assembler;

    gc_urb_t urbs[GC_URB_COUNT];
    int n_urbs;

    uint64_t urbs_ok;
    uint64_t urbs_err;
    uint64_t iso_packets;
    int fatal;
    char description[256];
    gc_uvc_controls_t controls;
    int have_controls;
    char control_result[256];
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

static int gc_read_text(const char *path, char *out, size_t cap)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, out, cap ? cap - 1 : 0);
    close(fd);
    if (n <= 0)
        return -1;
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' ||
                     out[n - 1] == ' ' || out[n - 1] == '\t'))
        out[--n] = '\0';
    return 0;
}

static int gc_read_hex_attr(const char *dir, const char *name, int *val)
{
    char path[512], buf[64];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (gc_read_text(path, buf, sizeof buf) != 0)
        return -1;
    char *end = NULL;
    long v = strtol(buf, &end, 16);
    if (end == buf)
        return -1;
    *val = (int)v;
    return 0;
}

static int gc_read_dec_attr(const char *dir, const char *name, int *val)
{
    char path[512], buf[64];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (gc_read_text(path, buf, sizeof buf) != 0)
        return -1;
    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf)
        return -1;
    *val = (int)v;
    return 0;
}

static int gc_is_c920_pid(int vid, int pid)
{
    if (vid != 0x046d)
        return 0;
    switch (pid) {
    case 0x082d: /* C920 HD Pro Webcam */
    case 0x0892: /* C920 */
    case 0x08e5: /* C920 */
    case 0x085c: /* C920e / related */
        return 1;
    default:
        return 0;
    }
}

static int gc_devnode(int bus, int dev, char *out, size_t cap)
{
    snprintf(out, cap, "/dev/bus/usb/%03d/%03d", bus, dev);
    return 0;
}

int gc_uvc_find_device(char *out, size_t cap, int want_vid, int want_pid,
                       int allow_any)
{
    if (!out || cap < 16)
        return -1;
    DIR *d = opendir("/sys/bus/usb/devices");
    if (!d)
        return -1;
    struct dirent *de;
    int found = -1;
    int any_bus = -1, any_dev = -1;

    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.')
            continue;
        if (strchr(de->d_name, ':'))
            continue; /* interface entry */
        char dir[512];
        snprintf(dir, sizeof dir, "/sys/bus/usb/devices/%s", de->d_name);
        int vid = -1, pid = -1, bus = -1, dev = -1;
        if (gc_read_hex_attr(dir, "idVendor", &vid) != 0 ||
            gc_read_hex_attr(dir, "idProduct", &pid) != 0)
            continue;
        if (gc_read_dec_attr(dir, "busnum", &bus) != 0 ||
            gc_read_dec_attr(dir, "devnum", &dev) != 0)
            continue;
        int match = 0;
        if (want_vid || want_pid)
            match = (vid == want_vid && (want_pid == 0 || pid == want_pid));
        else
            match = gc_is_c920_pid(vid, pid);
        if (match) {
            gc_devnode(bus, dev, out, cap);
            found = 0;
            break;
        }
        if (allow_any && any_bus < 0) {
            any_bus = bus;
            any_dev = dev;
        }
    }
    closedir(d);

    if (found != 0 && allow_any) {
        /* Find a device with a Video Class interface. */
        d = opendir("/sys/bus/usb/devices");
        if (d) {
            while ((de = readdir(d)) != NULL) {
                char *colon = strchr(de->d_name, ':');
                if (!colon)
                    continue;
                char parent[128];
                size_t plen = (size_t)(colon - de->d_name);
                if (plen >= sizeof parent)
                    continue;
                memcpy(parent, de->d_name, plen);
                parent[plen] = 0;
                char dir[512], cls[544];
                snprintf(dir, sizeof dir, "/sys/bus/usb/devices/%s", de->d_name);
                snprintf(cls, sizeof cls, "%s/bInterfaceClass", dir);
                char cbuf[32];
                if (gc_read_text(cls, cbuf, sizeof cbuf) != 0)
                    continue;
                if (strtol(cbuf, NULL, 16) != 0x0e)
                    continue;
                char pdir[512];
                snprintf(pdir, sizeof pdir, "/sys/bus/usb/devices/%s", parent);
                int bus = -1, dev = -1;
                if (gc_read_dec_attr(pdir, "busnum", &bus) == 0 &&
                    gc_read_dec_attr(pdir, "devnum", &dev) == 0) {
                    gc_devnode(bus, dev, out, cap);
                    found = 0;
                    break;
                }
            }
            closedir(d);
        }
    }
    if (found != 0 && any_bus >= 0) {
        (void)any_dev;
        found = -1;
    }
    return found;
}

static int gc_usbfs_control(int fd, uint8_t req_type, uint8_t req,
                            uint16_t value, uint16_t index, void *data,
                            uint16_t len, uint32_t timeout_ms)
{
    struct usbdevfs_ctrltransfer ct;
    memset(&ct, 0, sizeof ct);
    ct.bRequestType = req_type;
    ct.bRequest = req;
    ct.wValue = value;
    ct.wIndex = index;
    ct.wLength = len;
    ct.timeout = timeout_ms;
    ct.data = data;
    int rc = ioctl(fd, USBDEVFS_CONTROL, &ct);
    return rc < 0 ? -1 : rc;
}

static int gc_claim_interface(int fd, int iface, int *claimed)
{
    unsigned int n = (unsigned int)iface;
    if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &n) == 0) {
        *claimed = 1;
        return 0;
    }
    int saved = errno;
    struct usbdevfs_disconnect_claim dc;
    memset(&dc, 0, sizeof dc);
    dc.interface = (unsigned int)iface;
    if (ioctl(fd, USBDEVFS_DISCONNECT_CLAIM, &dc) == 0) {
        *claimed = 1;
        return 0;
    }
    errno = saved;
    return -1;
}

static void gc_release_interface(int fd, int iface, int *claimed)
{
    if (!*claimed)
        return;
    unsigned int n = (unsigned int)iface;
    ioctl(fd, USBDEVFS_RELEASEINTERFACE, &n);
    *claimed = 0;
}

static int gc_set_alt(int fd, int iface, int alt)
{
    struct usbdevfs_setinterface si;
    si.interface = (unsigned int)iface;
    si.altsetting = (unsigned int)alt;
    if (ioctl(fd, USBDEVFS_SETINTERFACE, &si) == 0)
        return 0;
    /* Fallback to the standard SET_INTERFACE control request. */
    return gc_usbfs_control(fd, 0x01, 0x0b, (uint16_t)alt, (uint16_t)iface,
                            NULL, 0, 1000);
}

static int gc_uvc_query(int fd, int iface, uint8_t req, uint8_t control,
                        void *data, uint16_t len)
{
    uint8_t req_type = (req & 0x80) ? 0xa1 : 0x21;
    uint16_t value = (uint16_t)((uint16_t)control << 8);
    return gc_usbfs_control(fd, req_type, req, value, (uint16_t)iface,
                            data, len, 1000) < 0 ? -1 : 0;
}

/* Class-specific control request to a VideoControl unit (camera terminal,
 * processing unit, extension unit): wValue = selector << 8, wIndex = unit << 8 | VC interface. */
static int gc_uvc_unit_query(int fd, int iface, int unit, uint8_t selector, uint8_t req,
                             void *data, uint16_t len)
{
    uint8_t req_type = (req & 0x80) ? 0xa1 : 0x21;
    uint16_t value = (uint16_t)((uint16_t)selector << 8);
    uint16_t index = (uint16_t)(((uint16_t)unit << 8) | (uint16_t)iface);
    return gc_usbfs_control(fd, req_type, req, value, index, data, len, 1000) < 0 ? -1 : 0;
}

void gc_uvc_controls_default(gc_uvc_controls_t *cfg)
{
    if (!cfg)
        return;
    cfg->ae_mode = -1;
    cfg->exposure_abs = -1;
    cfg->power_line = -1;
    cfg->gain = -1;
    cfg->dynamic_fps = -1;
}

void gc_uvc_capture_set_controls(gc_uvc_capture_t *c, const gc_uvc_controls_t *cfg)
{
    if (!c || !cfg)
        return;
    c->controls = *cfg;
    c->have_controls = 1;
}

const char *gc_uvc_capture_controls_result(const gc_uvc_capture_t *c)
{
    return c ? c->control_result : "";
}

static int gc_read_config(gc_uvc_capture_t *c, char *err, size_t errlen)
{
    uint8_t cfg9[9];
    int rc = gc_usbfs_control(c->fd, 0x80, 0x06, 0x0200, 0, cfg9,
                              sizeof cfg9, 1000);
    if (rc < 9) {
        gc_err(err, errlen, "GET_DESCRIPTOR(config,9) failed: %s",
               strerror(errno));
        return -1;
    }
    uint16_t total = (uint16_t)(cfg9[2] | ((uint16_t)cfg9[3] << 8));
    if (total < 9 || total > 4096) {
        gc_err(err, errlen, "bad config descriptor total length %u", total);
        return -1;
    }
    uint8_t *buf = (uint8_t *)malloc(total);
    if (!buf)
        return -1;
    memset(buf, 0, total);
    rc = gc_usbfs_control(c->fd, 0x80, 0x06, 0x0200, 0, buf, total, 1000);
    if (rc < (int)total) {
        gc_err(err, errlen, "GET_DESCRIPTOR(config,%u) failed: %s",
               total, strerror(errno));
        free(buf);
        return -1;
    }
    if (gc_uvc_parse_config(buf, total, &c->desc) != 0) {
        gc_err(err, errlen, "could not parse UVC config descriptors");
        free(buf);
        return -1;
    }
    free(buf);
    if (c->desc.n_formats <= 0) {
        gc_err(err, errlen, "device has no MJPEG streaming format");
        return -1;
    }
    return 0;
}

gc_uvc_capture_t *gc_uvc_capture_open(const char *dev_path,
                                      int width, int height, int fps,
                                      char *err, size_t errlen)
{
    if (!dev_path) {
        gc_err(err, errlen, "no device path");
        return NULL;
    }
    gc_uvc_capture_t *c = (gc_uvc_capture_t *)calloc(1, sizeof *c);
    if (!c) {
        gc_err(err, errlen, "out of memory");
        return NULL;
    }
    gc_uvc_controls_default(&c->controls);
    c->fd = open(dev_path, O_RDWR);
    if (c->fd < 0) {
        gc_err(err, errlen, "open %s: %s", dev_path, strerror(errno));
        free(c);
        return NULL;
    }
    c->vc_iface = -1;
    c->vs_iface = -1;

    uint8_t devdesc[18];
    if (gc_usbfs_control(c->fd, 0x80, 0x06, 0x0100, 0, devdesc,
                         sizeof devdesc, 1000) < 18) {
        gc_err(err, errlen, "GET_DESCRIPTOR(device) failed: %s",
               strerror(errno));
        goto fail;
    }
    int vid = devdesc[8] | (devdesc[9] << 8);
    int pid = devdesc[10] | (devdesc[11] << 8);

    if (gc_read_config(c, err, errlen) != 0)
        goto fail;
    if (gc_uvc_select_format(&c->desc, width, height, fps, &c->sel) != 0) {
        gc_err(err, errlen, "no MJPEG format/frame matched");
        goto fail;
    }
    c->vc_iface = c->desc.vc_interface;
    c->vs_iface = c->desc.vs_interface;
    if (c->vc_iface < 0) c->vc_iface = 0;
    if (c->vs_iface < 0) c->vs_iface = 1;

    double fps_actual = c->sel.interval ? 1e7 / (double)c->sel.interval : 0.0;
    snprintf(c->description, sizeof c->description,
             "%04x:%04x %s fmt=%u frame=%u %ux%u @%.2f fps MJPEG interval=%u",
             vid, pid, dev_path, c->sel.format_index, c->sel.frame_index,
             c->sel.width, c->sel.height, fps_actual, c->sel.interval);
    return c;
fail:
    if (c->fd >= 0)
        close(c->fd);
    free(c);
    return NULL;
}

static int gc_uvc_probe_commit(gc_uvc_capture_t *c, char *err, size_t errlen)
{
    struct gc_uvc_ctrl ctrl;
    memset(&ctrl, 0, sizeof ctrl);
    uint16_t probe_len = 34;
    uint16_t got_len = 0;
    if (gc_uvc_query(c->fd, c->vs_iface, GC_UVC_GET_LEN, GC_UVC_VS_PROBE_CONTROL,
                     &got_len, sizeof got_len) == 0 &&
        got_len >= 26 && got_len <= 64) {
        probe_len = got_len;
    }
    uint8_t buf[64];
    memset(buf, 0, sizeof buf);
    if (gc_uvc_query(c->fd, c->vs_iface, GC_UVC_GET_CUR,
                     GC_UVC_VS_PROBE_CONTROL, buf, probe_len) == 0) {
        memcpy(&ctrl, buf, probe_len < sizeof ctrl ? probe_len : sizeof ctrl);
    }
    ctrl.bmHint = 1; /* dwFrameInterval */
    ctrl.bFormatIndex = c->sel.format_index;
    ctrl.bFrameIndex = c->sel.frame_index;
    ctrl.dwFrameInterval = c->sel.interval;
    memset(buf, 0, sizeof buf);
    memcpy(buf, &ctrl, probe_len < sizeof ctrl ? probe_len : sizeof ctrl);
    if (gc_uvc_query(c->fd, c->vs_iface, GC_UVC_SET_CUR,
                     GC_UVC_VS_PROBE_CONTROL, buf, probe_len) != 0) {
        gc_err(err, errlen, "UVC SET_CUR(PROBE) failed: %s", strerror(errno));
        return -1;
    }
    memset(buf, 0, sizeof buf);
    if (gc_uvc_query(c->fd, c->vs_iface, GC_UVC_GET_CUR,
                     GC_UVC_VS_PROBE_CONTROL, buf, probe_len) != 0) {
        gc_err(err, errlen, "UVC GET_CUR(PROBE) failed: %s", strerror(errno));
        return -1;
    }
    memcpy(&ctrl, buf, probe_len < sizeof ctrl ? probe_len : sizeof ctrl);
    /* Commit exactly what the device negotiated. */
    if (gc_uvc_query(c->fd, c->vs_iface, GC_UVC_SET_CUR,
                     GC_UVC_VS_COMMIT_CONTROL, buf, probe_len) != 0) {
        gc_err(err, errlen, "UVC SET_CUR(COMMIT) failed: %s", strerror(errno));
        return -1;
    }
    memset(buf, 0, sizeof buf);
    if (gc_uvc_query(c->fd, c->vs_iface, GC_UVC_GET_CUR,
                     GC_UVC_VS_COMMIT_CONTROL, buf, probe_len) == 0) {
        memcpy(&ctrl, buf, probe_len < sizeof ctrl ? probe_len : sizeof ctrl);
    }

    c->sel.interval = ctrl.dwFrameInterval ? ctrl.dwFrameInterval : c->sel.interval;
    if (ctrl.bFormatIndex)
        c->sel.format_index = ctrl.bFormatIndex;
    if (ctrl.bFrameIndex)
        c->sel.frame_index = ctrl.bFrameIndex;
    if (!ctrl.dwMaxVideoFrameSize)
        ctrl.dwMaxVideoFrameSize = c->sel.max_frame_size;

    const gc_uvc_alt_t *alt = gc_uvc_choose_alt(&c->desc, c->vs_iface,
                                                 ctrl.dwMaxPayloadTransferSize);
    if (!alt) {
        gc_err(err, errlen, "no isochronous IN alt setting on VS interface %d",
               c->vs_iface);
        return -1;
    }
    c->alt = *alt;
    c->alt_setting = alt->alt_setting;
    c->endpoint = alt->endpoint;
    c->raw_max_packet = alt->raw_max_packet;
    c->pkt_size = alt->max_bytes_per_microframe;
    c->interval = alt->interval;
    if (c->pkt_size < 64)
        c->pkt_size = 64;
    snprintf(c->description + strlen(c->description),
             sizeof c->description - strlen(c->description),
             " alt=%u ep=0x%02x maxpkt=%u payload=%u maxframe=%u",
             c->alt_setting, c->endpoint, c->pkt_size,
             ctrl.dwMaxPayloadTransferSize, ctrl.dwMaxVideoFrameSize);
    return 0;
}

#define UVC_CT_AE_MODE                0x02
#define UVC_CT_AE_PRIORITY_CONTROL    0x03
#define UVC_CT_EXPOSURE_TIME_ABSOLUTE 0x04
#define UVC_PU_GAIN                   0x04
#define UVC_PU_POWER_LINE_FREQUENCY   0x05
#define UVC_CT_UNIT 0
#define UVC_PU_UNIT 1

static void gc_ctl_note(gc_uvc_capture_t *c, const char *fmt, ...)
{
    size_t len = strlen(c->control_result);
    if (len + 4 >= sizeof c->control_result)
        return;
    if (len)
        snprintf(c->control_result + len, sizeof c->control_result - len, " ");
    len = strlen(c->control_result);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->control_result + len, sizeof c->control_result - len, fmt, ap);
    va_end(ap);
}

static void gc_uvc_apply_controls(gc_uvc_capture_t *c)
{
    c->control_result[0] = 0;
    if (!c->have_controls)
        return;
    const gc_uvc_controls_t *cfg = &c->controls;
    int cam = c->desc.camera_terminal_id;
    int pu = c->desc.processing_unit_id;
    if (cam < 0 && (cfg->ae_mode >= 0 || cfg->exposure_abs >= 0))
        gc_ctl_note(c, "no camera terminal id");
    if (pu < 0 && (cfg->power_line >= 0 || cfg->gain >= 0))
        gc_ctl_note(c, "no processing unit id");

    if (cfg->ae_mode >= 0 && cam >= 0) {
        uint8_t v = (uint8_t)cfg->ae_mode, r = 0;
        int rc = gc_uvc_unit_query(c->fd, c->vc_iface, cam, UVC_CT_AE_MODE, GC_UVC_SET_CUR, &v, 1);
        if (rc == 0)
            (void)gc_uvc_unit_query(c->fd, c->vc_iface, cam, UVC_CT_AE_MODE, GC_UVC_GET_CUR, &r, 1);
        gc_ctl_note(c, "ae=%d%s->%u", cfg->ae_mode, rc ? " ERR" : "", r);
    }
    if (cfg->dynamic_fps >= 0 && cam >= 0) {
        uint8_t v = (uint8_t)(cfg->dynamic_fps ? 1 : 0), r = 0;
        int rc = gc_uvc_unit_query(c->fd, c->vc_iface, cam, UVC_CT_AE_PRIORITY_CONTROL, GC_UVC_SET_CUR, &v, 1);
        if (rc == 0)
            (void)gc_uvc_unit_query(c->fd, c->vc_iface, cam, UVC_CT_AE_PRIORITY_CONTROL, GC_UVC_GET_CUR, &r, 1);
        gc_ctl_note(c, "dfps=%d%s->%u", cfg->dynamic_fps ? 1 : 0, rc ? " ERR" : "", r);
    }
    if (cfg->exposure_abs >= 0 && cam >= 0) {
        uint32_t v = (uint32_t)cfg->exposure_abs, r = 0;
        uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
        int rc = gc_uvc_unit_query(c->fd, c->vc_iface, cam, UVC_CT_EXPOSURE_TIME_ABSOLUTE, GC_UVC_SET_CUR, b, 4);
        if (rc == 0) {
            (void)gc_uvc_unit_query(c->fd, c->vc_iface, cam, UVC_CT_EXPOSURE_TIME_ABSOLUTE, GC_UVC_GET_CUR, b, 4);
            r = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
        }
        gc_ctl_note(c, "exp=%u%s->%u", cfg->exposure_abs, rc ? " ERR" : "", r);
    }
    if (cfg->power_line >= 0 && pu >= 0) {
        uint8_t v = (uint8_t)cfg->power_line, r = 0;
        int rc = gc_uvc_unit_query(c->fd, c->vc_iface, pu, UVC_PU_POWER_LINE_FREQUENCY, GC_UVC_SET_CUR, &v, 1);
        if (rc == 0)
            (void)gc_uvc_unit_query(c->fd, c->vc_iface, pu, UVC_PU_POWER_LINE_FREQUENCY, GC_UVC_GET_CUR, &r, 1);
        gc_ctl_note(c, "plf=%d%s->%u", cfg->power_line, rc ? " ERR" : "", r);
    }
    if (cfg->gain >= 0 && pu >= 0) {
        uint16_t v = (uint16_t)cfg->gain, r = 0;
        uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
        int rc = gc_uvc_unit_query(c->fd, c->vc_iface, pu, UVC_PU_GAIN, GC_UVC_SET_CUR, b, 2);
        if (rc == 0) {
            (void)gc_uvc_unit_query(c->fd, c->vc_iface, pu, UVC_PU_GAIN, GC_UVC_GET_CUR, b, 2);
            r = (uint16_t)(b[0] | ((uint16_t)b[1] << 8));
        }
        gc_ctl_note(c, "gain=%d%s->%u", cfg->gain, rc ? " ERR" : "", r);
    }
}

static void gc_urb_destroy(gc_urb_t *u)
{
    if (!u)
        return;
    free(u->urb);
    free(u->buffer);
    u->urb = NULL;
    u->buffer = NULL;
    u->buffer_len = 0;
    u->active = 0;
}

static int gc_urb_submit(gc_urb_t *u)
{
    struct usbdevfs_urb *urb = u->urb;
    urb->type = USBDEVFS_URB_TYPE_ISO;
    urb->endpoint = u->cap->endpoint;
    urb->status = 0;
    urb->flags = USBDEVFS_URB_ISO_ASAP;
    urb->buffer = u->buffer;
    urb->buffer_length = (int)u->buffer_len;
    urb->actual_length = 0;
    urb->start_frame = 0;
    urb->number_of_packets = GC_URB_PACKETS;
    urb->error_count = 0;
    urb->signr = 0;
    urb->usercontext = u;
    for (int i = 0; i < GC_URB_PACKETS; i++) {
        urb->iso_frame_desc[i].length = u->cap->pkt_size;
        urb->iso_frame_desc[i].actual_length = 0;
        urb->iso_frame_desc[i].status = 0;
    }
    if (ioctl(u->cap->fd, USBDEVFS_SUBMITURB, urb) < 0)
        return -1;
    u->active = 1;
    return 0;
}

static void gc_process_urb(gc_uvc_capture_t *c, gc_urb_t *u)
{
    struct usbdevfs_urb *urb = u->urb;
    if (urb->status != 0) {
        c->urbs_err++;
        if (urb->status == -ENODEV || urb->status == -ESHUTDOWN)
            c->fatal = 1;
        return;
    }
    c->urbs_ok++;
    uint32_t pkt = c->pkt_size;
    for (int i = 0; i < GC_URB_PACKETS; i++) {
        struct usbdevfs_iso_packet_desc *d = &urb->iso_frame_desc[i];
        if (d->status != 0 || d->actual_length == 0)
            continue;
        if (d->actual_length > pkt)
            continue;
        c->iso_packets++;
        gc_uvc_assembler_packet(&c->assembler, u->buffer + (size_t)i * pkt,
                                d->actual_length);
    }
}

static void gc_assembler_log_cb(const uint8_t *jpeg, size_t len, void *user)
{
    (void)jpeg;
    (void)len;
    (void)user;
}

int gc_uvc_capture_start(gc_uvc_capture_t *c, gc_uvc_capture_cb cb, void *user,
                         char *err, size_t errlen)
{
    if (!c || c->fd < 0) {
        gc_err(err, errlen, "capture not open");
        return -1;
    }
    if (c->streaming)
        return 0;
    if (gc_claim_interface(c->fd, c->vc_iface, &c->claimed_vc) != 0) {
        gc_err(err, errlen, "claim VC interface %d failed: %s",
               c->vc_iface, strerror(errno));
        goto fail;
    }
    if (gc_claim_interface(c->fd, c->vs_iface, &c->claimed_vs) != 0) {
        gc_err(err, errlen, "claim VS interface %d failed: %s",
               c->vs_iface, strerror(errno));
        goto fail;
    }
    if (gc_set_alt(c->fd, c->vs_iface, 0) != 0) {
        /* Some devices accept SET_INTERFACE only after commit; not fatal. */
    }
    if (gc_uvc_probe_commit(c, err, errlen) != 0)
        goto fail;

    if (gc_set_alt(c->fd, c->vs_iface, c->alt_setting) != 0) {
        gc_err(err, errlen, "SET_INTERFACE(%d, alt %d) failed: %s",
               c->vs_iface, c->alt_setting, strerror(errno));
        goto fail;
    }
    gc_uvc_apply_controls(c);
    if (gc_uvc_assembler_init(&c->assembler, GC_UVC_MAX_FRAME_BYTES, cb, user) != 0) {
        gc_err(err, errlen, "assembler allocation failed");
        goto fail;
    }
    c->have_assembler = 1;
    /* Mark streaming before submitting so the failure path discards any URBs
     * already in flight instead of freeing their buffers underneath usbfs. */
    c->streaming = 1;

    for (int i = 0; i < GC_URB_COUNT; i++) {
        gc_urb_t *u = &c->urbs[i];
        size_t urb_size = sizeof(struct usbdevfs_urb) +
                          GC_URB_PACKETS * sizeof(struct usbdevfs_iso_packet_desc);
        u->cap = c;
        u->urb = (struct usbdevfs_urb *)calloc(1, urb_size);
        u->buffer_len = c->pkt_size * GC_URB_PACKETS;
        u->buffer = (uint8_t *)malloc(u->buffer_len);
        if (!u->urb || !u->buffer) {
            gc_err(err, errlen, "URB allocation failed");
            goto fail;
        }
        u->active = 0;
        c->n_urbs = i;
        if (gc_urb_submit(u) != 0) {
            gc_err(err, errlen, "SUBMITURB failed: %s", strerror(errno));
            goto fail;
        }
    }
    c->n_urbs = GC_URB_COUNT;
    (void)gc_assembler_log_cb;
    return 0;
fail:
    gc_uvc_capture_stop(c);
    return -1;
}

int gc_uvc_capture_poll(gc_uvc_capture_t *c)
{
    if (!c || c->fd < 0 || !c->streaming)
        return -1;
    if (c->fatal)
        return -1;
    int reaped = 0;
    for (;;) {
        struct usbdevfs_urb *reaped_urb = NULL;
        int rc = ioctl(c->fd, USBDEVFS_REAPURBNDELAY, &reaped_urb);
        if (rc < 0) {
            if (errno == EAGAIN)
                break;
            if (errno == ENODEV || errno == ESHUTDOWN) {
                c->fatal = 1;
                return -1;
            }
            break;
        }
        if (!reaped_urb)
            break;
        gc_urb_t *u = (gc_urb_t *)reaped_urb->usercontext;
        if (!u || u < &c->urbs[0] || u >= &c->urbs[GC_URB_COUNT]) {
            c->fatal = 1;
            return -1;
        }
        u->active = 0;
        gc_process_urb(c, u);
        reaped = 1;
        if (c->fatal)
            return -1;
        if (gc_urb_submit(u) != 0) {
            c->fatal = 1;
            return -1;
        }
    }
    if (!reaped)
        usleep(1000);
    return c->fatal ? -1 : 0;
}

void gc_uvc_capture_stop(gc_uvc_capture_t *c)
{
    if (!c)
        return;
    if (c->streaming) {
        int pending = 0;
        for (int i = 0; i < c->n_urbs; i++) {
            gc_urb_t *u = &c->urbs[i];
            if (u->urb && u->active) {
                ioctl(c->fd, USBDEVFS_DISCARDURB, u->urb);
                pending++;
                u->active = 0;
            }
        }
        /* Reap cancelled URBs before freeing their buffers. */
        for (int tries = 0; tries < 500 && pending > 0; tries++) {
            struct usbdevfs_urb *reaped_urb = NULL;
            if (ioctl(c->fd, USBDEVFS_REAPURBNDELAY, &reaped_urb) < 0) {
                if (errno == EAGAIN) {
                    usleep(1000);
                    continue;
                }
                break;
            }
            if (!reaped_urb)
                break;
            gc_urb_t *u = (gc_urb_t *)reaped_urb->usercontext;
            if (u >= &c->urbs[0] && u < &c->urbs[GC_URB_COUNT]) {
                if (pending > 0)
                    pending--;
            }
        }
        c->streaming = 0;
    }
    for (int i = 0; i < GC_URB_COUNT; i++) {
        gc_urb_destroy(&c->urbs[i]);
        c->urbs[i].cap = NULL;
    }
    if (c->have_assembler) {
        gc_uvc_assembler_free(&c->assembler);
        c->have_assembler = 0;
    }
    if (c->fd >= 0 && c->claimed_vs) {
        gc_set_alt(c->fd, c->vs_iface, 0);
    }
    if (c->fd >= 0) {
        gc_release_interface(c->fd, c->vs_iface, &c->claimed_vs);
        gc_release_interface(c->fd, c->vc_iface, &c->claimed_vc);
    }
}

void gc_uvc_capture_close(gc_uvc_capture_t *c)
{
    if (!c)
        return;
    gc_uvc_capture_stop(c);
    if (c->fd >= 0)
        close(c->fd);
    free(c);
}

const char *gc_uvc_capture_description(const gc_uvc_capture_t *c)
{
    return c ? c->description : "";
}

void gc_uvc_capture_stats(const gc_uvc_capture_t *c, uint64_t *urb_ok,
                          uint64_t *urb_err, uint64_t *packets,
                          uint64_t *frames_ok, uint64_t *frames_dropped)
{
    if (!c)
        return;
    if (urb_ok) *urb_ok = c->urbs_ok;
    if (urb_err) *urb_err = c->urbs_err;
    if (packets) *packets = c->iso_packets;
    if (frames_ok) *frames_ok = c->assembler.frames_ok;
    if (frames_dropped) *frames_dropped = c->assembler.frames_dropped;
}
