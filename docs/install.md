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
# or manually:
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

The state directory is **`/data/local/tmp/gogglecam`** on N3/G3 and
**`/data/gogglecam`** on G2 (`e3t_zv900`; G2 can be runtime-permissive, but
the `/data` fallback works even when `/data/local/tmp` is denied). `GOGGLECAM_DIR=/path`
overrides the default for both the daemon and mod. When two goggles share an
adb serial, select the target with `ADB_TRANSPORT=<transport_id>` (see
`adb devices -l`).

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
/data/local/tmp/gogglecam/pip-on` / `pip-off`.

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
  `LD_PRELOAD=/data/local/tmp/gogglecam/mod_gogglecam.so` (and
  `GOGGLECAM_AUTOSTART=1` in the environment). Use the same launch/preload
  mechanism your firmware/loader uses; do **not** kill the stock UI until you
  have a tested relaunch path.

After loading, `/data/local/tmp/gogglecam/mod.log` should show `mod start` and
`surfaces=N` once the UI has pushed at least one frame.

> If you already run OpenDJI `display-hook` + `sdr-view`, check whether your
> preload order leaves `mod_gogglecam.so` interposing the real push. If the
> analog fullscreen view overwrites GRAP0 in a `pre_push` callback without
> calling the real push again, open an issue with logs — this is a known
> integration point to verify on hardware.

## 5. Prepare before switching USB role

Because host mode drops ADB on the same USB-C port, do all ADB-dependent steps
first:

1. Enable the overlay (e.g. `adb shell touch /data/local/tmp/gogglecam/pip-on`
   or set `pip=1` in conf).
2. Remove `capture-off` and start the capture daemon in the background with
   wait-for-device:

   ```sh
   # state dir: /data/local/tmp/gogglecam on N3/G3, /data/gogglecam on G2
   adb shell 'cd /data/local/tmp/gogglecam && rm -f capture-off && \
     (setsid ./gogglecam_capture --source usbfs --width 640 --height 480 \
       --wait-device 300 --log /data/local/tmp/gogglecam/capture.log \
       --status /data/local/tmp/gogglecam/capture.status \
       >/dev/null 2>&1 &)'
   ```

   The daemon will retry every 500 ms for up to 300 s waiting for a compatible webcam.
   Start `keep_awake` / arm `/data/sysmode/ac103_disable_shutdown` if you want
   to avoid the stock idle suspend/power-off during long bench tests.
3. Optional: set `logcat` / check `mod.log` once the UI is running.

## 6. Switch to USB host and attach the webcam

1. Have the powered hub ready (external power on, webcam plugged into its
   downstream port).
2. Put the goggles' USB-C port into host role. **This is the open hardware
   experiment** (see [feasibility.md](feasibility.md)). Start read-only: check
   `/sys/class/typec_usb_0/typec_usb/otg_state`, `/sys/class/typec/port0/*`,
   and dmesg if available. On N3, OpenDJI documents `/data/usb_debug` as a
   `dji_sys` host/device role flip marker; use it only if you accept the risk
   of dropping USB/ADB and needing a power-cycle, and record what changes in
   the probe output. Some OTG hubs/adapters negotiate host role automatically
   when attached.
3. Plug the hub's upstream USB-C into the goggles. ADB may disappear — that is
   expected in host mode. Wait a few seconds; the daemon's `capture.log`
   (readable after returning to device mode or via a serial/other link) should
   show `waiting for UVC device` then `start ...` once the webcam enumerates.

## 7. Observe and stop

- If the overlay is enabled and the daemon is publishing, the webcam view
  appears after the first decoded frame (within a second or two of `start`).
- Turn the overlay off by removing `pip-on`/touching `pip-off` (if you have a
  control path while hosting), or return to device mode/ADB and toggle; the mod
  restores the backed-up stock pixels and repushes.
- Stop capture: `touch /data/local/tmp/gogglecam/capture-off` (or `kill` the
  daemon when you have a shell).

## 8. Restore stock / recovery

- Remove `/data/local/tmp/gogglecam` and the mod from your loader/preload set.
- If the UI misbehaves after loading the mod, use your loader kill switch or
  remove the mod and power-cycle; the mod writes only `/data/local/tmp` files
  and the UI's own framebuffer memory.
- If host mode/role experiments leave USB dead, power-cycle the goggles (long
  press power). No persistent USB/role setting is written by GoggleCam.

## Status of on-device steps

Everything above is a bench procedure, not yet reported as executed on N3/G2.
When you run it, capture `gogglecam-probe.txt`, `capture.log`, `capture.status`,
`mod.log`, `dmesg`/logcat if available, and open an issue / PR updating
[roadmap.md](roadmap.md).
