#!/bin/sh
# Push tools/probe.sh to a connected goggles over adb, run it read-only, and
# save the output locally (default ./gogglecam-probe.txt).
set -eu
cd "$(dirname "$0")/.."
OUT="${1:-gogglecam-probe.txt}"
# Use ANDROID_SERIAL=<serial> when more than one adb device is attached.
adb_cmd() {
    if [ -n "${ANDROID_SERIAL:-}" ]; then
        adb -s "$ANDROID_SERIAL" "$@"
    else
        adb "$@"
    fi
}
adb_cmd push tools/probe.sh /data/local/tmp/gogglecam_probe.sh >/dev/null
adb_cmd shell sh /data/local/tmp/gogglecam_probe.sh > "$OUT" 2>&1 || true
echo "saved $OUT ($(wc -l < "$OUT") lines)"
