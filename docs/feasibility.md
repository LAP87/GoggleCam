# Feasibility & open questions

**Bottom line:** the software architecture is feasible and now implemented end
to end on the host; the remaining risk is hardware bring-up on the goggles' USB‑C
port (host role, VBUS, usbfs permissions). The bench probe and the steps below
are designed to settle those questions quickly, before any UI mod is loaded.

## 1. What is already evidenced

| Point | Evidence | Confidence |
|---|---|---|
| Both target goggles run E3T aarch64 Android 9 | N3: `e3t_zv300`, Linux `5.4.123-rt59`; G2: `e3t_zv900`, Linux `4.9.130-rt125` | ✅ live/OpenDJI recon |
| Display is 1920×1080 ARGB8 on GRAP0; OpenDJI overlay technique is live on both | N3: `overlay-panel`, `sdr-view`; G2: `display-hook`, `sdr-view`, `video0` | ✅ live (OpenDJI) |
| A C920-class UVC camera can be driven without `uvcvideo.ko` via usbfs | Standard Linux `usbdevice_fs` UAPI, used by OpenDJI's own usbfs tools; implemented in `src/uvc/uvc_capture.c` | ✅ host build + protocol tests; ⚠️ not yet on goggles |
| Stock N3/G2 images ship `libjpeg.so` with IJG 6b ABI (version 62, struct 632 B) | Extracted `/system/lib64/libjpeg.so`; `jpeg_CreateDecompress` checks `0x3e`/`0x278`; see findings | ✅ static, both images |
| Stock N3/G2 module lists have **no** `uvcvideo.ko` | `gspca_main.ko` and `snd-usb-audio.ko` are present; no UVC module; check whether built-in with probe | ⚠️ module list only; kernel built-in unknown |
| N3/G2 have dual-role USB-C and OTG host mode is plausible | N3 `otg_state` sysfs path, `/data/usb_debug` role-flip marker in `dji_sys`; G3 third-party dongle host evidence; G2 USB-C role notes in OpenDJI display docs | ⚠️ host role on N3/G2 direct still unverified |
| C920 supports MJPEG 640×480/720p/1080p and H.264 over USB 2.0 | Public Logitech/C920 spec; Linux `uvcvideo` handles 046d:082d family | ✅ public |
| Root access is available on target units | N3 0900: `dji_blackbox` 19/31 or `sys_perf`; G2 V01.05: SSID injection → `/data/enable_uvc` persistent root ADB | ✅ OpenDJI live; newer fw varies |

## 2. What is NOT yet verified (the bench checklist)

1. **USB-C host role on N3 and G2.**
   - Does attaching a USB-C OTG adapter / powered hub make the goggles enumerate
     the C920 in `/sys/bus/usb/devices`?
   - If not, which control flips the role? Candidates: `/data/usb_debug` marker
     (`dji_sys` path documented in OpenDJI `findings/root-and-security/ap-entry-surfaces.md`),
     `/sys/class/typec_usb_0/typec_usb/otg_state` values, TCPM/Type-C role.
   - **Do not change these blind.** Record the probe output before/after.
2. **VBUS sourcing.** Can the goggles power a C920 directly? A C920 can draw
   hundreds of mA and USB 2.0 high-speed isochronous needs stable 5 V. Until
   measured, use a **powered hub** (external 5 V). Watch for brownouts/reboots.
3. **usbfs permission / SELinux.** Can the daemon open `/dev/bus/usb/BBB/DDD`
   from the available root/`dji_services` context and issue `USBDEVFS_*` ioctls
   (claim, control, submiturb)? Probe lists `/dev/bus/usb` and contexts; run the
   daemon under the same context that will be used in production.
4. **UVC probe/commit on the actual C920.** Our implementation follows the UVC
   1.1 34-byte probe struct (falls back to `GET_LEN`; accepts 26–64 bytes) and
   chooses the smallest fitting isochronous alt setting. First real test should
   be on a Linux PC with the C920 attached (`gogglecam_capture --source usbfs`),
   where `dmesg` / `lsusb -v` can corroborate descriptors, before testing on
   the goggles.
5. **libjpeg 6b `dlopen`.** Verified on physical G2 and G3 with a file-source
   fixture after fixing the AOSP `jpeg_source_mgr` layout (callbacks at
   0x20/0x40): both decode 3×320×240 with `frames=3 drops=0` and publish a
   readable canvas. Still to verify with a real UVC camera stream.

   **Live G2/G3/N3 probe results (2026-12-23):** all three have `uvcvideo`
   built into the kernel (`/sys/module/uvcvideo`), no `uvcvideo.ko` file;
   G2's `/dev/video0` is the `dwc3-gadget` node, not a capture device; G3/N3
   `/dev/video1..20` are internal E3T camera nodes. G2/G3 were
   runtime-permissive on the later re-check (`getenforce` Permissive,
   `/sys/fs/selinux/enforce=0`) even though cmdline says `enforcing`; an
   earlier G2 diagnostic-boot window looked enforcing and blocked
   `/data/local/tmp` (hence the `/data/gogglecam` fallback). N3 (`fw 0900`,
   `29024`) was rooted via the OpenDJI MI4 blackbox RCE; SELinux denies
   `getenforce`/`setenforce` and `/dev` directory listing, but
   `/data/local/tmp` and exact device-node paths work. All three decoded a
   640×480 file fixture: G2 ~24 fps wall (~41 ms/frame), N3 ~39 fps wall
   (1.54 s for 60 frames), both with `drops=0`. No C920 was attached to a
   goggle; USB host role/VBUS and live UVC capture remain open.
6. **Mod interposition order in `dji_glasses`.** `mod_gogglecam.so` must be in
   the preload set before `libduml_hal`/display calls, like OpenDJI
   `display-hook`. If OpenDJI `sdr-view` / `analog-menu` also composite into
   GRAP0, verify whether their `pre_push` paint hides the PiP on analog frames;
   the current mod interposes the push itself, which works for stock pushes but
   may need a chained pre-push hook for the analog fullscreen path.
7. **Idle/power behavior.** On N3, `dji_sys` suspends USB after idle and powers
   off after ~60 min unless markers are armed (OpenDJI `keep_awake.sh` /
   `/data/sysmode/ac103_disable_shutdown`). In host mode, check whether the
   same idle path kills the port or stops the process.
8. **CPU / thermals / latency.** Estimate 25–50 ms glass-to-lens at 30 fps; measure
   with a millisecond display in front of the camera. Check if 30 fps decode on
   one A55 core affects the flight UI/analog mods.

## 3. Routes and fallbacks

### Route A — direct UVC on the goggles (this repo's goal)
Goggles USB-C host → powered hub → C920 → usbfs MJPEG → shm → overlay mod.
Pros: no PC/phone in the loop, lowest latency, works with stock flight UI or
analog view. Cons: host-mode/VBUS unknowns; ADB is gone while hosting (prepare
everything before switching role).

### Route B — host relay (fallback if Route A stalls)
Put the C920 on a phone/PC and feed the goggles through an existing display
path:

- **G2 stock Virtual Flight**: host captures the C920, encodes H.264 1920×1080
  (0 B-frames, ≤56 KB/frame, BT.709), sends over USB; community bridges report
  ~10–12 ms monitor-to-lens. No root on G2 needed, but the video is full-screen
  (PiP would need host-side composition of flight feed + camera, which requires
  a flight-video source).
- **N3 PC Display**: `OMX.dji.video_decoder.avc.vc8000d → extra_blending` over
  TCP 5572 (OpenDJI `pc-display`, or `OpenN3Display` with its newer VIDEO0
  receiver). Requires root/mod and a host; again full-screen unless composed
  host-side.
- **G3** (not a target yet): tinkerglass PC Display/Wi-Fi share are options.

### Route C — PiP on the goggles with a host-composed frame
If host-relay is used, the host can composite flight + webcam and send one
frame; GoggleCam's PiP compositor could instead run host-side. Keep as a later
fallback; the direct route keeps the "strap a C920 onto N3" spirit.

## 4. Decision gates

| Gate | Pass criterion | If it fails |
|---|---|---|
| G1 host role enumerates C920 | `idVendor=046d idProduct=082d` appears under `/sys/bus/usb/devices`, `/dev/bus/usb/BBB/DDD` opens | investigate role trigger / use self-powered OTG hub / fallback Route B |
| G2 UVC open + stream | daemon prints negotiated format/alt, `frames` increases, shm frame_id increases | test on PC first to separate code vs host-mode/VBUS issue |
| G3 decode + canvas | `check_canvas`/capture status shows 640×480 ARGB, non-black | verify libjpeg 6b ABI / fallback to bundled tiny decoder |
| G4 overlay visible | PiP appears over stock UI; `pip-off` restores exact stock pixels; no `dji_glasses` crash | adjust preload order, check maps/plane, add OpenDJI hook chain |
| G5 coexist with analog/flight | PiP remains while analog/fullscreen mod updates; latency/CPU acceptable | chain pre-push hooks; drop to 15 fps / 320×240 |

## 5. Legal / safety scope

Owned hardware, interoperability/repair and bench experimentation only. No DJI
firmware binaries, keys, or flight logs are included. Rooting/modding can void
warranty and risks bricking; do not update firmware on a rooted unit without a
recovery plan. **Never use a modded display as the sole means of see-and-avoid
during flight.**
