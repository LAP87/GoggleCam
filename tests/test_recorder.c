/* test_recorder — write a small MJPEG AVI and check its RIFF structure. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "capture/recorder.h"
#include "gc_test.h"

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

int main(void)
{
    const char *path = "build/test_rec.avi";
    char err[128];
    gc_avi_writer_t *w = gc_avi_open(path, 320, 240, err, sizeof err);
    CHECK(w != NULL, "open recorder");
    const uint8_t frames[3][5] = {
        { 0xff, 0xd8, 1, 2, 0xff },
        { 0xff, 0xd8, 3, 4, 5 },
        { 0xff, 0xd8, 6, 0xff, 0xd9 },
    };
    for (int i = 0; i < 3; i++)
        CHECK(gc_avi_write_frame(w, frames[i], sizeof frames[i]) == 0, "write frame");
    CHECK_EQ(gc_avi_frames(w), 3, "frame count");
    CHECK(strstr(gc_avi_path(w), "test_rec.avi") != NULL, "path");
    CHECK(gc_avi_close(w) == 0, "close");

    FILE *f = fopen(path, "rb");
    CHECK(f != NULL, "file open");
    uint8_t buf[4096];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    CHECK(n > 200, "size");
    CHECK(!memcmp(buf, "RIFF", 4), "RIFF");
    CHECK(!memcmp(buf + 8, "AVI ", 4), "AVI");
    CHECK(rd32(buf + 4) == n - 8, "riff size");
    /* movi list holds three 00dc chunks and idx1 has three entries */
    size_t movi = 0;
    for (size_t i = 0; i + 12 <= n; i++)
        if (!memcmp(buf + i, "LIST", 4) && !memcmp(buf + i + 8, "movi", 4)) {
            movi = i;
            break;
        }
    CHECK(movi != 0, "movi");
    CHECK(!memcmp(buf + movi + 12, "00dc", 4), "frame chunk");
    size_t idx = 0;
    for (size_t i = 0; i + 8 <= n; i++)
        if (!memcmp(buf + i, "idx1", 4)) { idx = i; break; }
    CHECK(idx != 0 && rd32(buf + idx + 4) == 3 * 16, "idx1");
    CHECK(rd32(buf + idx + 8 + 4) == 0x10, "idx flags");
    CHECK(rd32(buf + idx + 8 + 8) == 4, "idx offset");
    CHECK(rd32(buf + idx + 8 + 12) == 5, "idx size");
    unlink(path);
    puts("test_recorder: OK");
    return 0;
}
