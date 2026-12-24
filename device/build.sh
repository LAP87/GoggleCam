#!/bin/sh
# Cross-build the on-device capture daemon for aarch64/bionic (Android 9, API 28).
# Uses a local NDK clang if present, otherwise the OpenDJI NDK Docker image,
# otherwise falls back to a host syntax check.
set -eu
cd "$(dirname "$0")/.."
OUT="${OUT:-build}"
mkdir -p "$OUT"
OUT_ABS="$(cd "$OUT" && pwd)"
SRC_FILES="device/gogglecam_capture.c src/canvas/canvas_shm.c src/capture/recorder.c \
src/compositor/pip_compose.c src/uvc/uvc_proto.c src/decode/mjpeg_decode.c \
src/uvc/uvc_capture.c src/uvc/v4l2_capture.c src/mod/mod_core.c"

if command -v aarch64-linux-android28-clang >/dev/null 2>&1; then
    aarch64-linux-android28-clang -O2 -Wall -Wextra -std=c11 -D_GNU_SOURCE \
        -DGC_JPEG_DLOPEN -Isrc -Ithird_party/libjpeg6b \
        -fPIE -pie -o "$OUT/gogglecam_capture" $SRC_FILES
elif docker image inspect opendji-mods-builder >/dev/null 2>&1; then
    ROOT_ABS="$(pwd)"
    docker run --rm -v "$ROOT_ABS":/src -v "$OUT_ABS":/out opendji-mods-builder \
        sh -c 'aarch64-linux-android28-clang -O2 -Wall -Wextra -std=c11 \
               -D_GNU_SOURCE -DGC_JPEG_DLOPEN -I/src/src -I/src/third_party/libjpeg6b \
               -fPIE -pie -o /out/gogglecam_capture \
               /src/device/gogglecam_capture.c /src/src/canvas/canvas_shm.c /src/src/capture/recorder.c \
               /src/src/compositor/pip_compose.c /src/src/uvc/uvc_proto.c \
               /src/src/decode/mjpeg_decode.c /src/src/uvc/uvc_capture.c \
               /src/src/uvc/v4l2_capture.c /src/src/mod/mod_core.c \
              '
else
    echo "no NDK / opendji-mods-builder image; host syntax check only" >&2
    cc -fsyntax-only -Wall -Wextra -std=c11 -D_GNU_SOURCE -DGC_JPEG_DLOPEN \
        -Isrc -Ithird_party/libjpeg6b $SRC_FILES
    exit 0
fi
file "$OUT/gogglecam_capture"
