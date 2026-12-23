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
- Device libjpeg: Android/AOSP `jpeg_source_mgr` extended layout support with
  compile-time offset asserts (found via live decode test on a connected G3;
  see findings).
- Docs: architecture, feasibility/bench checklist, hardware, protocol,
  install, roadmap; static recon findings note.
