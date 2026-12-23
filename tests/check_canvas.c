/* check_canvas — read a GoggleCam shm canvas and verify basic frame fields. */
#include "canvas/canvas_shm.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: check_canvas SHM [expect_w expect_h min_frames]\n");
        return 2;
    }
    const char *path = argv[1];
    int want_w = argc > 2 ? atoi(argv[2]) : 0;
    int want_h = argc > 3 ? atoi(argv[3]) : 0;
    int min_frames = argc > 4 ? atoi(argv[4]) : 1;
    char err[128];
    gc_canvas_reader_t r;
    if (gc_canvas_reader_open(&r, path, err, sizeof err) != 0) {
        fprintf(stderr, "open failed: %s\n", err);
        return 1;
    }
    gc_canvas_snapshot_t *snap = (gc_canvas_snapshot_t *)malloc(sizeof *snap);
    if (!snap) return 1;
    int rr = gc_canvas_read(&r, snap, 5);
    if (rr != 0) {
        fprintf(stderr, "read failed: %d\n", rr);
        return 1;
    }
    printf("canvas: %ux%u frame_id=%u fps=%.2f flags=%u\n",
           snap->hdr.width, snap->hdr.height, snap->hdr.frame_id,
           snap->hdr.fps_x100 / 100.0, snap->hdr.flags);
    int ok = 1;
    if (want_w > 0 && (int)snap->hdr.width != want_w) ok = 0;
    if (want_h > 0 && (int)snap->hdr.height != want_h) ok = 0;
    if ((int)snap->hdr.frame_id < min_frames) ok = 0;
    if (snap->hdr.format != GC_PIXFMT_ARGB8888) ok = 0;
    /* Center pixel must be an opaque ARGB word (decoded image). */
    uint32_t mid = snap->pixels[(snap->hdr.height / 2) * snap->hdr.width +
                                snap->hdr.width / 2];
    if ((mid >> 24) != 0xff) ok = 0;
    printf("center=0x%08x %s\n", mid, ok ? "OK" : "BAD");
    free(snap);
    gc_canvas_reader_close(&r);
    return ok ? 0 : 1;
}
