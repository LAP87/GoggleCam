# Roadmap

## M0 — Recon & host prototype (done, 2026-12-23)

- [x] Static recon of N3 `0900` / G2 `0112` images: no `uvcvideo.ko`,
      `libjpeg.so` 6b ABI, display GRAP0 1920×1080.
- [x] UVC descriptor parser + MJPEG payload reassembler with host tests.
- [x] usbfs isochronous capture backend + optional V4L2 backend.
- [x] MJPEG → ARGB decoder using stock libjpeg ABI (vendored 6b headers,
      `dlopen` on device) + host tests.
- [x] Double-buffered lock-free shm canvas + concurrency test.
- [x] PiP/full-screen compositor with corners, border, alpha, letterbox tests.
- [x] Overlay mod (OpenDJI-compatible + direct preload) cross-built.
- [x] Read-only probe script, deploy helper, docs.

## M1 — PC bring-up with a real C920

- [x] Real C920 (`046d:082d`) descriptors parsed by `gc_uvc_parse_config`
      (17 MJPEG frames, 8 isoc alts); 640×480@30 and 720p selection verified.
- [x] `gogglecam_capture --source v4l2` on Linux/PC with real C920: 30/90
      frames 640×480 MJPEG decoded + published, `check_canvas` OK.
- [ ] `gogglecam_capture --source usbfs` on Linux/PC with C920 (needs root or
      udev access to `/dev/bus/usb/...`); verify probe, commit, alt selection,
      640×480@30 MJPEG reassembly and decode. *(usbfs probe/commit/alt/assembly
      + decode are now verified on N3 itself — see M2.)*
- [ ] Check C920 quirk list: 1080p MJPEG frame sizes, `dwMaxPayloadTransferSize`
      vs alt table, UVC 1.0 vs 1.1 `GET_LEN`.
- [ ] Add a `--fourcc`/H.264 option? (only if MJPEG decode is too slow.)

## M2 — On-device direct UVC on N3 and G2

- [x] Run `tools/probe.sh` on N3 `0900`, G2 `19109`, G3 `38460`; record kernel
      UVC built-in, display, USB role state and SELinux behavior.
- [x] Root/ADB + physical aarch64 fixture decode on G2, G3 and N3
      (`frames=3/60 drops=0`, canvas readable; N3 ~39 fps vs G2 ~24 fps at
      640×480).
- [x] N3 host-role trigger documented live: natural OTG-hub attach negotiates
      `otg_state 3 → 9/host`; unplug hub + replug PC returns to `3/peripheral`
      and ADB. (G2 still open; VBUS current not measured — powered hub stays
      recommended.)
- [x] N3 live C920 capture through usbfs: `046d:082d /dev/bus/usb/003/002`,
      fmt 3 frame 1 640×480 @30 MJPEG alt 4, **301 frames / 0 drops**, ~16 fps
      settled, 4660 URBs OK / 0 errors, canvas readable (`center=0xff94698e`).
- [ ] Run the same daemon on G2 with the C920 attached via USB-C OTG hub.
- [ ] Measure glass-to-lens latency and CPU usage; tune defaults (resolution,
      fps, ring depth; 30 fps may need decimation on G2).

## M3 — Overlay on device

- [ ] Load `mod_gogglecam.so` into `dji_glasses` (odji loader or direct
      preload); verify PiP over stock UI and exact restore on `pip-off`.
- [ ] Verify no crash / flicker / display errors over 10+ min soak.
- [ ] Fix any interaction with OpenDJI `display-hook` / `sdr-view` pre-push
      callbacks (chained hook if necessary).

## M4 — Pilot + observer over flight/analog

- [ ] PiP over the N3 analog view (`sdr-view` / `analog-menu`) and G2 analog
      fullscreen; verify GRAP0 overlay ordering.
- [ ] In-goggles controls (existing buttons/key chords) for PiP on/off, corner,
      size; persist in `gogglecam.conf`.
- [ ] Optional: menu entry integration with OpenDJI `menu-inject`/`analog-menu`.

## M5 — Stretch

- [ ] UAC microphone capture (C920 mic) to the goggles' audio path? (research;
      likely separate and risky).
- [ ] UVC camera controls (brightness/contrast/autofocus) via class requests.
- [ ] G2 VIDEO0 plane mode to leave GRAP0 OSD untouched for full-screen.
- [ ] 3D-printable mount models and field notes.
- [ ] H.264 capture from C920 → hardware decoder path (lower CPU/higher res).
