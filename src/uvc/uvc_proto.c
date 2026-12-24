/* uvc_proto.c — see uvc_proto.h.  MIT, original GoggleCam code. */
#include "uvc_proto.h"

#include <stdlib.h>
#include <string.h>

#define UVC_DT_CONFIGURATION 0x02
#define UVC_DT_INTERFACE     0x04
#define UVC_DT_ENDPOINT      0x05
#define UVC_DT_CS_INTERFACE  0x24
#define UVC_CLASS_VIDEO      0x0e
#define UVC_SUBCLASS_VC      0x01
#define UVC_SUBCLASS_VS      0x02
#define UVC_VS_INPUT_HEADER        0x01
#define UVC_VS_FORMAT_UNCOMPRESSED 0x04
#define UVC_VS_FRAME_UNCOMPRESSED  0x05
#define UVC_VS_FORMAT_MJPEG        0x06
#define UVC_VS_FRAME_MJPEG         0x07
#define UVC_VC_HEADER              0x01

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int abs_i(int v)
{
    return v < 0 ? -v : v;
}

void gc_uvc_info_init(gc_uvc_dev_desc_t *d)
{
    if (!d)
        return;
    memset(d, 0, sizeof *d);
    d->config_value = -1;
    d->vc_interface = -1;
    d->vs_interface = -1;
    d->camera_terminal_id = -1;
    d->processing_unit_id = -1;
}

uint32_t gc_uvc_isoc_max_packet(uint16_t wMaxPacketSize)
{
    /* USB 2.0 high-speed isochronous: bits 12:11 hold the additional
     * transactions multiplier, bits 10:0 the packet size. */
    uint32_t base = wMaxPacketSize & 0x07ffu;
    uint32_t mult = 1u + ((wMaxPacketSize >> 11) & 0x3u);
    return base * mult;
}

int gc_uvc_parse_config(const uint8_t *buf, size_t len, gc_uvc_dev_desc_t *d)
{
    if (!buf || !d || len < 9)
        return -1;
    gc_uvc_info_init(d);

    int cur_iface = -1;
    int cur_alt = -1;
    int cur_class = 0;
    int cur_subclass = 0;
    int cur_alt_idx = -1;
    int cur_format = -1;
    int vs_iface_from_format = -1;

    size_t off = 0;
    int first = 1;
    while (off + 2 <= len) {
        uint8_t blen = buf[off];
        uint8_t btype = buf[off + 1];
        if (blen < 2 || off + blen > len)
            return -1;

        if (btype == UVC_DT_CONFIGURATION && first) {
            if (blen < 9)
                return -1;
            d->config_value = buf[off + 5];
            off += blen;
            first = 0;
            continue;
        }
        first = 0;

        if (btype == UVC_DT_INTERFACE) {
            if (blen < 9)
                return -1;
            cur_iface = buf[off + 2];
            cur_alt = buf[off + 3];
            cur_class = buf[off + 5];
            cur_subclass = buf[off + 6];
            cur_alt_idx = -1;
            cur_format = -1;
            if (cur_class == UVC_CLASS_VIDEO && cur_subclass == UVC_SUBCLASS_VC) {
                if (d->vc_interface < 0)
                    d->vc_interface = cur_iface;
            } else if (cur_class == UVC_CLASS_VIDEO &&
                       cur_subclass == UVC_SUBCLASS_VS) {
                if (d->vs_interface < 0)
                    d->vs_interface = cur_iface;
                if (d->n_alts < GC_UVC_MAX_ALTS) {
                    gc_uvc_alt_t *a = &d->alts[d->n_alts];
                    memset(a, 0, sizeof *a);
                    a->interface_num = (uint8_t)cur_iface;
                    a->alt_setting = (uint8_t)cur_alt;
                    cur_alt_idx = d->n_alts;
                    /* Only keep alts that carry an endpoint; alt 0 is the
                     * zero-bandwidth setting. */
                }
            }
        } else if (btype == UVC_DT_ENDPOINT) {
            if (blen < 7)
                return -1;
            if (cur_iface >= 0 && cur_class == UVC_CLASS_VIDEO &&
                cur_subclass == UVC_SUBCLASS_VS && cur_alt_idx >= 0) {
                uint8_t ep = buf[off + 2];
                uint8_t attr = buf[off + 3];
                uint16_t wmax = rd16(buf + off + 4);
                int is_isoc = (attr & 0x03) == 0x01;
                if ((ep & 0x80) && is_isoc && d->n_alts < GC_UVC_MAX_ALTS) {
                    gc_uvc_alt_t *a = &d->alts[d->n_alts];
                    memset(a, 0, sizeof *a);
                    a->interface_num = (uint8_t)cur_iface;
                    a->alt_setting = (uint8_t)cur_alt;
                    a->endpoint = ep;
                    a->interval = buf[off + 6];
                    a->raw_max_packet = wmax;
                    a->max_bytes_per_microframe = gc_uvc_isoc_max_packet(wmax);
                    a->is_isoc = 1;
                    cur_alt_idx = d->n_alts;
                    d->n_alts++;
                }
            }
        } else if (btype == UVC_DT_CS_INTERFACE && blen >= 3) {
            uint8_t subtype = buf[off + 2];
            if (cur_class == UVC_CLASS_VIDEO && cur_subclass == UVC_SUBCLASS_VC &&
                subtype == UVC_VC_HEADER) {
                if (blen >= 12) {
                    d->bcd_uvc = rd16(buf + off + 3);
                    uint8_t n = buf[off + 11];
                    if ((size_t)blen >= 12u + n && n >= 1u &&
                        d->vs_interface < 0) {
                        d->vs_interface = buf[off + 12];
                    }
                }
            } else if (cur_class == UVC_CLASS_VIDEO && cur_subclass == UVC_SUBCLASS_VC &&
                       subtype == 0x02 && blen >= 15) {
                /* Camera Terminal: bTerminalID at 3, bControlSize at 14, bmControls at 15. */
                if (d->camera_terminal_id < 0)
                    d->camera_terminal_id = buf[off + 3];
                uint8_t csize = buf[off + 14];
                uint32_t bits = 0;
                for (int i = 0; i < csize && i < 4 && (size_t)off + 15u + (size_t)i < (size_t)off + blen; i++)
                    bits |= (uint32_t)buf[off + 15 + i] << (8 * i);
                d->camera_controls = bits;
            } else if (cur_class == UVC_CLASS_VIDEO && cur_subclass == UVC_SUBCLASS_VC &&
                       subtype == 0x05 && blen >= 8) {
                /* Processing Unit: bUnitID at 3, bControlSize at 7, bmControls at 8. */
                if (d->processing_unit_id < 0)
                    d->processing_unit_id = buf[off + 3];
                uint8_t csize = buf[off + 7];
                uint32_t bits = 0;
                for (int i = 0; i < csize && i < 4 && (size_t)off + 8u + (size_t)i < (size_t)off + blen; i++)
                    bits |= (uint32_t)buf[off + 8 + i] << (8 * i);
                d->processing_controls = bits;
            } else if (cur_class == UVC_CLASS_VIDEO &&
                       cur_subclass == UVC_SUBCLASS_VS) {
                if (subtype == UVC_VS_INPUT_HEADER) {
                    /* No state needed: endpoint descriptors carry the data. */
                } else if (subtype == UVC_VS_FORMAT_MJPEG) {
                    if (blen < 11)
                        return -1;
                    if (d->n_formats < GC_UVC_MAX_FORMATS) {
                        cur_format = d->n_formats++;
                        gc_uvc_format_t *f = &d->formats[cur_format];
                        memset(f, 0, sizeof *f);
                        f->format_index = buf[off + 3];
                        if (vs_iface_from_format < 0)
                            vs_iface_from_format = cur_iface;
                        if (d->vs_interface < 0 && cur_iface >= 0)
                            d->vs_interface = cur_iface;
                    } else {
                        cur_format = -1;
                    }
                } else if (subtype == UVC_VS_FRAME_MJPEG) {
                    if (blen < 26)
                        return -1;
                    if (cur_format >= 0) {
                        gc_uvc_format_t *f = &d->formats[cur_format];
                        if (f->n_frames < GC_UVC_MAX_FRAMES) {
                            gc_uvc_frame_t *fr = &f->frames[f->n_frames++];
                            memset(fr, 0, sizeof *fr);
                            fr->format_index = f->format_index;
                            fr->frame_index = buf[off + 3];
                            fr->width = rd16(buf + off + 5);
                            fr->height = rd16(buf + off + 7);
                            fr->max_bitrate = rd32(buf + off + 13);
                            fr->max_frame_size = rd32(buf + off + 17);
                            fr->default_interval = rd32(buf + off + 21);
                            uint8_t itype = buf[off + 25];
                            if (itype == 0) {
                                if (blen < 38)
                                    return -1;
                                fr->continuous = 1;
                                fr->min_interval = rd32(buf + off + 26);
                                fr->max_interval = rd32(buf + off + 30);
                                fr->step_interval = rd32(buf + off + 34);
                            } else {
                                int navail = (blen - 26) / 4;
                                int n = itype;
                                if (n > navail)
                                    n = navail;
                                if (n > GC_UVC_MAX_INTERVALS)
                                    n = GC_UVC_MAX_INTERVALS;
                                fr->n_intervals = n;
                                for (int i = 0; i < n; i++)
                                    fr->intervals[i] = rd32(buf + off + 26 + 4 * i);
                            }
                        }
                    }
                }
            }
        }
        off += blen;
    }
    if (d->vs_interface < 0)
        d->vs_interface = vs_iface_from_format;
    return 0;
}

static int gc_frame_score(const gc_uvc_frame_t *fr, int want_w, int want_h)
{
    int dw = abs_i((int)fr->width - want_w);
    int dh = abs_i((int)fr->height - want_h);
    /* Prefer exact match; otherwise closeness in both dimensions. */
    return dw * 4 + dh;
}

static uint32_t gc_pick_interval(const gc_uvc_frame_t *fr, int want_fps)
{
    if (want_fps <= 0)
        want_fps = 30;
    uint32_t target = (uint32_t)(10000000 / want_fps);
    if (fr->n_intervals > 0) {
        uint32_t best = fr->intervals[0];
        uint64_t best_diff = UINT64_MAX;
        for (int i = 0; i < fr->n_intervals; i++) {
            uint32_t iv = fr->intervals[i];
            if (!iv)
                continue;
            uint64_t d = iv > target ? (uint64_t)(iv - target)
                                     : (uint64_t)(target - iv);
            /* Prefer the faster (smaller interval) on an exact tie. */
            if (d < best_diff || (d == best_diff && iv < best)) {
                best_diff = d;
                best = iv;
            }
        }
        return best ? best : fr->default_interval;
    }
    if (fr->continuous && fr->min_interval && fr->max_interval) {
        uint32_t v = target;
        if (v < fr->min_interval) v = fr->min_interval;
        if (v > fr->max_interval) v = fr->max_interval;
        if (fr->step_interval > 0 && fr->min_interval <= v) {
            uint32_t steps = (v - fr->min_interval) / fr->step_interval;
            v = fr->min_interval + steps * fr->step_interval;
        }
        return v;
    }
    return fr->default_interval;
}

static int gc_frame_has_fps(const gc_uvc_frame_t *fr, int want_fps)
{
    if (!fr || want_fps <= 0)
        return 0;
    double want = (double)want_fps;
    double tol = want * 0.06;
    if (tol < 0.5) tol = 0.5;
    if (fr->n_intervals > 0) {
        for (int i = 0; i < fr->n_intervals; i++) {
            uint32_t iv = fr->intervals[i];
            if (!iv) continue;
            double fps = 1e7 / (double)iv;
            double diff = fps > want ? fps - want : want - fps;
            if (diff <= tol) return 1;
        }
        return 0;
    }
    if (fr->continuous && fr->min_interval && fr->max_interval) {
        uint32_t lo = fr->min_interval < fr->max_interval ? fr->min_interval : fr->max_interval;
        uint32_t hi = fr->min_interval < fr->max_interval ? fr->max_interval : fr->min_interval;
        /* Smaller interval = faster frame rate. */
        double fps_fast = 1e7 / (double)lo;
        double fps_slow = 1e7 / (double)hi;
        return fps_fast >= want - tol && fps_slow <= want + tol;
    }
    if (fr->default_interval) {
        double fps = 1e7 / (double)fr->default_interval;
        double diff = fps > want ? fps - want : want - fps;
        return diff <= tol;
    }
    return 0;
}

int gc_uvc_select_format(const gc_uvc_dev_desc_t *d, int want_w, int want_h,
                         int want_fps, gc_uvc_selection_t *sel)
{
    if (!d || !sel || d->n_formats <= 0)
        return -1;
    if (want_w <= 0) want_w = 640;
    if (want_h <= 0) want_h = 480;
    if (want_fps <= 0) want_fps = 30;

    const gc_uvc_frame_t *best = NULL;
    int best_score = 0x7fffffff;
    for (int fi = 0; fi < d->n_formats; fi++) {
        const gc_uvc_format_t *f = &d->formats[fi];
        for (int fr_i = 0; fr_i < f->n_frames; fr_i++) {
            const gc_uvc_frame_t *fr = &f->frames[fr_i];
            if (!fr->width || !fr->height)
                continue;
            int score = gc_frame_score(fr, want_w, want_h);
            if (!gc_frame_has_fps(fr, want_fps))
                score += 100000;  /* prefer a frame that actually offers the requested fps */
            if (score < best_score) {
                best_score = score;
                best = fr;
            }
        }
    }
    if (!best)
        return -1;
    sel->format_index = best->format_index;
    sel->frame_index = best->frame_index;
    sel->width = best->width;
    sel->height = best->height;
    sel->interval = gc_pick_interval(best, want_fps);
    sel->max_frame_size = best->max_frame_size;
    return 0;
}

const gc_uvc_alt_t *gc_uvc_choose_alt(const gc_uvc_dev_desc_t *d,
                                      int vs_iface, uint32_t max_payload)
{
    if (!d)
        return NULL;
    const gc_uvc_alt_t *best_fit = NULL;
    const gc_uvc_alt_t *largest = NULL;
    for (int i = 0; i < d->n_alts; i++) {
        const gc_uvc_alt_t *a = &d->alts[i];
        if (!a->is_isoc || !(a->endpoint & 0x80))
            continue;
        if (vs_iface >= 0 && a->interface_num != vs_iface)
            continue;
        if (!largest || a->max_bytes_per_microframe > largest->max_bytes_per_microframe)
            largest = a;
        if (max_payload > 0 && a->max_bytes_per_microframe >= max_payload) {
            if (!best_fit ||
                a->max_bytes_per_microframe < best_fit->max_bytes_per_microframe ||
                (a->max_bytes_per_microframe == best_fit->max_bytes_per_microframe &&
                 a->alt_setting < best_fit->alt_setting)) {
                best_fit = a;
            }
        }
    }
    if (max_payload == 0)
        return largest;
    return best_fit ? best_fit : largest;
}

/* ---------------------------------------------------------------------- */

int gc_uvc_assembler_init(gc_uvc_assembler_t *a, size_t cap,
                          gc_uvc_frame_cb cb, void *user)
{
    if (!a)
        return -1;
    memset(a, 0, sizeof *a);
    if (cap < 4096)
        cap = GC_UVC_MAX_FRAME_BYTES;
    a->buf = (uint8_t *)malloc(cap);
    if (!a->buf)
        return -1;
    a->cap = cap;
    a->cb = cb;
    a->user = user;
    return 0;
}

void gc_uvc_assembler_free(gc_uvc_assembler_t *a)
{
    if (!a)
        return;
    free(a->buf);
    memset(a, 0, sizeof *a);
}

void gc_uvc_assembler_reset(gc_uvc_assembler_t *a)
{
    if (!a)
        return;
    a->len = 0;
    a->active = 0;
    a->bad = 0;
    a->have_fid = 0;
    a->last_fid = 0;
}

static void gc_finish_frame(gc_uvc_assembler_t *a)
{
    if (!a->active)
        return;
    int ok = !a->bad && a->len >= 2 && a->buf[0] == 0xff && a->buf[1] == 0xd8;
    if (ok && !(a->len >= 2 && a->buf[a->len - 2] == 0xff &&
                a->buf[a->len - 1] == 0xd9)) {
        /* Some cameras drop the final EOI bytes on the last iso packet.
         * Supply a synthetic EOI when there is room. */
        if (a->len + 2 <= a->cap) {
            a->buf[a->len++] = 0xff;
            a->buf[a->len++] = 0xd9;
        } else {
            ok = 0;
        }
    }
    if (ok) {
        a->frames_ok++;
        if (a->cb)
            a->cb(a->buf, a->len, a->user);
    } else {
        a->frames_dropped++;
    }
    a->len = 0;
    a->active = 0;
    a->bad = 0;
}

void gc_uvc_assembler_packet(gc_uvc_assembler_t *a, const uint8_t *pkt,
                             size_t len)
{
    if (!a || !pkt || !a->buf)
        return;
    a->packets++;
    if (len < 2) {
        a->bad_packets++;
        return;
    }
    uint8_t hdr_len = pkt[0];
    uint8_t flags = pkt[1];
    if (hdr_len < 2 || hdr_len > len) {
        a->bad_packets++;
        return;
    }
    uint8_t fid = flags & 0x01u;
    int eof = (flags & 0x02u) != 0;
    int err = (flags & 0x40u) != 0;
    const uint8_t *payload = pkt + hdr_len;
    size_t plen = len - hdr_len;

    if (!a->have_fid) {
        a->have_fid = 1;
        a->last_fid = fid;
        a->active = 1;
        a->bad = 0;
        a->len = 0;
    } else if (fid != a->last_fid) {
        /* The FID toggle marks the next frame; finish any open previous
         * frame even if the device omitted EOF. */
        if (a->active)
            gc_finish_frame(a);
        a->last_fid = fid;
        a->active = 1;
        a->bad = 0;
        a->len = 0;
    } else if (!a->active) {
        /* Still in the old FID after EOF: wait for the toggle so we do not
         * glue two frames together. */
        a->out_of_sync++;
        return;
    }

    if (a->active) {
        if (err) {
            a->bad = 1;
        } else if (plen > 0) {
            if (a->len + plen > a->cap) {
                a->bad = 1;
            } else {
                memcpy(a->buf + a->len, payload, plen);
                a->len += plen;
                a->payload_bytes += plen;
            }
        }
        if (eof) {
            if (a->len > 0) {
                gc_finish_frame(a);
            } else {
                /* Empty EOF packet: nothing to deliver, unless marked bad. */
                if (a->bad)
                    a->frames_dropped++;
                a->active = 0;
                a->bad = 0;
                a->len = 0;
            }
        }
    }
}
