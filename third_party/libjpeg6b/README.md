# libjpeg 6b public headers (vendored)

`jpeglib.h` and `jmorecfg.h` are the IJG libjpeg 6b / libjpeg-turbo 1.5 API
headers.  `jconfig.h` is a minimal config selecting the 6b ABI
(`JPEG_LIB_VERSION 62`), matching `/system/lib64/libjpeg.so` on the stock
DJI Goggles N3 and Goggles 2 images (verified: `jpeg_CreateDecompress` checks
version `0x3e` and `sizeof(struct jpeg_decompress_struct) == 0x278`).

The headers carry the IJG license; see `README.ijg`.  The device binary does
not link against a bundled JPEG library — it `dlopen()`s the stock
`libjpeg.so`.  Host builds use the system `libjpeg` headers/library instead.

**Android libjpeg ABI note:** the stock DJI/AOSP `libjpeg.so` extends
`struct jpeg_source_mgr` with `start_input_byte`, `current_offset` and
`seek_input_data` (so callbacks start at offset 0x20, not 0x10), while
`struct jpeg_decompress_struct` / `jpeg_error_mgr` still match the 6b layout.
`src/decode/mjpeg_decode.c` defines its own source manager with the AOSP
fields under `GC_JPEG_DLOPEN`, guarded by `_Static_assert`s on every offset.
