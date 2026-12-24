/* mjpeg_decode.c — see mjpeg_decode.h.  MIT, original GoggleCam code. */
#include "mjpeg_decode.h"

#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef GC_JPEG_DLOPEN
#include "jpeglib.h"
#include <dlfcn.h>
#else
#include <stdio.h>
#include <jpeglib.h>
#endif

typedef struct {
    struct jpeg_error_mgr *(*std_error)(struct jpeg_error_mgr *);
    void (*create_decompress)(j_decompress_ptr, int, size_t);
    void (*destroy_decompress)(j_decompress_ptr);
    int (*read_header)(j_decompress_ptr, boolean);
    boolean (*start_decompress)(j_decompress_ptr);
    JDIMENSION (*read_scanlines)(j_decompress_ptr, JSAMPARRAY, JDIMENSION);
    boolean (*finish_decompress)(j_decompress_ptr);
} gc_jpeg_api_t;

static gc_jpeg_api_t g_japi;

static int gc_jpeg_load_api(char *err, size_t errlen)
{
#ifdef GC_JPEG_DLOPEN
    if (g_japi.std_error)
        return 0;
    void *h = dlopen("libjpeg.so", RTLD_NOW | RTLD_GLOBAL);
    if (!h) {
        if (err && errlen)
            snprintf(err, errlen, "dlopen libjpeg.so: %s", dlerror());
        return -1;
    }
#define GC_LOAD(field, name)                                                   \
    do {                                                                       \
        *(void **)(&g_japi.field) = dlsym(h, name);                            \
        if (!g_japi.field) {                                                   \
            if (err && errlen)                                                 \
                snprintf(err, errlen, "libjpeg missing %s", name);             \
            return -1;                                                         \
        }                                                                      \
    } while (0)
    GC_LOAD(std_error, "jpeg_std_error");
    GC_LOAD(create_decompress, "jpeg_CreateDecompress");
    GC_LOAD(destroy_decompress, "jpeg_destroy_decompress");
    GC_LOAD(read_header, "jpeg_read_header");
    GC_LOAD(start_decompress, "jpeg_start_decompress");
    GC_LOAD(read_scanlines, "jpeg_read_scanlines");
    GC_LOAD(finish_decompress, "jpeg_finish_decompress");
#undef GC_LOAD
    return 0;
#else
    (void)err;
    (void)errlen;
    if (g_japi.std_error)
        return 0;
    g_japi.std_error = jpeg_std_error;
    g_japi.create_decompress = jpeg_CreateDecompress;
    g_japi.destroy_decompress = jpeg_destroy_decompress;
    g_japi.read_header = jpeg_read_header;
    g_japi.start_decompress = jpeg_start_decompress;
    g_japi.read_scanlines = jpeg_read_scanlines;
    g_japi.finish_decompress = jpeg_finish_decompress;
    return 0;
#endif
}

#ifdef GC_JPEG_DLOPEN
_Static_assert(sizeof(struct jpeg_decompress_struct) == 0x278,
               "vendored libjpeg 6b ABI must match stock /system/lib64/libjpeg.so");
_Static_assert(offsetof(struct jpeg_decompress_struct, src) == 0x28,
               "AOSP libjpeg 6b: src offset");
_Static_assert(offsetof(struct jpeg_decompress_struct, jpeg_color_space) == 0x40,
               "AOSP libjpeg 6b: jpeg_color_space offset");
_Static_assert(offsetof(struct jpeg_decompress_struct, out_color_space) == 0x44,
               "AOSP libjpeg 6b: out_color_space offset");
_Static_assert(offsetof(struct jpeg_decompress_struct, output_width) == 0x88,
               "AOSP libjpeg 6b: output_width offset");
_Static_assert(offsetof(struct jpeg_decompress_struct, output_height) == 0x8c,
               "AOSP libjpeg 6b: output_height offset");
_Static_assert(offsetof(struct jpeg_decompress_struct, output_components) == 0x94,
               "AOSP libjpeg 6b: output_components offset");
_Static_assert(offsetof(struct jpeg_decompress_struct, output_scanline) == 0xa8,
               "AOSP libjpeg 6b: output_scanline offset");
#endif

struct gc_mjpeg_decoder {
    struct jpeg_decompress_struct cinfo;
    struct {
        struct jpeg_error_mgr pub;
        char msg[JMSG_LENGTH_MAX];
    } jerr;
    jmp_buf jb;
    int created;
    int fit;
    char last_error[256];
};

/*
 * Android's AOSP libjpeg (6b ABI, shipped on DJI E3T images) extends
 * jpeg_source_mgr with start_input_byte, current_offset and seek_input_data.
 * Device builds use the AOSP layout; host builds use the system header's
 * jpeg_source_mgr layout.  Both are prefixed by the same public fields, so a
 * single struct with conditional fields casts cleanly to jpeg_source_mgr*.
 */
struct gc_mem_src {
    const JOCTET *next_input_byte;
#ifdef GC_JPEG_DLOPEN
    const JOCTET *start_input_byte;
#endif
    size_t bytes_in_buffer;
#ifdef GC_JPEG_DLOPEN
    size_t current_offset;
#endif
    void (*init_source)(j_decompress_ptr cinfo);
    boolean (*fill_input_buffer)(j_decompress_ptr cinfo);
    void (*skip_input_data)(j_decompress_ptr cinfo, long num_bytes);
    boolean (*resync_to_restart)(j_decompress_ptr cinfo, int desired);
    void (*term_source)(j_decompress_ptr cinfo);
#ifdef GC_JPEG_DLOPEN
    boolean (*seek_input_data)(j_decompress_ptr cinfo, long byte_offset);
#endif
    const uint8_t *data;
    size_t len;
    int eof_injected;
};

#ifdef GC_JPEG_DLOPEN
_Static_assert(offsetof(struct gc_mem_src, next_input_byte) == 0x00,
               "AOSP libjpeg source manager layout: next_input_byte");
_Static_assert(offsetof(struct gc_mem_src, start_input_byte) == 0x08,
               "AOSP libjpeg source manager layout: start_input_byte");
_Static_assert(offsetof(struct gc_mem_src, bytes_in_buffer) == 0x10,
               "AOSP libjpeg source manager layout: bytes_in_buffer");
_Static_assert(offsetof(struct gc_mem_src, current_offset) == 0x18,
               "AOSP libjpeg source manager layout: current_offset");
_Static_assert(offsetof(struct gc_mem_src, init_source) == 0x20,
               "AOSP libjpeg source manager layout: init_source");
_Static_assert(offsetof(struct gc_mem_src, fill_input_buffer) == 0x28,
               "AOSP libjpeg source manager layout: fill_input_buffer");
_Static_assert(offsetof(struct gc_mem_src, skip_input_data) == 0x30,
               "AOSP libjpeg source manager layout: skip_input_data");
_Static_assert(offsetof(struct gc_mem_src, resync_to_restart) == 0x38,
               "AOSP libjpeg source manager layout: resync_to_restart");
_Static_assert(offsetof(struct gc_mem_src, term_source) == 0x40,
               "AOSP libjpeg source manager layout: term_source");
_Static_assert(offsetof(struct gc_mem_src, seek_input_data) == 0x48,
               "AOSP libjpeg source manager layout: seek_input_data");
_Static_assert(sizeof(struct gc_mem_src) >= 0x58,
               "AOSP libjpeg source manager layout");
#endif

static void gc_jerr_output(j_common_ptr cinfo)
{
    (void)cinfo;
    /* Ignore libjpeg warnings on the device console; corrupt frames are
     * counted by the capture daemon instead. */
}

static void gc_jerr_exit(j_common_ptr cinfo)
{
    gc_mjpeg_decoder_t *d = (gc_mjpeg_decoder_t *)cinfo->client_data;
    char buf[JMSG_LENGTH_MAX];
    buf[0] = 0;
    if (cinfo->err && cinfo->err->format_message)
        (*cinfo->err->format_message)(cinfo, buf);
    if (d) {
        snprintf(d->last_error, sizeof d->last_error, "%s",
                 buf[0] ? buf : "libjpeg error");
        longjmp(d->jb, 1);
    }
    /* Should never get here because client_data is always set. */
    abort();
}

static void gc_src_init(j_decompress_ptr cinfo)
{
    (void)cinfo;
}

static boolean gc_src_fill(j_decompress_ptr cinfo)
{
    struct gc_mem_src *s = (struct gc_mem_src *)cinfo->src;
    static const JOCTET fake_eoi[2] = { 0xff, 0xd9 };
    /* libjpeg asks for more bytes only at/past the end of the scan.  Feed a
     * synthetic EOI so truncated MJPEG packets still decode when possible. */
    s->next_input_byte = fake_eoi;
    s->bytes_in_buffer = 2;
    s->eof_injected = 1;
    return TRUE;
}

static void gc_src_skip(j_decompress_ptr cinfo, long num_bytes)
{
    struct gc_mem_src *s = (struct gc_mem_src *)cinfo->src;
    if (num_bytes <= 0)
        return;
    while ((size_t)num_bytes > s->bytes_in_buffer) {
        num_bytes -= (long)s->bytes_in_buffer;
        s->bytes_in_buffer = 0;
        if (!gc_src_fill(cinfo))
            return;
    }
    s->next_input_byte += num_bytes;
    s->bytes_in_buffer -= (size_t)num_bytes;
#ifdef GC_JPEG_DLOPEN
    s->current_offset += (size_t)num_bytes;
#endif
}

static boolean gc_src_resync(j_decompress_ptr cinfo, int desired)
{
    (void)cinfo;
    (void)desired;
    return FALSE; /* malformed MJPEG stream: let libjpeg fail the frame */
}

#ifdef GC_JPEG_DLOPEN
static boolean gc_src_seek(j_decompress_ptr cinfo, long byte_offset)
{
    (void)cinfo;
    (void)byte_offset;
    return FALSE;
}
#endif

static void gc_src_term(j_decompress_ptr cinfo)
{
    (void)cinfo;
}

gc_mjpeg_decoder_t *gc_mjpeg_decoder_new(char *err, size_t errlen)
{
    if (gc_jpeg_load_api(err, errlen) != 0)
        return NULL;
    gc_mjpeg_decoder_t *d = (gc_mjpeg_decoder_t *)calloc(1, sizeof *d);
    if (!d) {
        if (err && errlen)
            snprintf(err, errlen, "out of memory");
        return NULL;
    }
    return d;
}

void gc_mjpeg_decoder_free(gc_mjpeg_decoder_t *d)
{
    free(d);
}

const char *gc_mjpeg_decoder_last_error(const gc_mjpeg_decoder_t *d)
{
    return d ? d->last_error : "no decoder";
}

void gc_mjpeg_decoder_fit(gc_mjpeg_decoder_t *d, int enabled)
{
    d->fit = enabled;
}

int gc_mjpeg_decoder_decode(gc_mjpeg_decoder_t *d,
                            const uint8_t *jpg, size_t len,
                            uint32_t *dst, int dst_w, int dst_h,
                            int dst_stride_px, int *out_w, int *out_h)
{
    if (!d || !jpg || len < 4 || !dst || dst_stride_px < 1)
        return -1;
    d->last_error[0] = 0;
    d->created = 0;
    d->cinfo.client_data = d;
    d->cinfo.err = g_japi.std_error(&d->jerr.pub);
    d->jerr.pub.error_exit = gc_jerr_exit;
    d->jerr.pub.output_message = gc_jerr_output;

    if (setjmp(d->jb) != 0) {
        if (d->created)
            g_japi.destroy_decompress(&d->cinfo);
        d->created = 0;
        return -1;
    }
    g_japi.create_decompress(&d->cinfo, JPEG_LIB_VERSION,
                             sizeof(struct jpeg_decompress_struct));
    d->created = 1;
    d->cinfo.client_data = d;

    struct gc_mem_src src;
    memset(&src, 0, sizeof src);
    src.init_source = gc_src_init;
    src.fill_input_buffer = gc_src_fill;
    src.skip_input_data = gc_src_skip;
    src.resync_to_restart = gc_src_resync;
    src.term_source = gc_src_term;
    src.next_input_byte = jpg;
    src.bytes_in_buffer = len;
#ifdef GC_JPEG_DLOPEN
    src.start_input_byte = jpg;
    src.current_offset = 0;
    src.seek_input_data = gc_src_seek;
#endif
    src.data = jpg;
    src.len = len;
    d->cinfo.src = (struct jpeg_source_mgr *)&src;

    if (!g_japi.read_header(&d->cinfo, TRUE)) {
        g_japi.destroy_decompress(&d->cinfo);
        d->created = 0;
        return -1;
    }
    d->cinfo.out_color_space = JCS_RGB;
    if (!g_japi.start_decompress(&d->cinfo)) {
        g_japi.destroy_decompress(&d->cinfo);
        d->created = 0;
        return -1;
    }

    int sw = (int)d->cinfo.output_width;
    int sh = (int)d->cinfo.output_height;
    int comps = (int)d->cinfo.output_components;
    if (sw <= 0 || sh <= 0 || comps < 3 || sw > 8192 || sh > 8192) {
        g_japi.destroy_decompress(&d->cinfo);
        d->created = 0;
        return -1;
    }
    size_t rgb_bytes = (size_t)sw * (size_t)sh * 3u;
    uint8_t *rgb = (uint8_t *)malloc(rgb_bytes);
    if (!rgb) {
        g_japi.destroy_decompress(&d->cinfo);
        d->created = 0;
        return -1;
    }
    JSAMPROW row = (JSAMPROW)malloc((size_t)sw * 3u);
    if (!row) {
        free(rgb);
        g_japi.destroy_decompress(&d->cinfo);
        d->created = 0;
        return -1;
    }
    while (d->cinfo.output_scanline < d->cinfo.output_height) {
        JDIMENSION y = d->cinfo.output_scanline;
        if (g_japi.read_scanlines(&d->cinfo, &row, 1) != 1) {
            free(row);
            free(rgb);
            g_japi.destroy_decompress(&d->cinfo);
            d->created = 0;
            return -1;
        }
        memcpy(rgb + (size_t)y * (size_t)sw * 3u, row, (size_t)sw * 3u);
    }
    free(row);
    g_japi.finish_decompress(&d->cinfo);
    g_japi.destroy_decompress(&d->cinfo);
    d->created = 0;

    int dw = dst_w;
    int dh = dst_h;
    if (dw <= 0 && dh <= 0) {
        dw = sw;
        dh = sh;
    } else if (dw <= 0) {
        dw = (int)(((long long)dh * sw + sh / 2) / sh);
    } else if (dh <= 0) {
        dh = (int)(((long long)dw * sh + sw / 2) / sw);
    }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if (dst_stride_px < dw) {
        free(rgb);
        return -1;
    }
    if (d->fit && (long long)dw * sh != (long long)dh * sw) {
        int w = dw, h = dh;
        if ((long long)dw * sh > (long long)dh * sw)
            w = (int)((long long)dh * sw / sh);
        else
            h = (int)((long long)dw * sh / sw);
        if (!w) w = 1;
        if (!h) h = 1;
        int left = (dw - w) / 2, top = (dh - h) / 2;
        for (int y = 0; y < dh; y++) {
            uint32_t *line = dst + (size_t)y * dst_stride_px;
            int edge = y < top || y >= top + h ? dw : left;
            for (int x = 0; x < edge; x++) line[x] = 0xff000000u;
            for (int x = left + w; x < dw; x++) line[x] = 0xff000000u;
        }
        dst += (size_t)top * dst_stride_px + left;
        dw = w;
        dh = h;
    }

    for (int dy = 0; dy < dh; dy++) {
        int sy = (int)(((long long)dy * sh) / dh);
        if (sy >= sh) sy = sh - 1;
        const uint8_t *srow = rgb + (size_t)sy * (size_t)sw * 3u;
        uint32_t *drow = dst + (size_t)dy * (size_t)dst_stride_px;
        for (int dx = 0; dx < dw; dx++) {
            int sx = (int)(((long long)dx * sw) / dw);
            if (sx >= sw) sx = sw - 1;
            const uint8_t *sp = srow + (size_t)sx * 3u;
            drow[dx] = 0xff000000u | ((uint32_t)sp[0] << 16) |
                       ((uint32_t)sp[1] << 8) | (uint32_t)sp[2];
        }
    }
    free(rgb);
    if (out_w) *out_w = sw;
    if (out_h) *out_h = sh;
    return 0;
}
