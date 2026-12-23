/* Minimal jconfig.h for the IJG libjpeg 6b ABI shipped on DJI Goggles
 * (N3 / G2 / G3 stock system images all contain libjpeg.so built as 6b,
 * JPEG_LIB_VERSION 62).  We only use the decompressor public API; the
 * device build resolves the functions with dlopen() against /system/lib64/libjpeg.so. */
#ifndef GC_JPEG6B_JCONFIG_H
#define GC_JPEG6B_JCONFIG_H
#define JPEG_LIB_VERSION 62
#define BITS_IN_JSAMPLE 8
#define HAVE_LOCALE_H 1
#define HAVE_STDDEF_H 1
#define HAVE_STDLIB_H 1
#define HAVE_UNSIGNED_CHAR 1
#define HAVE_UNSIGNED_SHORT 1
#undef D_ARITH_CODING_SUPPORTED
#undef C_ARITH_CODING_SUPPORTED
#undef MEM_SRCDST_SUPPORTED
#undef WITH_SIMD
#undef RIGHT_SHIFT_IS_UNSIGNED
#undef INCOMPLETE_TYPES_BROKEN
#undef NEED_BSD_STRINGS
#undef NEED_SYS_TYPES_H
#endif
