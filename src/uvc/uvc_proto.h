/*
 * uvc_proto.h — pure UVC 1.1 descriptor parser, stream selection and
 * isochronous payload reassembler.  No kernel/USB calls here, so the whole
 * protocol layer is host-testable.
 *
 * MIT licensed.  Original GoggleCam code; protocol definitions follow the
 * public USB Video Class specification and <linux/usb/video.h>.
 */
#ifndef GC_UVC_PROTO_H
#define GC_UVC_PROTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GC_UVC_MAX_FORMATS  8
#define GC_UVC_MAX_FRAMES   24
#define GC_UVC_MAX_INTERVALS 16
#define GC_UVC_MAX_ALTS     8

/* C920 / UVC default maximum MJPEG frame buffer in userspace. */
#define GC_UVC_MAX_FRAME_BYTES (4u * 1024u * 1024u)

typedef struct {
    uint8_t format_index;
    uint8_t frame_index;
    uint16_t width;
    uint16_t height;
    uint32_t max_frame_size;
    uint32_t max_bitrate;
    uint32_t default_interval; /* 100 ns units */
    int continuous;
    uint32_t min_interval;
    uint32_t max_interval;
    uint32_t step_interval;
    int n_intervals;
    uint32_t intervals[GC_UVC_MAX_INTERVALS]; /* 100 ns units */
} gc_uvc_frame_t;

typedef struct {
    uint8_t format_index;
    int n_frames;
    gc_uvc_frame_t frames[GC_UVC_MAX_FRAMES];
} gc_uvc_format_t;

typedef struct {
    uint8_t interface_num;
    uint8_t alt_setting;
    uint8_t endpoint;
    uint8_t interval;
    uint16_t raw_max_packet;
    uint32_t max_bytes_per_microframe;
    int is_isoc;
} gc_uvc_alt_t;

typedef struct {
    int config_value;
    int vc_interface;
    int vs_interface;
    int n_alts;
    gc_uvc_alt_t alts[GC_UVC_MAX_ALTS];
    int n_formats;
    gc_uvc_format_t formats[GC_UVC_MAX_FORMATS];
    /* VideoControl unit ids and advertised control bitmaps. */
    int camera_terminal_id;
    int processing_unit_id;
    uint32_t camera_controls;
    uint32_t processing_controls;
    uint16_t bcd_uvc;
} gc_uvc_dev_desc_t;

typedef struct {
    uint8_t format_index;
    uint8_t frame_index;
    uint16_t width;
    uint16_t height;
    uint32_t interval;
    uint32_t max_frame_size;
} gc_uvc_selection_t;

void gc_uvc_info_init(gc_uvc_dev_desc_t *d);

/*
 * Parse a complete configuration descriptor blob (starting at the 9-byte
 * configuration descriptor).  Returns 0 on success, -1 on malformed data.
 */
int gc_uvc_parse_config(const uint8_t *buf, size_t len, gc_uvc_dev_desc_t *d);

/* Pick the MJPEG format/frame closest to want_w x want_h at want_fps. */
int gc_uvc_select_format(const gc_uvc_dev_desc_t *d, int want_w, int want_h,
                         int want_fps, gc_uvc_selection_t *sel);

/* Effective bytes per microframe for a USB isoc wMaxPacketSize value. */
uint32_t gc_uvc_isoc_max_packet(uint16_t wMaxPacketSize);

/* Pick the smallest isochronous alt setting that fits max_payload bytes. */
const gc_uvc_alt_t *gc_uvc_choose_alt(const gc_uvc_dev_desc_t *d,
                                      int vs_iface, uint32_t max_payload);

/* ---------------------------------------------------------------------- */
/* Isochronous payload reassembler (one payload header per iso packet).   */

typedef void (*gc_uvc_frame_cb)(const uint8_t *jpeg, size_t len, void *user);

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
    int active;
    int bad;
    int have_fid;
    uint8_t last_fid;
    uint64_t packets;
    uint64_t payload_bytes;
    uint64_t frames_ok;
    uint64_t frames_dropped;
    uint64_t bad_packets;
    uint64_t out_of_sync;
    gc_uvc_frame_cb cb;
    void *user;
} gc_uvc_assembler_t;

int gc_uvc_assembler_init(gc_uvc_assembler_t *a, size_t cap,
                          gc_uvc_frame_cb cb, void *user);
void gc_uvc_assembler_free(gc_uvc_assembler_t *a);
void gc_uvc_assembler_reset(gc_uvc_assembler_t *a);
/* Feed one completed isochronous packet (including UVC payload header). */
void gc_uvc_assembler_packet(gc_uvc_assembler_t *a, const uint8_t *pkt,
                             size_t len);

#ifdef __cplusplus
}
#endif

#endif /* GC_UVC_PROTO_H */
