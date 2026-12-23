#!/bin/sh
# Push tools/probe.sh to a connected goggles over adb, run it read-only, and
# save the output locally (default ./gogglecam-probe.txt).
set -eu
cd "$(dirname "$0")/.."
OUT="${1:-gogglecam-probe.txt}"
adb push tools/probe.sh /data/local/tmp/gogglecam_probe.sh >/dev/null
adb shell sh /data/local/tmp/gogglecam_probe.sh > "$OUT" 2>&1 || true
echo "saved $OUT ($(wc -l < "$OUT") lines)"
