#include "gc_test.h"
#include "mod/mod_core.h"

static void test_config(void)
{
    gc_mod_config_t c;
    gc_mod_config_defaults(&c);
    CHECK_EQ(c.enabled, 0, "default disabled");
    CHECK(strcmp(c.shm_path, "/data/local/tmp/gogglecam/cam-canvas.shm") == 0,
          "default shm path");
    CHECK_EQ(c.corner, 0, "default top-right enum");

    const char *text =
        "# comment\n"
        "pip=1\n"
        "corner=bottom-left\n"
        "mode=full\n"
        "margin=12\n"
        "width=512\n"
        "border=5\n"
        "alpha=200\n"
        "border_color=0xFF112233\n"
        "bg_color=0x00000000\n"
        "shm=/tmp/other.shm\n";
    int keys = gc_mod_config_parse(text, &c);
    CHECK_EQ(keys, 10, "all keys parsed");
    CHECK_EQ(c.enabled, 1, "enabled");
    CHECK_EQ(c.corner, 3, "bottom-left enum");
    CHECK_EQ(c.mode, 1, "full mode");
    CHECK_EQ(c.margin, 12, "margin");
    CHECK_EQ(c.width_px, 512, "width");
    CHECK_EQ(c.border_px, 5, "border");
    CHECK_EQ(c.alpha, 200, "alpha");
    CHECK_EQ(c.border_color, 0xFF112233u, "border color");
    CHECK_EQ(c.bg_color, 0x00000000u, "bg color");
    CHECK(strcmp(c.shm_path, "/tmp/other.shm") == 0, "shm path");

    CHECK_EQ(gc_mod_config_parse("pip=off\ncorner=top-left\nmode=pip\n", &c), 3,
             "bool off parse");
    CHECK_EQ(c.enabled, 0, "pip off");
    CHECK_EQ(c.corner, 1, "top-left enum");
    CHECK_EQ(c.mode, 0, "pip mode");
    CHECK_EQ(gc_mod_config_parse("garbage\n=bad\nfoo=bar\n", &c), 0,
             "unknown lines ignored");
}

static void test_maps(void)
{
    /* 1920*1080*4 = 0x7e9000.  Start 0x7f000000 -> end 0x7f7e9000. */
    const char *maps =
        "70000000-70001000 r-xp 00000000 00:00 0 /system/lib64/libc.so\n"
        "7f000000-7f7e9000 rw-s 00000000 00:0b 1234 /dmabuf@0x0\n"
        "7f800000-7ffe9000 rw-s 00000000 00:0b 1235 /dmabuf@0x100000\n"
        "80000000-807e9000 rw-p 00000000 00:00 0\n"
        "80800000-80801000 rw-s 00000000 00:0b 1236 /ion\n"
        "80900000-810e9000 r--s 00000000 00:0b 1237 /dmabuf\n";
    unsigned long out[4];
    int n = gc_maps_find_surfaces(maps, out, 4);
    CHECK_EQ(n, 2, "two exact rw dmabuf surfaces found");
    CHECK_EQ(out[0], 0x7f000000ul, "surface 0");
    CHECK_EQ(out[1], 0x7f800000ul, "surface 1");
}

int main(void)
{
    test_config();
    test_maps();
    printf("test_mod_core: OK (%d checks)\n", g_checks);
    return 0;
}
