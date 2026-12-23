/* canvas_shm.c — see canvas_shm.h.  MIT, original GoggleCam code. */
#include "canvas_shm.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static void gc_set_err(char *err, size_t errlen, const char *msg)
{
    if (err && errlen) {
        snprintf(err, errlen, "%s", msg);
    }
}

static int gc_valid_dims(uint32_t width, uint32_t height)
{
    return width > 0 && height > 0 &&
           width <= GC_CANVAS_MAX_W && height <= GC_CANVAS_MAX_H;
}

int gc_canvas_writer_open(gc_canvas_writer_t *w, const char *path,
                          uint32_t width, uint32_t height,
                          char *err, size_t errlen)
{
    if (!w || !path || !gc_valid_dims(width, height)) {
        gc_set_err(err, errlen, "invalid canvas arguments");
        return -1;
    }
    memset(w, 0, sizeof *w);
    w->fd = -1;

    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        if (err && errlen)
            snprintf(err, errlen, "open %s: %s", path, strerror(errno));
        return -1;
    }
    if (ftruncate(fd, (off_t)sizeof(gc_canvas_shm_t)) != 0) {
        if (err && errlen)
            snprintf(err, errlen, "ftruncate %s: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    void *m = mmap(NULL, sizeof(gc_canvas_shm_t), PROT_READ | PROT_WRITE,
                   MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) {
        if (err && errlen)
            snprintf(err, errlen, "mmap %s: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    w->fd = fd;
    w->shm = (gc_canvas_shm_t *)m;
    w->width = width;
    w->height = height;
    w->frame_id = 0;
    w->flip = 0;

    memset(w->shm, 0, sizeof *w->shm);
    w->shm->magic = GC_CANVAS_MAGIC;
    w->shm->version = GC_CANVAS_VERSION;
    w->shm->seq = 2;
    w->shm->active = 0;
    w->shm->hdr.width = width;
    w->shm->hdr.height = height;
    w->shm->hdr.stride = width;
    w->shm->hdr.format = GC_PIXFMT_ARGB8888;
    w->shm->hdr.flags = 0;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    (void)path;
    return 0;
}

int gc_canvas_publish(gc_canvas_writer_t *w, const uint32_t *pixels,
                      uint32_t width, uint32_t height, uint32_t stride_px,
                      uint32_t fps_x100, uint64_t timestamp_us)
{
    if (!w || !w->shm || !pixels || !gc_valid_dims(width, height) ||
        stride_px < width) {
        return -1;
    }
    if (width > GC_CANVAS_MAX_W || height > GC_CANVAS_MAX_H) {
        return -1;
    }

    gc_canvas_shm_t *s = w->shm;
    uint32_t seq = __atomic_load_n(&s->seq, __ATOMIC_ACQUIRE);
    if (seq & 1u) {
        seq++; /* defensive: should not happen with a single writer */
    }
    /* Odd sequence marks "writer busy" so a slow reader cannot mistake a
     * half-rewritten back buffer for a stable frame. */
    __atomic_store_n(&s->seq, seq + 1u, __ATOMIC_RELEASE);

    uint32_t back = (uint32_t)__atomic_load_n(&s->active, __ATOMIC_ACQUIRE) ^ 1u;
    uint32_t *dst = s->pixels[back];
    for (uint32_t y = 0; y < height; y++) {
        memcpy(dst + (size_t)y * width,
               pixels + (size_t)y * stride_px,
               (size_t)width * sizeof(uint32_t));
    }

    w->frame_id++;
    s->hdr.width = width;
    s->hdr.height = height;
    s->hdr.stride = width;
    s->hdr.format = GC_PIXFMT_ARGB8888;
    s->hdr.frame_id = w->frame_id;
    s->hdr.fps_x100 = fps_x100;
    s->hdr.flags = GC_CANVAS_FLAG_VALID;
    s->hdr.timestamp_us = timestamp_us;

    __atomic_store_n(&s->active, back, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&s->seq, seq + 2u, __ATOMIC_RELEASE);
    return 0;
}

void gc_canvas_writer_close(gc_canvas_writer_t *w)
{
    if (!w)
        return;
    if (w->shm && w->shm != MAP_FAILED)
        munmap((void *)w->shm, sizeof(gc_canvas_shm_t));
    if (w->fd >= 0)
        close(w->fd);
    memset(w, 0, sizeof *w);
    w->fd = -1;
}

int gc_canvas_reader_open(gc_canvas_reader_t *r, const char *path,
                          char *err, size_t errlen)
{
    if (!r || !path) {
        gc_set_err(err, errlen, "invalid reader arguments");
        return -1;
    }
    memset(r, 0, sizeof *r);
    r->fd = open(path, O_RDONLY);
    if (r->fd < 0) {
        if (err && errlen)
            snprintf(err, errlen, "open %s: %s", path, strerror(errno));
        return -1;
    }
    struct stat st;
    if (fstat(r->fd, &st) != 0 || st.st_size < (off_t)sizeof(gc_canvas_shm_t)) {
        gc_set_err(err, errlen, "canvas file too small");
        close(r->fd);
        r->fd = -1;
        return -1;
    }
    void *m = mmap(NULL, sizeof(gc_canvas_shm_t), PROT_READ, MAP_SHARED,
                   r->fd, 0);
    if (m == MAP_FAILED) {
        if (err && errlen)
            snprintf(err, errlen, "mmap %s: %s", path, strerror(errno));
        close(r->fd);
        r->fd = -1;
        return -1;
    }
    r->shm = (const gc_canvas_shm_t *)m;
    return 0;
}

int gc_canvas_read(gc_canvas_reader_t *r, gc_canvas_snapshot_t *out,
                   int max_tries)
{
    if (!r || !r->shm || !out)
        return -1;
    if (max_tries <= 0)
        max_tries = 3;

    const gc_canvas_shm_t *s = r->shm;
    if (__atomic_load_n(&s->magic, __ATOMIC_ACQUIRE) != GC_CANVAS_MAGIC ||
        __atomic_load_n(&s->version, __ATOMIC_ACQUIRE) != GC_CANVAS_VERSION)
        return -1;
    for (int attempt = 0; attempt < max_tries; attempt++) {
        uint32_t s1 = __atomic_load_n(&s->seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u)
            continue;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t idx = __atomic_load_n(&s->active, __ATOMIC_ACQUIRE) & 1u;
        gc_canvas_hdr_t h = s->hdr;
        if (h.format != GC_PIXFMT_ARGB8888 ||
            !gc_valid_dims(h.width, h.height) || h.stride < h.width) {
            return -1;
        }
        if (!(h.flags & GC_CANVAS_FLAG_VALID)) {
            return 1; /* mapped, but no frame yet */
        }
        const uint32_t *src = s->pixels[idx];
        for (uint32_t y = 0; y < h.height; y++) {
            memcpy(out->pixels + (size_t)y * h.width,
                   src + (size_t)y * h.stride,
                   (size_t)h.width * sizeof(uint32_t));
        }
        out->hdr = h;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t s2 = __atomic_load_n(&s->seq, __ATOMIC_ACQUIRE);
        if (s1 == s2 && !(s2 & 1u))
            return 0;
    }
    return -1;
}

void gc_canvas_reader_close(gc_canvas_reader_t *r)
{
    if (!r)
        return;
    if (r->shm && r->shm != MAP_FAILED)
        munmap((void *)r->shm, sizeof(gc_canvas_shm_t));
    if (r->fd >= 0)
        close(r->fd);
    memset(r, 0, sizeof *r);
    r->fd = -1;
}
