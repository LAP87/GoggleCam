#include "gc_test.h"
#include "decode/mjpeg_decode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

typedef struct {
    struct jpeg_destination_mgr pub;
    uint8_t *buf;
    size_t cap;
    size_t size;
} mem_dest_t;

static void dest_init(j_compress_ptr cinfo)
{
    mem_dest_t *d = (mem_dest_t *)cinfo->dest;
    d->buf = (uint8_t *)malloc(65536);
    if (!d->buf) exit(1);
    d->cap = 65536;
    d->size = 0;
    d->pub.next_output_byte = d->buf;
    d->pub.free_in_buffer = d->cap;
}

static boolean dest_empty(j_compress_ptr cinfo)
{
    mem_dest_t *d = (mem_dest_t *)cinfo->dest;
    d->size = d->cap;
    size_t ncap = d->cap * 2;
    uint8_t *nb = (uint8_t *)realloc(d->buf, ncap);
    if (!nb) exit(1);
    d->buf = nb;
    d->cap = ncap;
    d->pub.next_output_byte = d->buf + d->size;
    d->pub.free_in_buffer = d->cap - d->size;
    return TRUE;
}

static void dest_term(j_compress_ptr cinfo)
{
    mem_dest_t *d = (mem_dest_t *)cinfo->dest;
    d->size = d->cap - d->pub.free_in_buffer;
}

static uint8_t *make_jpeg(int w, int h, const uint8_t *rgb, size_t *out_len)
{
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    memset(&cinfo, 0, sizeof cinfo);
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    mem_dest_t dest;
    memset(&dest, 0, sizeof dest);
    dest.pub.init_destination = dest_init;
    dest.pub.empty_output_buffer = dest_empty;
    dest.pub.term_destination = dest_term;
    cinfo.dest = &dest.pub;
    cinfo.image_width = (JDIMENSION)w;
    cinfo.image_height = (JDIMENSION)h;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, 92, TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = (JSAMPROW)(rgb + (size_t)cinfo.next_scanline * (size_t)w * 3u);
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    *out_len = dest.size;
    return dest.buf;
}

static int near(int a, int b, int tol)
{
    return abs(a - b) <= tol;
}

static void check_pixel(uint32_t got, int r, int g, int b, const char *msg)
{
    int gr = (got >> 16) & 0xff;
    int gg = (got >> 8) & 0xff;
    int gb = got & 0xff;
    int ga = (got >> 24) & 0xff;
    if (ga != 255 || !near(gr, r, 28) || !near(gg, g, 28) || !near(gb, b, 28)) {
        fprintf(stderr, "FAIL %s: got rgba(%d,%d,%d,%d) want (%d,%d,%d,255)\n",
                msg, gr, gg, gb, ga, r, g, b);
        exit(1);
    }
    g_checks++;
}

int main(void)
{
    enum { W = 64, H = 48 };
    uint8_t rgb[W * H * 3];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t *p = &rgb[(y * W + x) * 3];
            if (y < H / 2 && x < W / 2) { p[0] = 250; p[1] = 20; p[2] = 20; }       /* red */
            else if (y < H / 2 && x >= W / 2) { p[0] = 20; p[1] = 240; p[2] = 30; } /* green */
            else if (y >= H / 2 && x < W / 2) { p[0] = 20; p[1] = 30; p[2] = 245; } /* blue */
            else { p[0] = 240; p[1] = 240; p[2] = 240; }                            /* white */
        }
    }
    size_t jlen = 0;
    uint8_t *jpg = make_jpeg(W, H, rgb, &jlen);
    CHECK(jpg != NULL && jlen > 100, "jpeg generated");
    CHECK(jpg[0] == 0xff && jpg[1] == 0xd8, "SOI");

    char err[128];
    gc_mjpeg_decoder_t *dec = gc_mjpeg_decoder_new(err, sizeof err);
    CHECK(dec != NULL, "decoder new");

    uint32_t out[W * H];
    memset(out, 0, sizeof out);
    int ow = 0, oh = 0;
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, jpg, jlen, out, 0, 0, W, &ow, &oh), 0,
             "decode valid");
    CHECK_EQ(ow, W, "native width");
    CHECK_EQ(oh, H, "native height");
    check_pixel(out[(H / 4) * W + W / 4], 250, 20, 20, "red quadrant");
    check_pixel(out[(H / 4) * W + 3 * W / 4], 20, 240, 30, "green quadrant");
    check_pixel(out[(3 * H / 4) * W + W / 4], 20, 30, 245, "blue quadrant");
    check_pixel(out[(3 * H / 4) * W + 3 * W / 4], 240, 240, 240, "white quadrant");

    /* Invalid JPEG triggers error_exit/longjmp and leaves decoder usable. */
    const uint8_t junk[] = {0xff, 0xd8, 0x12, 0x34, 0x56, 0x78};
    uint32_t junkout[16];
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, junk, sizeof junk, junkout, 4, 4, 4,
                                     NULL, NULL), -1, "invalid jpeg fails");
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, junk, 2, junkout, 4, 4, 4, NULL, NULL),
             -1, "short jpeg fails");
    memset(out, 0, sizeof out);
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, jpg, jlen, out, 0, 0, W, NULL, NULL), 0,
             "decoder reusable after error");

    /* Scaled decode into a 32x24 destination. */
    uint32_t small[32 * 24];
    memset(small, 0, sizeof small);
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, jpg, jlen, small, 32, 24, 32, &ow, &oh),
             0, "scaled decode");
    CHECK_EQ(ow, W, "out_w stays native");
    CHECK_EQ(oh, H, "out_h stays native");
    check_pixel(small[(24 / 4) * 32 + 32 / 4], 250, 20, 20, "scaled red");
    check_pixel(small[(3 * 24 / 4) * 32 + 3 * 32 / 4], 240, 240, 240, "scaled white");

    gc_mjpeg_decoder_fit(dec, 1);
    uint32_t box[32 * 33] = {0};
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, jpg, jlen, box, 32, 32, 33, NULL, NULL), 0, "letterbox");
    CHECK(box[3*33] == 0xff000000u && box[28*33] == 0xff000000u, "black bars");
    CHECK(box[32] == 0 && box[31*33+32] == 0, "stride padding untouched");
    check_pixel(box[10*33+8], 250, 20, 20, "centered image");
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, jpg, jlen, box, 32, 12, 33, NULL, NULL), 0, "pillarbox");
    CHECK(box[6*33+7] == 0xff000000u && box[6*33+24] == 0xff000000u, "side bars");
    CHECK_EQ(gc_mjpeg_decoder_decode(dec, jpg, jlen, box, 32, 12, 31, NULL, NULL), -1, "short stride");
    gc_mjpeg_decoder_free(dec);
    free(jpg);
    printf("test_mjpeg: OK (%d checks)\n", g_checks);
    return 0;
}
