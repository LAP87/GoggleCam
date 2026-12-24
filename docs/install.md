# Bench install & bring-up

**Scope:** personally owned N3 / G2, root/ADB already available via the
OpenDJI research path, bench environment. Expect to power-cycle the goggles if
a USB role experiment goes wrong. Nothing here writes `/system` or partitions.

## 0. Prerequisites

- Goggles N3 (`ZV300`, e.g. fw `01.00.0900`) or Goggles 2 (`ZV900`, e.g. V01.05
  root path), rooted ADB working. See OpenDJI `tools/root/` and findings for
  your firmware; do not update firmware on a rooted unit without a recovery plan.
- Host with `adb`, `cc`, `make`, libjpeg headers, and either Android NDK r27c on
  `PATH` or the OpenDJI `opendji-mods-builder` Docker image.
- Powered USB-C hub, MJPEG UVC webcam, mount as in [hardware.md](hardware.md).

## 1. Build and host-test

```sh
make test
./device/build.sh   # build/gogglecam_capture (aarch64/bionic)
./src/mod/build.sh  # build/mod_gogglecam.so (aarch64/bionic)
```

The device binary `dlopen`s `/system/lib64/libjpeg.so` at runtime (no libjpeg
link dependency). The mod is a plain shared object with `odji_mod_entry` and
`duss_hal_display_push_frame` exports.

## 2. Read-only probe first

With ADB connected and the unit booted normally (set `ANDROID_SERIAL=<serial>`
if more than one adb device is attached):

```sh
ADB_TRANSPORT=<id> ./tools/probe_adb.sh        # -> gogglecam-probe.txt
# or ANDROID_SERIAL=<serial> if only one device is attached
# or manually (use /data/gogglecam_probe.sh on G2, or /data/local/gogglecam_probe.sh
# if /data/local/tmp is denied):
adb push tools/probe.sh /data/local/tmp/gogglecam_probe.sh
adb shell sh /data/local/tmp/gogglecam_probe.sh > gogglecam-probe.txt
```

Attach `gogglecam-probe.txt` to an issue. It answers: kernel config / modules
(UVC built-in?), `/dev/video*`, `/dev/bus/usb`, USB role sysfs state, display
maps, libjpeg/libusb presence, SELinux context. It changes nothing.

Also validate the usbfs capture code on a Linux PC with the C920 plugged into
the PC (much easier debugging than on the goggles):

```sh
make host
sudo ./build/gogglecam_capture --source usbfs --shm /tmp/cam.shm \
    --log /tmp/gc.log --status /tmp/gc.status --max-frames 30
./build/check_canvas /tmp/cam.shm 640 480 1
```

If the C920 is bound by the PC's `uvcvideo`, the code's
`USBDEVFS_DISCONNECT_CLAIM` fallback should detach and claim it. (Unplug/replug
afterwards returns it to the kernel driver.) If the PC test fails, fix that
before touching the goggles.

## 3. Push and configure

```sh
./tools/deploy.sh
```

This creates the state directory with:

- `gogglecam_capture` (executable)
- `mod_gogglecam.so`
- `gogglecam.conf` (copy of `tools/gogglecam.conf.example`, PIP off by default)
- `capture-off` (safety flag; remove to allow capture)

The state directory is selected automatically:

- **N3/G3:** `/data/local/tmp/gogglecam` when `/data/local/tmp` is writable by
  the root shell, otherwise `/data/local/gogglecam`. Live N3 fw `1000+`/build
  `38448` denies `/data/local/tmp` to `su:s0`; `/data/local/gogglecam` is
  `system_data_file` and works for both the daemon and `dji_glasses`.
- **G2 (`e3t_zv900`):** `/data/gogglecam` (works even when `/data/local/tmp`
  is denied).

`GOGGLECAM_DIR=/path` overrides the default for both the daemon and mod. When
two goggles share an adb serial, select the target with
`ADB_TRANSPORT=<transport_id>` (see `adb devices -l`).

Edit `gogglecam.conf` in the state directory (`/data/gogglecam/gogglecam.conf`
on G2) as desired (see [protocol.md](protocol.md#4-overlay-mod-config-and-flags)).
For example to enable PIP in the top-right at 480×360:

```ini
pip=1
corner=top-right
width=480
border=3
margin=24
```

or leave `pip=0` and control it at runtime with `touch
<state-dir>/pip-on` / `pip-off` (e.g. `/data/local/gogglecam` on N3 fw 1000+).

## 4. Load the overlay mod into `dji_glasses`

The mod must be active inside the goggles UI process **before** the display
push is resolved. Two supported patterns:

- **OpenDJI odji loader (preferred if you already use it):** copy
  `mod_gogglecam.so` where the loader scans mods and include it in the
  interposing preload set (same as OpenDJI `display-hook`) so its
  `duss_hal_display_push_frame()` wrapper is in place before `libduml_hal` calls
  are bound. The mod exports `odji_mod_entry()`, so the loader's API check and
  crash guard work. You may need to merge `standalone-mod.json` with your manifest.
- **Direct preload:** launch `dji_glasses` with
  `LD_PRELOAD=<state-dir>/mod_gogglecam.so` (and `GOGGLECAM_AUTOSTART=1` in
  the environment). Use the same launch/preload mechanism your firmware/loader
  uses; do **not** kill the stock UI until you have a tested relaunch path.

After loading, `<state-dir>/mod.log` should show `mod start` and `surfaces=N`
once the UI has pushed at least one frame.

> If you already run OpenDJI `display-hook` + `sdr-view`, check whether your
> preload order leaves `mod_gogglecam.so` interposing the real push. If the
> analog fullscreen view overwrites GRAP0 in a `pre_push` callback without
> calling the real push again, open an issue with logs — this is a known
> integration point to verify on hardware.

## 5. Prepare before switching USB role

Because host mode drops ADB on the same USB-C port, do all ADB-dependent steps
first:

1. Enable the overlay (e.g. `adb shell touch <state-dir>/pip-on` or set
   `pip=1` in conf).
2. Remove `capture-off` and start the capture daemon in the background with
   wait-for-device (use the state dir printed by `tools/deploy.sh`):

   ```sh
   GC_DIR=/data/local/gogglecam   # or /data/local/tmp/gogglecam, /data/gogglecam on G2
   adb shell "cd $GC_DIR && rm -f capture-off && \
     (setsid ./gogglecam_capture --source usbfs --width 640 --height 480 \
       --wait-device 900 --log $GC_DIR/capture.log \
       --status $GC_DIR/capture.status \
       >/dev/null 2>&1 &)"
   ```

   The daemon will retry every 500 ms while waiting for a compatible webcam (tested with a C920).
   Start `keep_awake` / arm `/data/sysmode/ac103_disable_shutdown` if you want
   to avoid the stock idle suspend/power-off during long bench tests.
3. Optional: set `logcat` / check `mod.log` once the UI is running.

## 6. Switch to USB host and attach the webcam

1. Have the OTG hub ready with the webcam plugged into its downstream port and
   external power on if the hub is powered.
2. Start with the **natural role negotiation** (verified on N3 2026-12-24 with
   a Logitech C920):
   unplug the PC USB cable from the goggles, then plug the USB-C OTG hub into
   the goggles. N3's dual-role port negotiates host automatically:
   `otg_state` goes `3/peripheral` → `9/host`, `attach_state=as_dfp`, ADB
   disappears, and the webcam enumerates (on N3 with C920: `046d:082d` at
   `/dev/bus/usb/003/002`). Wait for the daemon's `capture.log` to show
   `start ...` once the webcam enumerates (C920: `fmt=3 frame=1 640x480
   @30.00 fps MJPEG`).
3. To get ADB back for inspection: unplug the OTG hub (the port returns to
   `1/idle`), then plug the PC USB cable into the goggles (`3/peripheral`,
   `udc=configured`). ADB normally returns in a few seconds with no power
   cycle.
4. Forcing `echo 2 > /sys/class/typec_usb_0/typec_usb/otg_state` while the PC
   cable is still attached also enters host mode, but can leave the goggles in
   an invalid host-to-host state (observed one N3 drop/power-off ~11 s later).
   Prefer the natural unplug/hub-replug sequence above. If role experiments
   leave USB dead, power-cycle the goggles (long press power).

## 7. Observe and stop

- If the overlay is enabled and the daemon is publishing, the webcam view
  appears after the first decoded frame (within a second or two of `start`).
- Turn the overlay off by removing `pip-on`/touching `pip-off` (if you have a
  control path while hosting), or return to device mode/ADB and toggle; the mod
  restores the backed-up stock pixels and repushes.
- Stop capture: `touch <state-dir>/capture-off` (or `kill` the daemon when you
  have a shell).

## 8. Restore stock / recovery

- Remove `<state-dir>` (`/data/local/gogglecam`, `/data/local/tmp/gogglecam` or
  `/data/gogglecam`) and the mod from your loader/preload set.
- If the UI misbehaves after loading the mod, use your loader kill switch or
  remove the mod and power-cycle; the mod writes only state-dir files and the
  UI's own framebuffer memory.
- If host mode/role experiments leave USB dead, power-cycle the goggles (long
  press power). No persistent USB/role setting is written by GoggleCam.

## Status of on-device steps

- **N3 direct C920 capture (fw 1300, build 38448, 2026-12-24): verified live.**
  Natural OTG-hub role negotiation worked; daemon negotiated `046d:082d`
  `/dev/bus/usb/003/002`, 640×480@30 MJPEG, alt 4, and captured **301 frames,
  0 drops, ~16 fps settled**, with a readable non-black canvas. Details:
  [findings](../findings/2026-12-23-recon.md) §12.
- Still open: G2 direct capture, in-UI overlay mod (`dji_glasses`), latency and
  coexistence with OpenDJI display mods. When you run those, capture
  `gogglecam-probe.txt`, `capture.log`, `capture.status`, `mod.log`, and open
  an issue / PR updating [roadmap.md](roadmap.md).
