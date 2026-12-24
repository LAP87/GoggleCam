# Changelog

- Low-light C920 fps drop fixed: set UVC `CT_AE_PRIORITY_CONTROL`
  (`--dynamic-fps 0`, now the default) so auto-exposure holds 30 fps; added
  `--ae-mode/--exposure/--powerline/--gain` (usbfs + V4L2) and wired the
  previously ignored `--fps` into UVC mode selection. Fixed the AVI
  `dwRate`/`dwScale` header so recordings report the real ~30 fps instead of
  0.03 fps.

## 0.3.0 — 2026-12-24 (screenshot & MJPEG AVI recording)

- **Capture controls in `gogglecam_capture`:** new `--control-dir` and
  `--out-dir` options. While the capture daemon runs it watches
  `<control-dir>/shot.req` (writes the current raw camera JPEG as
  `shot-YYYYmmdd-HHMMSS.jpg` and removes the request) and the
  `<control-dir>/record` flag (opens `rec-YYYYmmdd-HHMMSS.avi`, appends each
  camera JPEG as an MJPEG `00dc` frame, writes the `idx1` index and patches
  RIFF/AVI frame-rate headers on stop or exit). Status now also reports
  `shots`, `last_shot`, `rec`, `rec_frames` and `rec_file`.
- **New MIT AVI writer** in `src/capture/recorder.{c,h}` with host test
  `test_recorder`; verified with ffprobe/ffmpeg decoding a 5-frame fixture AVI.
- **Tinkerglass mod** (separate AGPL repository
  `tinkerglass-mod-gogglecam`) wraps this daemon: PiP overlay through
  `core.display`'s overlay card, a full-screen live view with Screenshot and
  Record/Stop buttons, and mod-page screenshot/record actions; tested on N3
  fw 01.00.1300 (build 38448).

## 0.2.0 — 2026-12-24 (N3 live C920 capture)

- **N3 (`e3t_zv300`, fw 1300 / build 38448) live direct C920 capture via usbfs:**
  OTG hub attach auto-negotiated host (`otg_state=9/host`, `as_dfp`); C920
  enumerated as `046d:082d` at `/dev/bus/usb/003/002`; daemon negotiated
  `fmt=3 frame=1 640x480 @30.00 fps MJPEG interval=333333 alt=4 ep=0x81
  maxpkt=640 payload=640 maxframe=614400`; captured **301 frames, 0 drops**,
  19,562,733 bytes, ~16.11 fps settled, 4660 URBs OK / 0 errors, 31,638
  isoc packets, `shm=1`; `check_canvas` read `frame_id=301 flags=1
  center=0xff94698e OK`. Unplugging the hub and replugging the PC cable
  returned ADB without a power cycle.
- **N3 fw 1000+ storage fallback:** build 38448 denies `/data/local/tmp` to
  `su:s0`; `gc_mod_state_dir()`, `tools/deploy.sh` and `tools/probe_adb.sh`
  now fall back to `/data/local/gogglecam` (`system_data_file`, accessible to
  both `su` and `dji_glasses`) unless `GOGGLECAM_DIR` is set.
- **Color fix (AOSP libjpeg 6b struct layout):** live frames showed a
  magenta/green cast because AOSP `jpeg_decompress_struct` has a 4-byte field
  between `src` and `image_width`; our vendored IJG 6b header put
  `out_color_space` at 0x40 instead of 0x44, overwriting `jpeg_color_space`
  and making libjpeg return raw YCbCr. Fixed the vendored layout and added
  AOSP offset `_Static_assert`s. Physical N3 color fixture now decodes exact
  RGB: red `(254,0,0)`, green `(0,255,1)`, blue `(0,0,254)`, white
  `(255,255,255)`. A repeat N3 live run captured 600 frames / 0 drops
  (~15.53 fps, 9661 URBs OK / 0 errors).
- Docs/findings updated with live N3 capture evidence, natural USB role
  sequence, and remaining open items (G2 direct capture; overlay mod inside
  `dji_glasses`).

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
