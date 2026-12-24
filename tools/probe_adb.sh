#!/bin/sh
# Push tools/probe.sh to a connected goggles over adb, run it read-only, and
# save the output locally (default ./gogglecam-probe.txt).
set -eu
cd "$(dirname "$0")/.."
OUT="${1:-gogglecam-probe.txt}"
# Use ANDROID_SERIAL=<serial> (or ADB_TRANSPORT=<id>) when more than one adb
# device is attached.
adb_cmd() {
    if [ -n "${ADB_TRANSPORT:-}" ]; then
        adb -t "$ADB_TRANSPORT" "$@"
    elif [ -n "${ANDROID_SERIAL:-}" ]; then
        adb -s "$ANDROID_SERIAL" "$@"
    else
        adb "$@"
    fi
}
# G2 fw 19109 and some N3 builds deny su:s0 access to /data/local/tmp; use
# /data/gogglecam or /data/local/gogglecam there.
PRODUCT="$(adb_cmd shell getprop ro.product.name 2>/dev/null | tr -d '\r\n ')"
case "$PRODUCT" in
    e3t_zv900) REMOTE=/data/gogglecam_probe.sh ;;
    *)
        if adb_cmd shell '[ -w /data/local/tmp ]' >/dev/null 2>&1; then
            REMOTE=/data/local/tmp/gogglecam_probe.sh
        else
            REMOTE=/data/local/gogglecam_probe.sh
        fi
        ;;
esac
adb_cmd push tools/probe.sh "$REMOTE" >/dev/null
adb_cmd shell sh "$REMOTE" > "$OUT" 2>&1 || true
echo "saved $OUT ($(wc -l < "$OUT") lines)"
