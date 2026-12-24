# Architecture

## 1. Goal and shape

GoggleCam turns a USB webcam (first target: Logitech C920) into an on-goggles
video source for **DJI Goggles N3 (`ZV300`)** and **DJI Goggles 2 (`ZV900`)**.
Two display shapes share one compositor:

- **PiP** — a small camera window over the stock flight/UI view. The wearer
  keeps the flight view (pilot) while the webcam adds a second view in the
  corner (observer / spotter / see-what-is-in-front).
- **Full** — the camera fills the 1920×1080 frame, letterboxed to preserve
  aspect ratio.

The project is split into two processes so capture never depends on the UI
process staying alive and the UI mod never blocks on USB:

```text
┌──────────────────────────── goggles (aarch64, Android 9) ───────────────────────────┐
│                                                                                      │
│  C920 ──USB──► /dev/bus/usb/BBB/DDD                                                  │
│                    │  usbfs isochronous URBs (UVC MJPEG)                             │
│                    ▼                                                                 │
│          gogglecam_capture                                                           │
│            uvc_capture.c ──► uvc_proto.c (payload headers, FID/EOF, frame assembly)  │
│            mjpeg_decode.c ──► ARGB8888 (stock /system/lib64/libjpeg.so)             │
│            canvas_shm.c    ──► <state-dir>/cam-canvas.shm                           │
│                                           │ mmap (read-only)                          │
│                                           ▼                                          │
│  dji_glasses + mod_gogglecam.so                                                      │
│    interposes duss_hal_display_push_frame                                            │
│    scans /proc/self/maps for exact 1920*1080*4 rw dmabuf surfaces                    │
│    pip_compose.c composites the canvas into each surface as PiP/full                 │
│    forwards the real push; when the UI is idle, repushes the last frame              │
│                                                                                      │
└──────────────────────────────────────────────────────────────────────────────────────┘
```

## 2. Why usbfs instead of `/dev/video0`

The stock N3 `0900` and G2 `0112` module trees ship `gspca_main.ko` and
`libusb.so`/`libjpeg.so`, but **no `uvcvideo.ko`** (see findings). On a stock
image `/dev/video0` therefore generally will not appear for a C920. Rather than
build a kernel module against vendor ABIs (G2 Linux 4.9.130-rt125, N3
5.4.123-rt59), `gogglecam_capture` speaks UVC over Linux usbfs:

- claim the VideoControl and VideoStreaming interfaces (`USBDEVFS_CLAIMINTERFACE`,
  with `USBDEVFS_DISCONNECT_CLAIM` fallback if a kernel driver is bound);
- send the UVC `VS_PROBE_CONTROL` / `VS_COMMIT_CONTROL` class requests for the
  selected MJPEG format/frame/interval;
- pick the smallest isochronous IN alt setting whose packet size covers the
  committed payload size;
- submit a ring of 12 isochronous URBs × 32 packets and feed completed packet
  payloads into the UVC payload reassembler;
- decode completed MJPEG frames to ARGB and publish into the shared canvas.

A small V4L2 backend (`v4l2_capture.c`) is included for images where `uvcvideo`
is built in or loaded (the third-party G3 device reference reports `uvcvideo`
on G3). `--source v4l2 --device /dev/video0` selects it.

## 3. Display integration

The display on both target families is the same shape:

- 1920×1080 `DUSS_PIXFMT_ARGB8_I32` on the GRAP0 plane (`plane_id=5`), composed
  by the LCDC; G2 additionally has a VIDEO0 plane (`plane_id=4`).
- The proven OpenDJI overlay technique is: `LD_PRELOAD` (or the odji loader) a
  library into `dji_glasses`, find exact `1920*1080*4 = 8,294,400` byte rw
  dmabuf mappings via `/proc/self/maps`, write pixels into them, and call the
  real `duss_hal_display_push_frame` (or the display-hook repush helper) so the
  change is presented.

`mod_gogglecam.so` implements that pattern self-contained:

- interposes `duss_hal_display_push_frame`; on every stock/analog push, if the
  overlay is active, it composites the latest camera snapshot into the mapped
  surfaces **before** forwarding the push. It never suppresses a frame.
- a 12 ms worker reloads `gogglecam.conf` (4 Hz), rescans surfaces (1 Hz),
  reads the canvas, and requests a repush only when the camera frame changed
  and the stock UI has been idle for ≥ 18 ms.
- before the first paint it backs up the outer PiP rectangle per surface; when
  disabled or on geometry change it restores those pixels exactly. This leaves
  no permanent pixels in the stock framebuffer if the UI is static.
- exports `odji_mod_entry()` compatible with the OpenDJI odji loader, plus an
  optional `GOGGLECAM_AUTOSTART=1` constructor for a direct preload.

## 4. Shared canvas

`cam-canvas.shm` is a fixed-layout `gc_canvas_shm_t` (see
`src/canvas/canvas_shm.h`): a small header plus two max-1280×720 ARGB buffers.
The writer fills the inactive buffer, publishes the frame metadata, flips the
active index and bumps a sequence word. `seq` is odd while the writer is
copying and even when stable, so a reader copying a buffer retries on sequence
change. Readers check the file magic/version and validate dimensions against
the fixed maximums; the file size itself is checked at open.

Only the daemon writes the shm file; the mod opens it read-only. The daemon is
restart-safe: it truncates/reopens the same path; the mod reopens the file if
`gc_canvas_read` fails (e.g. file replaced) and keeps rendering the last good
frame otherwise.

## 5. N3 vs G2

| Item | N3 (`ZV300`) | G2 (`ZV900`) |
|---|---|---|
| SoC / OS | E3T aarch64, Android 9, Linux 5.4.123-rt59 | E3T aarch64, Android 9, Linux 4.9.130-rt125 |
| Display | 1920×1080 ARGB8 GRAP0 | 1920×1080 ARGB8 GRAP0 + VIDEO0 |
| Display mods already live | `display-hook`, `overlay-panel`, `sdr-view`, `analog-menu` (OpenDJI) | `display-hook`, `sdr-view`, `video0` (OpenDJI) |
| Root paths | `dji_blackbox` 19/31 on 0900; `sys_perf` hooks; later fw may differ | SSID shell injection on V01.05 creates `/data/enable_uvc`; persistent root ADB |
| USB-C | Dual-role; `otg_state` sysfs node; host role unverified direct on N3 | Dual-role; host role unverified direct on G2 |
| Stock libjpeg | `/system/lib64/libjpeg.so`, 6b ABI (62, 632-byte struct) | same |
| uvcvideo module | not in module list; probe must check built-in | not in module list; probe must check built-in |

G2-specific display notes from OpenDJI research: G2 has a second graphics
plane and different pixel-format IDs, but the shared GRAP0/dmabuf path works
there too; the mod only writes exact 1920×1080 dmabuf surfaces and does not
depend on G2's VIDEO0. If a future version wants to keep stock OSD on GRAP0
while replacing video only, the G2 VIDEO0 plane path can be added behind a
capability check.

## 6. Latency budget (design target, not yet measured)

| Stage | Estimate |
|---|---|
| C920 capture + USB isoc batching (12 URBs × 32 packets ≈ 48 ms ring, but frames are reassembled as soon as the last packet arrives; typical frame transit 1–2 ms + UVC buffering) | ~2–5 ms |
| 640×480 MJPEG decode on A55 (libjpeg-turbo NEON, estimate) | ~5–15 ms |
| Shared memory publish/read | < 1 ms |
| PiP composite (480×360 nearest, 2–4 surfaces) | ~1–2 ms |
| Display scanout (60 Hz) | ≤ 16.7 ms |
| **Expected glass-to-lens** | **~25–50 ms** (measure with a millisecond clock on the bench) |

Capture requests 640×480 @ 30 fps MJPEG by default specifically to keep USB
bandwidth (~2–8 Mbit/s typical) and decode cost low while PiP is small.

## 7. Failure and recovery model

- All on-device writes live under the state directory
  (`/data/local/tmp/gogglecam/` on N3/G3 when writable, `/data/local/gogglecam/`
  when it is denied, `/data/gogglecam/` on G2; never `/system`; no partition
  writes).
- Capture stops cleanly on `SIGTERM`/`SIGINT`, `capture-off` flag, duration, or
  USB disconnect.
- The mod only writes exact-size 1920×1080 mappings and checks `mincore()` before
  touching them; it restores backups when disabled or on geometry change.
- If `dji_glasses` crashes, the loader's crash guard (when used through
  OpenDJI) disables mods; a direct preload can be removed by editing the
  preload/launcher and power-cycling. Removing `pip-on` returns the stock
  pixels on the next worker tick (if the process is alive).
