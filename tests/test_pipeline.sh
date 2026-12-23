#!/bin/sh
# Host end-to-end pipeline check: JPEG fixture -> gogglecam_capture -> shm -> reader.
set -eu
DIR="$(cd "$(dirname "$0")/.." && pwd)"
TMP="${TMPDIR:-/tmp}/gogglecam-pipeline-$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT

"$DIR/build/make_fixture" "$TMP/frames.bin" 3 320 240
"$DIR/build/gogglecam_capture_host" --source file --input "$TMP/frames.bin" \
    --shm "$TMP/cam-canvas.shm" --width 320 --height 240 --max-frames 3 \
    --log "$TMP/capture.log" --status "$TMP/capture.status"
"$DIR/build/check_canvas" "$TMP/cam-canvas.shm" 320 240 3

# Raw single-JPEG file path (not length prefixed): write first frame bytes.
"$DIR/build/make_fixture" "$TMP/raw_frames.bin" 1 320 240
dd if="$TMP/raw_frames.bin" of="$TMP/one.jpg" bs=1 skip=4 2>/dev/null
"$DIR/build/gogglecam_capture_host" --source file --input "$TMP/one.jpg" \
    --shm "$TMP/raw-canvas.shm" --width 320 --height 240 --max-frames 1
"$DIR/build/check_canvas" "$TMP/raw-canvas.shm" 320 240 1

# Missing file fails cleanly.
if "$DIR/build/gogglecam_capture_host" --source file --input "$TMP/nope.bin" \
    --shm "$TMP/nope.shm" --width 320 --height 240 >/dev/null 2>&1; then
    echo "expected failure for missing input" >&2
    exit 1
fi
echo "test_pipeline: OK"
