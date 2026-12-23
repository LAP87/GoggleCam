# Changelog

## 0.1.0 — 2026-12-23 (day-0 prototype)

- Initial GoggleCam repo: C920/UVC webcam live view + PiP for DJI Goggles N3
  and Goggles 2.
- UVC descriptor parser, probe/commit/alt-selection helpers, isochronous
  payload reassembler with host tests.
- usbfs UVC isochronous capture backend (+ optional V4L2 backend and file
  source for host tests).
- MJPEG→ARGB decoder using stock libjpeg 6b ABI via `dlopen`; vendored IJG 6b
  headers; host tests with system libjpeg.
- Lock-free double-buffered shared canvas (`cam-canvas.shm`).
- PiP/full-screen ARGB compositor with corners, border, alpha, letterbox.
- `mod_gogglecam.so`: `duss_hal_display_push_frame` interposer, dmabuf surface
  scan, backup/restore, idle repush, config + runtime flags, `odji_mod_entry`
  compatibility; host integration test uses a fake display HAL + fake dmabuf
  mapping to verify draw and exact restore.
- `gogglecam_capture` daemon for aarch64/bionic with `--wait-device`.
- Read-only `tools/probe.sh` / `probe_adb.sh` (multi-device via
  `ANDROID_SERIAL`, checks `/sys/module/uvcvideo` + V4L2 node names), deploy
  helper, example config.
- Real Logitech C920 PC validation: descriptor parser matched all 17 MJPEG
  frames/8 isoc alt settings; V4L2 MJPEG capture ran 30/30 and 90/90 frames at
  640×480 through decode + shm (`check_canvas` OK). usbfs on PC still needs a
  root/udev node (or goggles host-mode test).
- Device libjpeg: Android/AOSP `jpeg_source_mgr` extended layout support with
  compile-time offset asserts (found via live decode test on a connected G3;
  see findings). Verified on physical G2 and G3: 3×320×240 fixture decodes
  with `frames=3 drops=0` and `check_canvas` passes; 60×640×480 on G2 runs
  ~24 fps wall (~41 ms/frame).
- N3 live bring-up: fw 0900/29024 rooted via OpenDJI MI4 blackbox RCE +
  `boot-adb.sh`; probe confirms built-in `uvcvideo`, 1920×1080 GRAP0 display,
  SELinux restrictions (exact device nodes still openable), and physical
  fixture decode 60×640×480 in 1.54 s (~39 fps) with `drops=0`; deploy to
  `/data/local/tmp/gogglecam` verified.
- G2 storage support: `gc_mod_state_dir()` defaults to `/data/gogglecam` on
  `e3t_zv900` (fallback for the initial enforcing-looking diagnostic boot;
  later re-check showed G2 runtime-permissive with `/data/local/tmp` working),
  deploy/probe scripts choose path per product and accept `ADB_TRANSPORT`;
  live G2 probe shows built-in `uvcvideo` 1.1.1 and confirms `/dev/video0` is
  `dwc3-gadget` (not a capture camera).
- Docs: architecture, feasibility/bench checklist, hardware, protocol,
  install, roadmap; static recon findings note.
