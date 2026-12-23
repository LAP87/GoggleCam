#include "gc_test.h"
#include "compositor/pip_compose.h"

#define DW 1920
#define DH 1080

static uint32_t g_dst[DW * DH];
static uint32_t g_src[64 * 48];

static void fill_dst(uint32_t v)
{
    for (size_t i = 0; i < (size_t)DW * DH; i++)
        g_dst[i] = v;
}

static void fill_src(void)
{
    for (int y = 0; y < 48; y++) {
        for (int x = 0; x < 64; x++) {
            uint32_t r = (uint32_t)(x * 4);
            uint32_t g = (uint32_t)(y * 5);
            g_src[y * 64 + x] = 0xff000000u | (r << 16) | (g << 8) | 0x33u;
        }
    }
}

static void test_geometry(void)
{
    gc_pip_cfg_t c;
    gc_pip_cfg_default(&c, DW, DH);
    c.width_px = 480;
    c.margin = 24;
    c.border_px = 3;
    gc_pip_rect_t r = gc_pip_place(&c, 64, 48);
    CHECK_EQ(r.w, 480, "16:12 ratio width");
    CHECK_EQ(r.h, 360, "16:12 ratio height");
    CHECK_EQ(r.x, DW - 24 - 3 - 480, "top-right x includes border");
    CHECK_EQ(r.y, 24 + 3, "top-right y includes border");
    gc_pip_rect_t o = gc_pip_outer_rect(&c, &r);
    CHECK_EQ(o.x, DW - 24 - 486, "outer x");
    CHECK_EQ(o.y, 24, "outer y");
    CHECK_EQ(o.w, 486, "outer w");
    CHECK_EQ(o.h, 366, "outer h");

    c.corner = GC_PIP_TOP_LEFT;
    r = gc_pip_place(&c, 64, 48);
    CHECK_EQ(r.x, 27, "top-left x");
    CHECK_EQ(r.y, 27, "top-left y");
    c.corner = GC_PIP_BOTTOM_RIGHT;
    r = gc_pip_place(&c, 64, 48);
    CHECK_EQ(r.x, DW - 24 - 3 - 480, "bottom-right x");
    CHECK_EQ(r.y, DH - 24 - 3 - 360, "bottom-right y");
    c.corner = GC_PIP_BOTTOM_LEFT;
    r = gc_pip_place(&c, 64, 48);
    CHECK_EQ(r.x, 27, "bottom-left x");
    CHECK_EQ(r.y, DH - 24 - 3 - 360, "bottom-left y");
    c.corner = GC_PIP_CENTER;
    r = gc_pip_place(&c, 64, 48);
    CHECK_EQ(r.x, (DW - 480) / 2, "center x");
    CHECK_EQ(r.y, (DH - 360) / 2, "center y");

    /* Auto width = dst_w / 4. */
    c.corner = GC_PIP_TOP_RIGHT;
    c.width_px = 0;
    r = gc_pip_place(&c, 64, 48);
    CHECK_EQ(r.w, DW / 4, "auto width");

    /* Clamp on a tiny display and portrait source. */
    gc_pip_cfg_t t;
    gc_pip_cfg_default(&t, 100, 80);
    t.width_px = 400;
    t.margin = 50;
    t.border_px = 4;
    r = gc_pip_place(&t, 48, 64); /* 3:4 portrait */
    CHECK(r.w >= 1 && r.h >= 1, "tiny placement valid");
    CHECK(r.x >= 0 && r.y >= 0 && r.x + r.w <= 100 && r.y + r.h <= 80,
          "tiny placement stays inside frame");
    gc_pip_rect_t ot = gc_pip_outer_rect(&t, &r);
    CHECK(ot.x >= 0 && ot.y >= 0 && ot.x + ot.w <= 100 && ot.y + ot.h <= 80,
          "tiny outer stays inside frame");

    /* Fullscreen 4:3 into 16:9 letterboxes horizontally. */
    gc_pip_cfg_t f;
    gc_pip_cfg_default(&f, DW, DH);
    f.mode = GC_PIP_MODE_FULL;
    r = gc_pip_place(&f, 64, 48);
    CHECK_EQ(r.h, DH, "full height");
    CHECK_EQ(r.w, 1440, "full width 4:3");
    CHECK_EQ(r.x, (DW - 1440) / 2, "full centered x");
    CHECK_EQ(r.y, 0, "full y");
}

static void test_composite(void)
{
    fill_src();
    gc_pip_cfg_t c;
    gc_pip_cfg_default(&c, DW, DH);
    c.width_px = 480;
    c.corner = GC_PIP_BOTTOM_RIGHT;
    fill_dst(0xff112233u);
    gc_pip_composite(g_dst, &c, g_src, 64, 48, 64);
    gc_pip_rect_t r = gc_pip_place(&c, 64, 48);
    gc_pip_rect_t o = gc_pip_outer_rect(&c, &r);

    /* Outside the outer rect untouched. */
    CHECK_EQ(g_dst[0], 0xff112233u, "top-left untouched");
    CHECK_EQ(g_dst[(size_t)(o.y - 1) * DW + (o.x - 1)], 0xff112233u,
             "just outside untouched");
    CHECK_EQ(g_dst[(size_t)(o.y + o.h - 1) * DW + (o.x + o.w - 1)],
             0xff2fd3c8u, "bottom-right outer corner border drawn");
    CHECK_EQ(g_dst[(size_t)(DH - 1) * DW + (DW - 1)], 0xff112233u,
             "screen corner outside margin untouched");

    /* Border is border_color. */
    CHECK_EQ(g_dst[(size_t)(r.y - 1) * DW + r.x], 0xff2fd3c8u, "top border");
    CHECK_EQ(g_dst[(size_t)r.y * DW + (r.x - 1)], 0xff2fd3c8u, "left border");

    /* Inside content maps nearest pixels. */
    int dx = r.x + 0;
    int dy = r.y + 0;
    CHECK_EQ(g_dst[(size_t)dy * DW + dx], g_src[0], "first content pixel");
    dx = r.x + r.w - 1;
    dy = r.y + r.h - 1;
    CHECK_EQ(g_dst[(size_t)dy * DW + dx], g_src[48 * 64 - 1],
             "last content pixel");
    dx = r.x + 240;
    dy = r.y + 180;
    int sx = (240 * 64) / 480;
    int sy = (180 * 48) / 360;
    CHECK_EQ(g_dst[(size_t)dy * DW + dx], g_src[sy * 64 + sx],
             "mid content pixel");

    /* Alpha blend: 50% of red over blue-ish background. */
    gc_pip_cfg_t a;
    gc_pip_cfg_default(&a, 8, 8);
    a.width_px = 8;
    a.margin = 0;
    a.border_px = 0;
    a.corner = GC_PIP_TOP_LEFT;
    a.alpha = 128;
    uint32_t dst[64];
    for (int i = 0; i < 64; i++) dst[i] = 0xff0000ffu;
    uint32_t redsrc[4] = {0xffff0000u, 0xffff0000u, 0xffff0000u, 0xffff0000u};
    gc_pip_composite(dst, &a, redsrc, 2, 2, 2);
    uint32_t p = dst[0];
    CHECK_EQ((p >> 24) & 0xff, 255, "blended alpha opaque");
    CHECK_EQ((p >> 16) & 0xff, 128, "blended red ~128");
    CHECK_EQ((p >> 8) & 0xff, 0, "blended green 0");
    CHECK_EQ(p & 0xff, 127, "blended blue ~127");

    /* Fullscreen letterbox fills bg and draws content. */
    gc_pip_cfg_t f;
    gc_pip_cfg_default(&f, 64, 36);
    f.mode = GC_PIP_MODE_FULL;
    f.bg_color = 0xff000000u;
    uint32_t small[64 * 36];
    for (int i = 0; i < 64 * 36; i++) small[i] = 0xff777777u;
    for (int i = 0; i < 16; i++) g_src[i] = 0xffabcdefu;
    gc_pip_composite(small, &f, g_src, 4, 3, 4);
    /* 4:3 into 64x36 -> content 48x36 centered x=8; bars black. */
    CHECK_EQ(small[0], 0xff000000u, "left letterbox bar");
    CHECK_EQ(small[63], 0xff000000u, "right letterbox bar");
    CHECK_EQ(small[8], 0xffabcdefu, "content drawn at x=8");
}

int main(void)
{
    test_geometry();
    test_composite();
    printf("test_pip: OK (%d checks)\n", g_checks);
    return 0;
}
