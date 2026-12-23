# libjpeg 6b public headers (vendored)

`jpeglib.h` and `jmorecfg.h` are the IJG libjpeg 6b / libjpeg-turbo 1.5 API
headers.  `jconfig.h` is a minimal config selecting the 6b ABI
(`JPEG_LIB_VERSION 62`), matching `/system/lib64/libjpeg.so` on the stock
DJI Goggles N3 and Goggles 2 images (verified: `jpeg_CreateDecompress` checks
version `0x3e` and `sizeof(struct jpeg_decompress_struct) == 0x278`).

The headers carry the IJG license; see `README.ijg`.  The device binary does
not link against a bundled JPEG library — it `dlopen()`s the stock
`libjpeg.so`.  Host builds use the system `libjpeg` headers/library instead.
