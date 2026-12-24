/* recorder.c — MJPEG AVI writer.  MIT, original GoggleCam code. */
#include "recorder.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    uint32_t offset;   /* relative to the 'movi' fourcc position */
    uint32_t size;
} gc_idx_entry_t;

struct gc_avi_writer {
    int fd;
    char path[512];
    int width, height;
    uint64_t frames;
    uint32_t max_frame;
    uint64_t first_us;
    uint64_t end_us;
    long movi_list_off;      /* position of the 'movi' LIST chunk header */
    long movi_end_off;       /* position right after the last movi chunk bytes */
    long avih_data_off;
    long strh_data_off;
    gc_idx_entry_t *idx;
    size_t nidx, cap_idx;
    int failed;
    int closed;
};

static uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

static void set_err(char *err, size_t errlen, const char *what)
{
    if (err && errlen)
        snprintf(err, errlen, "%s: %s", what, strerror(errno));
}

static int wr(int fd, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

static int put_u32(int fd, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)(v & 0xff), (uint8_t)((v >> 8) & 0xff),
                     (uint8_t)((v >> 16) & 0xff), (uint8_t)((v >> 24) & 0xff) };
    return wr(fd, b, 4);
}

static int put_u16(int fd, uint16_t v)
{
    uint8_t b[2] = { (uint8_t)(v & 0xff), (uint8_t)((v >> 8) & 0xff) };
    return wr(fd, b, 2);
}

static int put_i16(int fd, int16_t v) { return put_u16(fd, (uint16_t)v); }

static int patch_u32(int fd, long off, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)(v & 0xff), (uint8_t)((v >> 8) & 0xff),
                     (uint8_t)((v >> 16) & 0xff), (uint8_t)((v >> 24) & 0xff) };
    ssize_t n = pwrite(fd, b, 4, off);
    return n == 4 ? 0 : -1;
}

static long cur_off(int fd)
{
    off_t p = lseek(fd, 0, SEEK_CUR);
    return p < 0 ? -1 : (long)p;
}

static int write_fourcc(int fd, const char s[4]) { return wr(fd, s, 4); }

static int write_avih(gc_avi_writer_t *w, long *data_off)
{
    uint8_t hdr[56];
    memset(hdr, 0, sizeof hdr);
    /* dwMicroSecPerFrame, dwFlags (AVIF_HASINDEX), dwTotalFrames, dwStreams,
     * dwWidth, dwHeight; patched on close as needed. */
    uint32_t v = 33333; memcpy(hdr + 0, &v, 4);
    v = 0x10; memcpy(hdr + 12, &v, 4);
    v = 1; memcpy(hdr + 24, &v, 4);
    v = (uint32_t)w->width; memcpy(hdr + 32, &v, 4);
    v = (uint32_t)w->height; memcpy(hdr + 36, &v, 4);
    if (write_fourcc(w->fd, "avih") != 0 || put_u32(w->fd, 56) != 0)
        return -1;
    *data_off = cur_off(w->fd);
    return wr(w->fd, hdr, sizeof hdr);
}

static int write_strh(gc_avi_writer_t *w, long *data_off)
{
    if (write_fourcc(w->fd, "strh") != 0 || put_u32(w->fd, 56) != 0)
        return -1;
    *data_off = cur_off(w->fd);
    if (write_fourcc(w->fd, "vids") != 0 || write_fourcc(w->fd, "MJPG") != 0)
        return -1;
    /* dwFlags, wPriority/wLanguage, dwInitialFrames */
    if (put_u32(w->fd, 0) != 0 || put_u16(w->fd, 0) != 0 || put_u16(w->fd, 0) != 0 ||
        put_u32(w->fd, 0) != 0)
        return -1;
    /* dwScale, dwRate, dwStart, dwLength (patched on close) */
    if (put_u32(w->fd, 1000) != 0 || put_u32(w->fd, 30000) != 0 ||
        put_u32(w->fd, 0) != 0 || put_u32(w->fd, 0) != 0)
        return -1;
    /* dwSuggestedBufferSize, dwQuality, dwSampleSize */
    if (put_u32(w->fd, 0) != 0 || put_u32(w->fd, 0xFFFFFFFFu) != 0 || put_u32(w->fd, 0) != 0)
        return -1;
    /* rcFrame */
    if (put_i16(w->fd, 0) != 0 || put_i16(w->fd, 0) != 0 ||
        put_i16(w->fd, (int16_t)w->width) != 0 || put_i16(w->fd, (int16_t)w->height) != 0)
        return -1;
    return 0;
}

static int write_strf(gc_avi_writer_t *w)
{
    uint8_t bih[40];
    memset(bih, 0, sizeof bih);
    uint32_t v = 40; memcpy(bih + 0, &v, 4);
    v = (uint32_t)w->width; memcpy(bih + 4, &v, 4);
    v = (uint32_t)w->height; memcpy(bih + 8, &v, 4);
    uint16_t v16 = 1; memcpy(bih + 12, &v16, 2);       /* biPlanes */
    v16 = 24; memcpy(bih + 14, &v16, 2);               /* biBitCount */
    memcpy(bih + 16, "MJPG", 4);                       /* biCompression */
    v = (uint32_t)w->width * (uint32_t)w->height * 3u;
    memcpy(bih + 20, &v, 4);
    if (write_fourcc(w->fd, "strf") != 0 || put_u32(w->fd, 40) != 0)
        return -1;
    return wr(w->fd, bih, sizeof bih);
}

gc_avi_writer_t *gc_avi_open(const char *path, int width, int height,
                             char *err, size_t errlen)
{
    if (!path || !*path || width < 1 || height < 1 || width > 8192 || height > 8192) {
        if (err && errlen)
            snprintf(err, errlen, "invalid recorder arguments");
        return NULL;
    }
    gc_avi_writer_t *w = (gc_avi_writer_t *)calloc(1, sizeof *w);
    if (!w) {
        if (err && errlen)
            snprintf(err, errlen, "out of memory");
        return NULL;
    }
    w->fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (w->fd < 0) {
        set_err(err, errlen, path);
        free(w);
        return NULL;
    }
    snprintf(w->path, sizeof w->path, "%s", path);
    w->width = width;
    w->height = height;

    int ok = 0;
    long hdrl_list = 12, strl_list = 0;
    if (write_fourcc(w->fd, "RIFF") != 0 || put_u32(w->fd, 0) != 0 ||
        write_fourcc(w->fd, "AVI ") != 0)
        goto fail;
    if (write_fourcc(w->fd, "LIST") != 0 || put_u32(w->fd, 0) != 0 ||
        write_fourcc(w->fd, "hdrl") != 0)
        goto fail;
    if (write_avih(w, &w->avih_data_off) != 0)
        goto fail;
    strl_list = cur_off(w->fd);
    if (strl_list < 0 || write_fourcc(w->fd, "LIST") != 0 || put_u32(w->fd, 0) != 0 ||
        write_fourcc(w->fd, "strl") != 0)
        goto fail;
    if (write_strh(w, &w->strh_data_off) != 0 || write_strf(w) != 0)
        goto fail;
    long strl_end = cur_off(w->fd);
    if (strl_end < 0 || patch_u32(w->fd, strl_list + 4, (uint32_t)(strl_end - (strl_list + 8))) != 0)
        goto fail;
    long hdrl_end = cur_off(w->fd);
    if (hdrl_end < 0 || patch_u32(w->fd, hdrl_list + 4, (uint32_t)(hdrl_end - (hdrl_list + 8))) != 0)
        goto fail;

    w->movi_list_off = cur_off(w->fd);
    if (w->movi_list_off < 0 || write_fourcc(w->fd, "LIST") != 0 ||
        put_u32(w->fd, 0) != 0 || write_fourcc(w->fd, "movi") != 0)
        goto fail;
    w->first_us = 0;
    w->end_us = now_us();
    ok = 1;
fail:
    if (!ok) {
        set_err(err, errlen, "AVI header");
        close(w->fd);
        unlink(path);
        free(w);
        return NULL;
    }
    return w;
}

int gc_avi_write_frame(gc_avi_writer_t *w, const uint8_t *jpg, size_t len)
{
    if (!w || w->closed || w->failed || !jpg || !len || len > 0x7fffffffu)
        return -1;
    if (w->nidx == w->cap_idx) {
        size_t ncap = w->cap_idx ? w->cap_idx * 2 : 256;
        gc_idx_entry_t *ni = (gc_idx_entry_t *)realloc(w->idx, ncap * sizeof *ni);
        if (!ni) {
            w->failed = 1;
            return -1;
        }
        w->idx = ni;
        w->cap_idx = ncap;
    }
    long chunk_pos = cur_off(w->fd);
    if (chunk_pos < 0 || write_fourcc(w->fd, "00dc") != 0 ||
        put_u32(w->fd, (uint32_t)len) != 0 || wr(w->fd, jpg, len) != 0)
        goto fail;
    if (len & 1u) {
        uint8_t zero = 0;
        if (wr(w->fd, &zero, 1) != 0)
            goto fail;
    }
    long end = cur_off(w->fd);
    if (end < 0)
        goto fail;
    uint32_t rel = (uint32_t)(chunk_pos - (w->movi_list_off + 8));
    w->idx[w->nidx].offset = rel;
    w->idx[w->nidx].size = (uint32_t)len;
    w->nidx++;
    w->frames++;
    if (len > w->max_frame)
        w->max_frame = (uint32_t)len;
    w->movi_end_off = end;
    if (!w->first_us)
        w->first_us = now_us();
    w->end_us = now_us();
    return 0;
fail:
    w->failed = 1;
    return -1;
}

int gc_avi_close(gc_avi_writer_t *w)
{
    if (!w)
        return -1;
    if (w->closed) {
        free(w);
        return 0;
    }
    int ok = !w->failed;
    if (ok) {
        long idx_off = cur_off(w->fd);
        if (idx_off < 0 || write_fourcc(w->fd, "idx1") != 0 ||
            put_u32(w->fd, (uint32_t)(w->nidx * 16)) != 0)
            ok = 0;
        for (size_t i = 0; ok && i < w->nidx; i++) {
            if (write_fourcc(w->fd, "00dc") != 0 ||
                put_u32(w->fd, 0x10) != 0 ||
                put_u32(w->fd, w->idx[i].offset) != 0 ||
                put_u32(w->fd, w->idx[i].size) != 0)
                ok = 0;
        }
    }
    long end = cur_off(w->fd);
    if (end < 0)
        ok = 0;
    if (ok) {
        long movi_end = w->movi_end_off ? w->movi_end_off : end;
        uint32_t movi_size = (uint32_t)(movi_end - (w->movi_list_off + 8));
        uint32_t riff_size = (uint32_t)(end - 8);
        uint64_t span_us = w->end_us > w->first_us ? w->end_us - w->first_us : 0;
        uint32_t micro = 33333u;
        /* dwScale = 1000, so dwRate is in milli-fps (30 fps -> 30000).
         * The span between the first and last frame is (frames - 1) periods. */
        uint32_t rate = 30000u;
        if (w->frames >= 2 && span_us) {
            rate = (uint32_t)(((w->frames - 1) * 1000000000ull + span_us / 2) / span_us);
            if (rate < 1) rate = 1;
            micro = (uint32_t)(1000000000ull / rate);
        }
        if (patch_u32(w->fd, 4, riff_size) != 0 ||
            patch_u32(w->fd, w->movi_list_off + 4, movi_size) != 0 ||
            patch_u32(w->fd, w->avih_data_off + 0, micro) != 0 ||
            patch_u32(w->fd, w->avih_data_off + 16, (uint32_t)w->frames) != 0 ||
            patch_u32(w->fd, w->avih_data_off + 28, w->max_frame) != 0 ||
            patch_u32(w->fd, w->strh_data_off + 20, 1000u) != 0 ||
            patch_u32(w->fd, w->strh_data_off + 24, rate) != 0 ||
            patch_u32(w->fd, w->strh_data_off + 32, (uint32_t)w->frames) != 0 ||
            patch_u32(w->fd, w->strh_data_off + 36, w->max_frame) != 0)
            ok = 0;
    }
    if (close(w->fd) != 0)
        ok = 0;
    free(w->idx);
    w->closed = 1;
    free(w);
    return ok ? 0 : -1;
}

const char *gc_avi_path(const gc_avi_writer_t *w)
{
    return w ? w->path : "";
}

uint64_t gc_avi_frames(const gc_avi_writer_t *w)
{
    return w ? w->frames : 0;
}
