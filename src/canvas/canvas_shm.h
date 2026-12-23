/*
 * canvas_shm.h — lock-free double-buffered ARGB canvas shared between the
 * GoggleCam capture daemon and the in-UI overlay mod.
 *
 * Pixel format is 0xAARRGGBB in native little-endian words, matching the
 * 1920x1080 DUSS_PIXFMT_ARGB8_I32 GRAP0 plane on the goggles.
 *
 * MIT licensed.  Original GoggleCam code.
 */
#ifndef GC_CANVAS_SHM_H
#define GC_CANVAS_SHM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GC_CANVAS_MAGIC    0x47434d31u /* "GCM1" */
#define GC_CANVAS_VERSION  2u
#define GC_CANVAS_MAX_W    1280u
#define GC_CANVAS_MAX_H    720u
#define GC_CANVAS_MAX_PIXELS (GC_CANVAS_MAX_W * GC_CANVAS_MAX_H)
#define GC_PIXFMT_ARGB8888 1u

#define GC_CANVAS_DEFAULT_PATH "/data/local/tmp/gogglecam/cam-canvas.shm"

typedef struct {
    uint32_t width;        /* pixels, 1..GC_CANVAS_MAX_W */
    uint32_t height;       /* pixels, 1..GC_CANVAS_MAX_H */
    uint32_t stride;       /* pixels (== width in the shm buffers) */
    uint32_t format;       /* GC_PIXFMT_ARGB8888 */
    uint32_t frame_id;     /* monotonic producer frame counter */
    uint32_t fps_x100;     /* measured producer fps * 100 */
    uint32_t flags;        /* bit 0: valid frame; bits 1..31 reserved */
    uint64_t timestamp_us; /* producer CLOCK_MONOTONIC timestamp */
} gc_canvas_hdr_t;

#define GC_CANVAS_FLAG_VALID 1u

/*
 * seq is odd while the writer is updating a buffer and even when stable.
 * The writer always fills the inactive buffer, then flips active and bumps
 * seq.  A reader copies the active buffer and retries if seq changed.
 */
typedef struct {
    uint32_t magic;   /* GC_CANVAS_MAGIC */
    uint32_t version; /* GC_CANVAS_VERSION */
    volatile uint32_t seq;
    volatile uint32_t active;
    uint32_t reserved;
    gc_canvas_hdr_t hdr;
    uint32_t pixels[2][GC_CANVAS_MAX_PIXELS];
} gc_canvas_shm_t;

typedef struct {
    gc_canvas_hdr_t hdr;
    uint32_t pixels[GC_CANVAS_MAX_PIXELS];
} gc_canvas_snapshot_t;

typedef struct {
    int fd;
    gc_canvas_shm_t *shm;
    uint32_t width;
    uint32_t height;
    uint32_t frame_id;
    int flip;
} gc_canvas_writer_t;

typedef struct {
    int fd;
    const gc_canvas_shm_t *shm;
} gc_canvas_reader_t;

/* Writer side (capture daemon).  Creates/truncates path and maps it. */
int gc_canvas_writer_open(gc_canvas_writer_t *w, const char *path,
                          uint32_t width, uint32_t height,
                          char *err, size_t errlen);
/*
 * Publish one frame.  pixels points at width*height words with stride_px
 * words between rows.  Returns 0 on success.
 */
int gc_canvas_publish(gc_canvas_writer_t *w, const uint32_t *pixels,
                      uint32_t width, uint32_t height, uint32_t stride_px,
                      uint32_t fps_x100, uint64_t timestamp_us);
void gc_canvas_writer_close(gc_canvas_writer_t *w);

/* Reader side (overlay mod, tests). */
int gc_canvas_reader_open(gc_canvas_reader_t *r, const char *path,
                          char *err, size_t errlen);
/* Returns 0 and fills out on a stable frame, -1 if no stable snapshot. */
int gc_canvas_read(gc_canvas_reader_t *r, gc_canvas_snapshot_t *out,
                   int max_tries);
void gc_canvas_reader_close(gc_canvas_reader_t *r);

#ifdef __cplusplus
}
#endif

#endif /* GC_CANVAS_SHM_H */
