#!/bin/sh
# Push GoggleCam artifacts to a connected goggles over adb.
# Does NOT restart the UI or change USB modes; see docs/install.md.
set -eu
cd "$(dirname "$0")/.."
DIR=/data/local/tmp/gogglecam
# Use ANDROID_SERIAL=<serial> when more than one adb device is attached.
adb_cmd() {
    if [ -n "${ANDROID_SERIAL:-}" ]; then
        adb -s "$ANDROID_SERIAL" "$@"
    else
        adb "$@"
    fi
}
adb_cmd devices >/dev/null
adb_cmd shell "mkdir -p $DIR" >/dev/null
adb_cmd push build/gogglecam_capture "$DIR/gogglecam_capture" >/dev/null
adb_cmd push build/mod_gogglecam.so "$DIR/mod_gogglecam.so" >/dev/null
adb_cmd push tools/gogglecam.conf.example "$DIR/gogglecam.conf" >/dev/null
adb_cmd shell "chmod 755 $DIR/gogglecam_capture; chmod 644 $DIR/mod_gogglecam.so $DIR/gogglecam.conf; touch $DIR/capture-off" >/dev/null
echo "pushed to $DIR"
echo "next: read docs/install.md (USB host role + preload/loader setup, owned hardware only)"
