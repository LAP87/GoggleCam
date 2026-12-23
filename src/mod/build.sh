#!/bin/sh
# Cross-build mod_gogglecam.so for aarch64/bionic (Android 9, API 28).
set -eu
cd "$(dirname "$0")/../.."
OUT="${OUT:-build}"
mkdir -p "$OUT"
OUT_ABS="$(cd "$OUT" && pwd)"

if command -v aarch64-linux-android28-clang >/dev/null 2>&1; then
    aarch64-linux-android28-clang -O2 -Wall -Wextra -std=c11 -D_GNU_SOURCE \
        -fPIC -fvisibility=hidden -Isrc -shared -o "$OUT/mod_gogglecam.so" \
        src/mod/gogglecam_mod.c src/mod/mod_core.c src/canvas/canvas_shm.c \
        src/compositor/pip_compose.c
elif docker image inspect opendji-mods-builder >/dev/null 2>&1; then
    ROOT_ABS="$(pwd)"
    docker run --rm -v "$ROOT_ABS":/src -v "$OUT_ABS":/out opendji-mods-builder \
        sh -c 'aarch64-linux-android28-clang -O2 -Wall -Wextra -std=c11 \
               -D_GNU_SOURCE -fPIC -fvisibility=hidden -I/src/src -shared \
               -o /out/mod_gogglecam.so \
               /src/src/mod/gogglecam_mod.c /src/src/mod/mod_core.c \
               /src/src/canvas/canvas_shm.c /src/src/compositor/pip_compose.c \
              '
else
    echo "no NDK / opendji-mods-builder image; host syntax check only" >&2
    cc -fsyntax-only -Wall -Wextra -std=c11 -D_GNU_SOURCE -Isrc \
        src/mod/gogglecam_mod.c src/mod/mod_core.c src/canvas/canvas_shm.c \
        src/compositor/pip_compose.c
    exit 0
fi
file "$OUT/mod_gogglecam.so"
