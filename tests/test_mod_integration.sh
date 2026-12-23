#!/bin/sh
set -eu
DIR="$(cd "$(dirname "$0")/.." && pwd)"
TMP="${TMPDIR:-/tmp}/gogglecam-mod-$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT
GOGGLECAM_AUTOSTART=1 GOGGLECAM_DIR="$TMP" \
LD_PRELOAD="$DIR/build/mod_gogglecam_host.so:$DIR/build/libgc_fake_hal.so" \
    "$DIR/build/test_mod_integration" "$TMP"
