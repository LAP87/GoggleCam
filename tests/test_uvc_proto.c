#include "gc_test.h"
#include "uvc/uvc_capture.h"
#include <sys/stat.h>
#include <unistd.h>
#include "uvc/uvc_proto.h"

static size_t add_u8(uint8_t *b, size_t off, uint8_t v)
{
    b[off] = v;
    return off + 1;
}

static size_t add_u16(uint8_t *b, size_t off, uint16_t v)
{
    b[off] = (uint8_t)(v & 0xff);
    b[off + 1] = (uint8_t)(v >> 8);
    return off + 2;
}

static size_t add_u32(uint8_t *b, size_t off, uint32_t v)
{
    b[off] = (uint8_t)(v & 0xff);
    b[off + 1] = (uint8_t)((v >> 8) & 0xff);
    b[off + 2] = (uint8_t)((v >> 16) & 0xff);
    b[off + 3] = (uint8_t)((v >> 24) & 0xff);
    return off + 4;
}

static size_t add_frame_mjpeg(uint8_t *b, size_t off, uint8_t idx,
                              uint16_t w, uint16_t h, uint32_t max_frame_size,
                              uint32_t default_iv)
{
    size_t p = off;
    p = add_u8(b, p, 30); /* bLength */
    p = add_u8(b, p, 0x24);
    p = add_u8(b, p, 0x07); /* VS_FRAME_MJPEG */
    p = add_u8(b, p, idx);
    p = add_u8(b, p, 0); /* bmCapabilities */
    p = add_u16(b, p, w);
    p = add_u16(b, p, h);
    p = add_u32(b, p, 100000); /* min bitrate */
    p = add_u32(b, p, 10000000); /* max bitrate */
    p = add_u32(b, p, max_frame_size);
    p = add_u32(b, p, default_iv);
    p = add_u8(b, p, 1); /* one discrete interval */
    p = add_u32(b, p, default_iv);
    return p;
}

static size_t build_config(uint8_t *b)
{
    size_t p = 0;
    p = add_u8(b, p, 9);
    p = add_u8(b, p, 0x02);
    p = add_u16(b, p, 0); /* total length patched later */
    p = add_u8(b, p, 2); /* bNumInterfaces */
    p = add_u8(b, p, 1); /* bConfigurationValue */
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0x80);
    p = add_u8(b, p, 0x32);

    /* VC interface 0, alt 0 */
    p = add_u8(b, p, 9);
    p = add_u8(b, p, 0x04);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0x0e);
    p = add_u8(b, p, 0x01);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);

    /* VC header: 1 streaming interface, interface 1 */
    p = add_u8(b, p, 13);
    p = add_u8(b, p, 0x24);
    p = add_u8(b, p, 0x01);
    p = add_u16(b, p, 0x0110);
    p = add_u16(b, p, 0x000a);
    p = add_u32(b, p, 48000000);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 1);

    /* VS interface 1, alt 0 */
    p = add_u8(b, p, 9);
    p = add_u8(b, p, 0x04);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0x0e);
    p = add_u8(b, p, 0x02);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);

    /* VS input header (14 bytes incl. one bmaControls byte) */
    p = add_u8(b, p, 14);
    p = add_u8(b, p, 0x24);
    p = add_u8(b, p, 0x01);
    p = add_u8(b, p, 1);
    p = add_u16(b, p, 0x002b);
    p = add_u8(b, p, 0x81);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 0);

    /* MJPEG format 1, two frames */
    p = add_u8(b, p, 11);
    p = add_u8(b, p, 0x24);
    p = add_u8(b, p, 0x06);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 2);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 4);
    p = add_u8(b, p, 3);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);

    p = add_frame_mjpeg(b, p, 1, 640, 480, 640 * 480 * 2, 333333);
    p = add_frame_mjpeg(b, p, 2, 1280, 720, 1280 * 720 * 2, 333333);

    /* VS alt 1: 0x1400 -> 3072 B/microframe */
    p = add_u8(b, p, 9);
    p = add_u8(b, p, 0x04);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 0x0e);
    p = add_u8(b, p, 0x02);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 7);
    p = add_u8(b, p, 0x05);
    p = add_u8(b, p, 0x81);
    p = add_u8(b, p, 0x01);
    p = add_u16(b, p, 0x1400);
    p = add_u8(b, p, 1);

    /* VS alt 2: 0x0c00 -> 2048 B/microframe */
    p = add_u8(b, p, 9);
    p = add_u8(b, p, 0x04);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 2);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 0x0e);
    p = add_u8(b, p, 0x02);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 7);
    p = add_u8(b, p, 0x05);
    p = add_u8(b, p, 0x81);
    p = add_u8(b, p, 0x01);
    p = add_u16(b, p, 0x0c00);
    p = add_u8(b, p, 1);

    /* VS alt 3: 0x0400 -> 1024 B/microframe */
    p = add_u8(b, p, 9);
    p = add_u8(b, p, 0x04);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 3);
    p = add_u8(b, p, 1);
    p = add_u8(b, p, 0x0e);
    p = add_u8(b, p, 0x02);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 0);
    p = add_u8(b, p, 7);
    p = add_u8(b, p, 0x05);
    p = add_u8(b, p, 0x81);
    p = add_u8(b, p, 0x01);
    p = add_u16(b, p, 0x0400);
    p = add_u8(b, p, 1);

    /* patch total length */
    b[2] = (uint8_t)(p & 0xff);
    b[3] = (uint8_t)((p >> 8) & 0xff);
    return p;
}

static int visit_camera(const char *path, int vid, int pid, void *user)
{
    int *mask = user;
    CHECK(vid == 0x1234 || vid == 0x046d, "unexpected vendor");
    CHECK(pid == 1 || pid == 2, "unexpected product");
    CHECK(!strcmp(path, pid == 1 ? "/dev/bus/usb/002/010" : "/dev/bus/usb/002/011"),
          "decimal bus and device");
    *mask |= pid;
    return 0;
}

static void test_scan(void)
{
    char root[] = "/tmp/gc-scan-XXXXXX";
    CHECK(mkdtemp(root) != NULL, "mock sysfs");
    const char *attrs[] = { "busnum", "devnum", "descriptors" };
    char path[128], dir[80];
    for (int i = 0; i < 4; i++) {
        snprintf(dir, sizeof dir, "%s/2-%d", root, i);
        CHECK(mkdir(dir, 0700) == 0, "mock device");
        uint8_t data[530] = {18, 1};
        data[8] = i == 1 ? 0x6d : 0x34;
        data[9] = i == 1 ? 0x04 : 0x12;
        data[10] = (uint8_t)(i + 1);
        size_t n = 18 + build_config(data + 18);
        if (i == 2) n--; /* truncated */
        if (i == 3) {
            for (size_t j = 18; j < n; j += data[j])
                if (data[j + 1] == 5) data[j + 3] = 2; /* bulk only */
        }
        for (int j = 0; j < 3; j++) {
            snprintf(path, sizeof path, "%s/%s", dir, attrs[j]);
            FILE *f = fopen(path, "wb");
            CHECK(f != NULL, "mock attribute");
            if (j == 2) CHECK(fwrite(data, 1, n, f) == n, "write descriptors");
            else fprintf(f, "%d\n", j ? 10 + i : 2);
            fclose(f);
        }
    }
    int mask = 0;
    CHECK(gc_uvc_scan(root, 0, 0, visit_camera, &mask) == 2 && mask == 3, "all brands");
    mask = 0;
    CHECK(gc_uvc_scan(root, 0x1234, 0, visit_camera, &mask) == 1 && mask == 1, "vendor");
    mask = 0;
    CHECK(gc_uvc_scan(root, 0, 2, visit_camera, &mask) == 1 && mask == 2, "product");
    CHECK(gc_uvc_scan(root, 0x1234, 2, visit_camera, &mask) == 0, "no fallback on mismatch");
    for (int i = 0; i < 4; i++) {
        snprintf(dir, sizeof dir, "%s/2-%d", root, i);
        for (int j = 0; j < 3; j++) {
            snprintf(path, sizeof path, "%s/%s", dir, attrs[j]);
            unlink(path);
        }
        rmdir(dir);
    }
    rmdir(root);
}

static void test_parse(void)
{
    uint8_t cfg[512];
    size_t n = build_config(cfg);
    gc_uvc_dev_desc_t d;
    CHECK_EQ(gc_uvc_parse_config(cfg, n, &d), 0, "parse config");
    CHECK_EQ(d.config_value, 1, "config value");
    CHECK_EQ(d.vc_interface, 0, "vc interface");
    CHECK_EQ(d.vs_interface, 1, "vs interface");
    CHECK_EQ(d.n_formats, 1, "one MJPEG format");
    CHECK_EQ(d.formats[0].format_index, 1, "format index");
    CHECK_EQ(d.formats[0].n_frames, 2, "two frames");
    CHECK_EQ(d.formats[0].frames[0].width, 640, "frame1 width");
    CHECK_EQ(d.formats[0].frames[0].height, 480, "frame1 height");
    CHECK_EQ(d.formats[0].frames[0].max_frame_size, 640 * 480 * 2, "frame1 size");
    CHECK_EQ(d.formats[0].frames[0].n_intervals, 1, "frame1 intervals");
    CHECK_EQ(d.formats[0].frames[0].intervals[0], 333333, "frame1 interval");
    CHECK_EQ(d.formats[0].frames[1].width, 1280, "frame2 width");
    CHECK_EQ(d.formats[0].frames[1].height, 720, "frame2 height");
    CHECK_EQ(d.n_alts, 3, "three alt settings");
    CHECK_EQ(d.alts[0].alt_setting, 1, "alt1");
    CHECK_EQ(d.alts[0].max_bytes_per_microframe, 3072, "alt1 effective packet");
    CHECK_EQ(d.alts[1].alt_setting, 2, "alt2");
    CHECK_EQ(d.alts[1].max_bytes_per_microframe, 2048, "alt2 effective packet");
    CHECK_EQ(d.alts[2].alt_setting, 3, "alt3");
    CHECK_EQ(d.alts[2].max_bytes_per_microframe, 1024, "alt3 effective packet");
    CHECK_EQ(d.alts[2].endpoint, 0x81, "alt3 endpoint");
    CHECK_EQ(d.alts[2].is_isoc, 1, "alt3 is isoc");

    /* truncation / garbage */
    CHECK_EQ(gc_uvc_parse_config(cfg, 5, &d), -1, "short config rejected");
    uint8_t bad[9] = {9, 2, 9, 0, 1, 1, 0, 0x80, 0x32};
    CHECK_EQ(gc_uvc_parse_config(bad, sizeof bad, &d), 0, "empty config parses");
    CHECK_EQ(d.n_formats, 0, "empty config no formats");

    gc_uvc_selection_t sel;
    CHECK_EQ(gc_uvc_select_format(&d, 640, 480, 30, &sel), -1, "no format");
    CHECK_EQ(gc_uvc_parse_config(cfg, n, &d), 0, "reparse");
    CHECK_EQ(gc_uvc_select_format(&d, 640, 480, 30, &sel), 0, "select 640x480");
    CHECK_EQ(sel.format_index, 1, "sel fmt");
    CHECK_EQ(sel.frame_index, 1, "sel frame1");
    CHECK_EQ(sel.width, 640, "sel width");
    CHECK_EQ(sel.interval, 333333, "sel interval");
    CHECK_EQ(gc_uvc_select_format(&d, 1280, 720, 30, &sel), 0, "select 720p");
    CHECK_EQ(sel.frame_index, 2, "sel frame2");
    CHECK_EQ(gc_uvc_select_format(&d, 800, 600, 25, &sel), 0, "nearest format");
    CHECK_EQ(sel.frame_index, 1, "nearest picks 640x480");
    /* A frame that offers the requested fps beats a closer resolution. */
    gc_uvc_dev_desc_t d60 = d;
    d60.formats[0].frames[1].n_intervals = 1;
    d60.formats[0].frames[1].intervals[0] = 166666; /* 720p60 */
    CHECK_EQ(gc_uvc_select_format(&d60, 640, 480, 60, &sel), 0, "select 60fps");
    CHECK_EQ(sel.frame_index, 2, "720p60 preferred over 480p30");
    CHECK_EQ(sel.interval, 166666, "60fps interval");
    CHECK_EQ(gc_uvc_select_format(&d, 640, 480, 60, &sel), 0, "fallback when no 60fps");
    CHECK_EQ(sel.frame_index, 1, "fallback 640x480");
    CHECK_EQ(sel.interval, 333333, "fallback picks nearest 30fps");

    const gc_uvc_alt_t *a = gc_uvc_choose_alt(&d, 1, 5000);
    CHECK(a && a->alt_setting == 1, "largest alt fallback");
    a = gc_uvc_choose_alt(&d, 1, 1500);
    CHECK(a && a->alt_setting == 2, "smallest fitting alt");
    a = gc_uvc_choose_alt(&d, 1, 500);
    CHECK(a && a->alt_setting == 3, "small payload picks alt3");
    a = gc_uvc_choose_alt(&d, 1, 0);
    CHECK(a && a->alt_setting == 1, "unknown payload picks largest");
    a = gc_uvc_choose_alt(&d, 2, 1500);
    CHECK(a == NULL, "wrong interface has no alt");
}

typedef struct {
    uint8_t data[4096];
    size_t len;
    int calls;
} cap_t;

static void cap_cb(const uint8_t *jpeg, size_t len, void *user)
{
    cap_t *c = (cap_t *)user;
    c->calls++;
    c->len = len;
    if (len <= sizeof c->data)
        memcpy(c->data, jpeg, len);
}

static size_t mkpkt(uint8_t *p, uint8_t hdr_len, uint8_t flags,
                    const uint8_t *payload, size_t plen)
{
    memset(p, 0, hdr_len);
    p[0] = hdr_len;
    p[1] = flags;
    if (plen)
        memcpy(p + hdr_len, payload, plen);
    return (size_t)hdr_len + plen;
}

static void test_assembler(void)
{
    gc_uvc_assembler_t a;
    cap_t cap;
    memset(&cap, 0, sizeof cap);
    CHECK_EQ(gc_uvc_assembler_init(&a, 4096, cap_cb, &cap), 0, "asm init");

    /* SOI + body + EOI split over 3 iso packets, FID=0, EOF on last. */
    const uint8_t jpeg1[] = {0xff, 0xd8, 'A', 'B', 'C', 'D', 'E', 0xff, 0xd9};
    uint8_t pkt[64];
    size_t n = mkpkt(pkt, 2, 0x00, jpeg1, 3);
    gc_uvc_assembler_packet(&a, pkt, n);
    n = mkpkt(pkt, 2, 0x00, jpeg1 + 3, 3);
    gc_uvc_assembler_packet(&a, pkt, n);
    n = mkpkt(pkt, 2, 0x02, jpeg1 + 6, 3);
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK_EQ(cap.calls, 1, "one frame delivered");
    CHECK_EQ(cap.len, sizeof jpeg1, "frame length");
    CHECK(memcmp(cap.data, jpeg1, sizeof jpeg1) == 0, "frame bytes intact");
    CHECK_EQ(a.frames_ok, 1, "frames_ok");
    CHECK_EQ(a.frames_dropped, 0, "frames_dropped");

    /* Frame with PTS+SCR header (12-byte header) and FID=1. */
    const uint8_t jpeg2[] = {0xff, 0xd8, 1, 2, 3, 4, 0xff, 0xd9};
    n = mkpkt(pkt, 12, 0x0f, jpeg2, sizeof jpeg2); /* FID|EOF|PTS|SCR */
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK_EQ(cap.calls, 2, "extended header frame delivered");
    CHECK_EQ(cap.len, sizeof jpeg2, "extended header frame len");
    CHECK(memcmp(cap.data, jpeg2, sizeof jpeg2) == 0, "extended payload ok");

    /* Missing EOI gets a synthetic one; FID=0. */
    const uint8_t jpeg3[] = {0xff, 0xd8, 'X', 'Y', 'Z'};
    n = mkpkt(pkt, 2, 0x03, jpeg3, sizeof jpeg3); /* FID=1? wait last FID=1 */
    /* last FID=1, so toggle to 0 with EOF */
    pkt[1] = 0x02;
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK_EQ(cap.calls, 3, "missing EOI frame delivered");
    CHECK_EQ(cap.len, sizeof jpeg3 + 2, "synthetic EOI appended");
    CHECK(cap.data[cap.len - 2] == 0xff && cap.data[cap.len - 1] == 0xd9,
          "synthetic EOI bytes");

    /* Error bit drops the frame. FID toggles to 1. */
    const uint8_t jpeg4[] = {0xff, 0xd8, 'q', 'r', 0xff, 0xd9};
    n = mkpkt(pkt, 2, 0x41, jpeg4, sizeof jpeg4); /* FID1 | ERR */
    gc_uvc_assembler_packet(&a, pkt, n);
    n = mkpkt(pkt, 2, 0x03, NULL, 0); /* FID1 EOF (empty) */
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK_EQ(cap.calls, 3, "errored frame not delivered");
    CHECK_EQ(a.frames_dropped, 1, "errored frame counted dropped");

    /* FID toggle without EOF finalizes previous frame. */
    const uint8_t jpeg5[] = {0xff, 0xd8, 'm', 'n', 0xff, 0xd9};
    n = mkpkt(pkt, 2, 0x00, jpeg5, sizeof jpeg5); /* fid0 (no EOF) */
    gc_uvc_assembler_packet(&a, pkt, n);
    const uint8_t jpeg6[] = {0xff, 0xd8, 'u', 'v', 'w', 0xff, 0xd9};
    n = mkpkt(pkt, 2, 0x01, jpeg6, sizeof jpeg6); /* fid1 starts new */
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK_EQ(cap.calls, 4, "FID toggle delivered previous frame");
    CHECK_EQ(cap.len, sizeof jpeg5, "previous frame bytes");
    CHECK_EQ(a.len, sizeof jpeg6, "new frame buffered");

    /* Out-of-sync same-FID packet after EOF is dropped. */
    n = mkpkt(pkt, 2, 0x03, NULL, 0); /* fid1 EOF -> deliver jpeg6 */
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK_EQ(cap.calls, 5, "jpeg6 delivered on EOF");
    n = mkpkt(pkt, 2, 0x01, jpeg5, sizeof jpeg5); /* same fid1 after EOF */
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK(a.out_of_sync >= 1, "out-of-sync counted");

    /* Bad header length is rejected without poisoning the next frame. */
    uint8_t badpkt[4] = {0, 0x03, 'x', 'y'};
    gc_uvc_assembler_packet(&a, badpkt, sizeof badpkt);
    CHECK(a.bad_packets >= 1, "bad header length counted");
    const uint8_t jpeg7[] = {0xff, 0xd8, 'z', 0xff, 0xd9};
    n = mkpkt(pkt, 2, 0x02, jpeg7, sizeof jpeg7); /* fid0 toggle + EOF */
    gc_uvc_assembler_packet(&a, pkt, n);
    CHECK_EQ(cap.calls, 6, "valid frame after bad packet delivered");
    CHECK(memcmp(cap.data, jpeg7, sizeof jpeg7) == 0, "valid frame bytes");

    gc_uvc_assembler_free(&a);
}

int main(void)
{
    test_parse();
    test_scan();
    test_assembler();
    printf("test_uvc_proto: OK (%d checks)\n", g_checks);
    return 0;
}
