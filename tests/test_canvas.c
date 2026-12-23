#include "gc_test.h"
#include "canvas/canvas_shm.h"

#include <pthread.h>
#include <unistd.h>

static char g_path[128];

static void make_path(void)
{
    snprintf(g_path, sizeof g_path, "/tmp/gogglecam-test-canvas-%ld.shm",
             (long)getpid());
    unlink(g_path);
}

static void test_roundtrip(void)
{
    make_path();
    gc_canvas_writer_t w;
    char err[128];
    CHECK_EQ(gc_canvas_writer_open(&w, g_path, 160, 120, err, sizeof err), 0,
             "writer open");
    gc_canvas_reader_t r;
    CHECK_EQ(gc_canvas_reader_open(&r, g_path, err, sizeof err), 0, "reader open");

    gc_canvas_snapshot_t snap;
    CHECK_EQ(gc_canvas_read(&r, &snap, 3), 1, "no frame yet returns 1");

    uint32_t frame[160 * 120];
    for (int i = 0; i < 160 * 120; i++)
        frame[i] = 0xff000000u | (uint32_t)(i & 0xffffff);
    CHECK_EQ(gc_canvas_publish(&w, frame, 160, 120, 160, 2999, 123456), 0,
             "publish 1");
    CHECK_EQ(gc_canvas_read(&r, &snap, 3), 0, "read 1");
    CHECK_EQ(snap.hdr.width, 160, "w");
    CHECK_EQ(snap.hdr.height, 120, "h");
    CHECK_EQ(snap.hdr.stride, 160, "stride");
    CHECK_EQ(snap.hdr.format, GC_PIXFMT_ARGB8888, "format");
    CHECK_EQ(snap.hdr.frame_id, 1, "frame id 1");
    CHECK_EQ(snap.hdr.fps_x100, 2999, "fps");
    CHECK_EQ(snap.hdr.timestamp_us, 123456, "timestamp");
    CHECK(memcmp(snap.pixels, frame, sizeof frame) == 0, "pixels 1");

    for (int i = 0; i < 160 * 120; i++)
        frame[i] = 0xff000000u | ((uint32_t)i * 2654435761u & 0xffffff);
    CHECK_EQ(gc_canvas_publish(&w, frame, 160, 120, 160, 3000, 223456), 0,
             "publish 2");
    CHECK_EQ(gc_canvas_read(&r, &snap, 3), 0, "read 2");
    CHECK_EQ(snap.hdr.frame_id, 2, "frame id 2");
    CHECK(memcmp(snap.pixels, frame, sizeof frame) == 0, "pixels 2");

    /* stride source accepted */
    uint32_t wide[160 * 120 * 2];
    for (int y = 0; y < 120; y++)
        for (int x = 0; x < 160; x++)
            wide[y * 320 + x] = 0xff010203u + (uint32_t)(y * 160 + x);
    CHECK_EQ(gc_canvas_publish(&w, wide, 160, 120, 320, 3000, 323456), 0,
             "publish wide stride");
    CHECK_EQ(gc_canvas_read(&r, &snap, 3), 0, "read wide");
    for (int y = 0; y < 120; y++)
        for (int x = 0; x < 160; x++)
            CHECK_EQ(snap.pixels[y * 160 + x], wide[y * 320 + x],
                     "stride copy correct");

    gc_canvas_reader_close(&r);
    gc_canvas_writer_close(&w);
    unlink(g_path);
}

typedef struct {
    gc_canvas_writer_t *w;
    volatile int done;
} wctx_t;

static void *writer_thread(void *arg)
{
    wctx_t *ctx = (wctx_t *)arg;
    enum { W = 320, H = 240, N = 600 };
    uint32_t *px = malloc((size_t)W * H * sizeof(uint32_t));
    CHECK(px != NULL, "alloc writer frame");
    for (int n = 0; n < N; n++) {
        uint32_t fid = ctx->w->frame_id + 1;
        for (int i = 0; i < W * H; i++)
            px[i] = 0xff000000u | (fid & 0xffffffu);
        CHECK_EQ(gc_canvas_publish(ctx->w, px, W, H, W, 100, (uint64_t)n * 1000), 0,
                 "publish thread");
    }
    free(px);
    ctx->done = 1;
    return NULL;
}

static void test_concurrency(void)
{
    make_path();
    gc_canvas_writer_t w;
    char err[128];
    CHECK_EQ(gc_canvas_writer_open(&w, g_path, 320, 240, err, sizeof err), 0,
             "writer open");
    gc_canvas_reader_t r;
    CHECK_EQ(gc_canvas_reader_open(&r, g_path, err, sizeof err), 0, "reader open");

    wctx_t wc = { .w = &w, .done = 0 };
    pthread_t th;
    CHECK_EQ(pthread_create(&th, NULL, writer_thread, &wc), 0, "spawn writer");
    gc_canvas_snapshot_t snap;
    int reads = 0;
    uint32_t last_id = 0;
    while (!wc.done || reads < 10) {
        int rr = gc_canvas_read(&r, &snap, 8);
        if (rr == 0) {
            reads++;
            if (snap.hdr.frame_id < last_id) {
                fprintf(stderr, "frame id went backwards: %u < %u\n",
                        snap.hdr.frame_id, last_id);
                exit(1);
            }
            last_id = snap.hdr.frame_id;
            for (int i = 0; i < 320 * 240; i++) {
                if (snap.pixels[i] != (0xff000000u | (snap.hdr.frame_id & 0xffffffu))) {
                    fprintf(stderr, "torn frame id=%u at %d: 0x%x\n",
                            snap.hdr.frame_id, i, snap.pixels[i]);
                    exit(1);
                }
            }
        }
        if (wc.done && reads >= 10)
            break;
    }
    pthread_join(th, NULL);
    CHECK(reads >= 10, "reader got snapshots concurrently");
    CHECK(last_id > 0, "saw a frame");

    gc_canvas_reader_close(&r);
    gc_canvas_writer_close(&w);
    unlink(g_path);
}

int main(void)
{
    test_roundtrip();
    test_concurrency();
    printf("test_canvas: OK (%d checks)\n", g_checks);
    return 0;
}
