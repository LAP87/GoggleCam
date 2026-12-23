/* make_fixture — generate a length-prefixed MJPEG fixture for host tests. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

typedef struct {
    struct jpeg_destination_mgr pub;
    uint8_t *buf;
    size_t cap, size;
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

static uint8_t *encode_jpeg(int w, int h, int idx, size_t *out_len)
{
    uint8_t *rgb = (uint8_t *)malloc((size_t)w * (size_t)h * 3);
    if (!rgb) exit(1);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3;
            p[0] = (uint8_t)(x * 255 / (w > 1 ? w - 1 : 1));
            p[1] = (uint8_t)(y * 255 / (h > 1 ? h - 1 : 1));
            p[2] = (uint8_t)(idx * 60);
        }
    }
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
    jpeg_set_quality(&cinfo, 90, TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = (JSAMPROW)(rgb + (size_t)cinfo.next_scanline * (size_t)w * 3u);
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    free(rgb);
    *out_len = dest.size;
    return dest.buf;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: make_fixture OUT [frames] [w] [h]\n");
        return 2;
    }
    const char *out = argv[1];
    int frames = argc > 2 ? atoi(argv[2]) : 3;
    int w = argc > 3 ? atoi(argv[3]) : 320;
    int h = argc > 4 ? atoi(argv[4]) : 240;
    FILE *f = fopen(out, "wb");
    if (!f) {
        perror(out);
        return 1;
    }
    for (int i = 0; i < frames; i++) {
        size_t len = 0;
        uint8_t *jpg = encode_jpeg(w, h, i, &len);
        uint8_t hdr[4] = {
            (uint8_t)(len & 0xff), (uint8_t)((len >> 8) & 0xff),
            (uint8_t)((len >> 16) & 0xff), (uint8_t)((len >> 24) & 0xff)
        };
        fwrite(hdr, 1, 4, f);
        fwrite(jpg, 1, len, f);
        free(jpg);
    }
    fclose(f);
    return 0;
}
