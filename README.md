# GoggleCam

**Strap a Logitech C920 (or any UVC webcam) onto DJI Goggles N3 / Goggles 2 and use it as a live view — optionally as a picture‑in‑picture over the flight view so you can be pilot and spotter/observer at the same time.**

> **Status: live N3 capture working (2026‑12‑24).** On N3 (`ZV300`, fw `1300`/build `38448`) a real Logitech C920 enumerated in OTG host mode and the aarch64/bionic daemon captured **301 frames, 0 drops, 640×480 MJPEG** via usbfs, decoded with stock `libjpeg.so`, and published a readable ARGB canvas (`center=0xff94698e`). The overlay mod inside `dji_glasses` and direct capture on G2 remain untested on hardware. **Constant 30 fps on C920:** the camera's UVC `CT_AE_PRIORITY_CONTROL` (V4L2 `exposure_dynamic_framerate`, default 1) lets low-light auto-exposure drop to 15–20 fps; the daemon now sets it to 0 by default (plus optional manual AE/exposure/gain) and holds 30.00 fps in low light on PC validation. See [findings](findings/2026-12-23-recon.md) §12 and the bench steps in [docs/install.md](docs/install.md). Owned hardware only; see [SECURITY.md](SECURITY.md).

---

## What it does

```text
Logitech C920 (UVC, MJPEG)
        │ USB-C OTG host (powered hub recommended)
        ▼
gogglecam_capture  (on goggles, aarch64/bionic)
  usbfs UVC isochronous capture ──► MJPEG frame assembly
  ──► stock libjpeg.so decode ──► ARGB8888
  ──► <state-dir>/cam-canvas.shm (double-buffered, lock-free)
        │
        ▼
mod_gogglecam.so  (in dji_glasses)
  interposes duss_hal_display_push_frame
  composites PiP / full-screen into the 1920×1080 ARGB GRAP0 dmabuf
  repushes when the stock UI is idle; restores stock pixels when disabled
```

- **PiP mode** (`mode=pip`): small webcam window in any corner (or centre) on top of whatever the goggles are showing — stock UI, analog view, etc. — while retaining the flight view.
- **Full mode** (`mode=full`): full-screen webcam view (letterboxed), for use as a stand-alone live view/passthrough.
- **Runtime toggle**: `pip-on` / `pip-off` in the state dir (`/data/local/tmp/gogglecam` on N3/G3 when writable, `/data/local/gogglecam` when `/data/local/tmp` is denied to root, `/data/gogglecam` on G2; `GOGGLECAM_DIR` overrides); no UI restart needed.
- **Screenshot and recording controls:** `gogglecam_capture --control-dir DIR --out-dir DIR` watches `shot.req` and `record` flags and writes raw camera JPEGs (`shot-*.jpg`) and MJPEG AVI files (`rec-*.avi`) to `OUT`; the separate `tinkerglass-mod-gogglecam` mod exposes these as on-goggles Screenshot and Record buttons and a PiP overlay.
- **No DJI firmware or vendor binaries in this repo.** Capture uses usbfs directly, so it does not rely on a kernel `uvcvideo` module (stock N3/G2 module lists do not ship `uvcvideo.ko`; a connected G3 live probe confirmed the driver can still be built into the kernel — the probe checks both; see [findings](findings/2026-12-23-recon.md)).

## Hardware in one paragraph

A **Logitech C920 / C920 HD Pro** (`046d:082d`, also `0892`/`08e5`/`085c`) in MJPEG mode, 640×480 @ 30 fps by default (1280×720/1920×1080 are in the descriptor selector too). Plug it into the goggles' USB‑C port through a **powered USB‑C hub / OTG adapter with external 5 V**, because the goggles' VBUS sourcing is unverified and host mode drops ADB. Full BOM, wiring and mount notes: [docs/hardware.md](docs/hardware.md).

## Quick start (host, no goggles)

Requires a C compiler, `make`, and libjpeg headers (`libjpeg-dev` / `libjpeg-turbo-devel`).

```sh
make test          # UVC protocol, canvas, PiP compositor, MJPEG decode, mod core, pipeline
make host          # build/gogglecam_capture_host (host/Linux, file/V4L2/usbfs sources)
./device/build.sh  # aarch64/bionic gogglecam_capture (NDK or opendji-mods-builder image)
./src/mod/build.sh # aarch64/bionic mod_gogglecam.so
```

`make test` currently prints:

```text
test_uvc_proto: OK (70 checks)
test_canvas: OK (19825 checks)
test_pip: OK (40 checks)
test_mjpeg: OK (18 checks)
test_mod_core: OK (22 checks)
test_pipeline: OK
test_mod_integration: OK (44 checks)
```

`test_mod_integration` loads the real mod shared object with a fake display HAL
preloaded, feeds a shm camera frame, verifies the PiP + border appear in a fake
1920×1080 `dmabuf` mapping, then flips `pip-off` and verifies the stock pixels
are restored exactly.

## Device path (summary)

1. **Recon first** — run the read-only probe on your rooted N3/G2:
   `./tools/probe_adb.sh` (or push/execute `tools/probe.sh` manually). See [docs/install.md](docs/install.md).
2. **Build & push** — `./device/build.sh && ./src/mod/build.sh && ./tools/deploy.sh`.
3. **USB host role** — on N3 the Type‑C port is dual‑role; plugging a USB-C OTG hub with the C920 makes N3 auto-negotiate host (`otg_state=9`, ADB drops), and unplugging the hub / replugging the PC cable returns it to device/ADB without a power cycle (verified live). Keep the recommended external power source; use `capture-off`/`pip-on`/`pip-off` files or buttons to control it; details and recovery in [docs/install.md](docs/install.md).
4. **Start capture and overlay** — start the daemon in the background, then load `mod_gogglecam.so` into `dji_glasses` via your existing OpenDJI loader/preload setup (interposing preload, same pattern as OpenDJI `display-hook`), or direct preload with `GOGGLECAM_AUTOSTART=1`.

> Nothing here is flight-critical. Test on the bench and never rely on a modded display as your only see-and-avoid.

## Repository layout

| Path | Purpose |
|---|---|
| [`src/uvc/`](src/uvc/) | Pure UVC descriptor parser + probe/payload reassembler, usbfs isochronous capture, optional V4L2 backend |
| [`src/decode/`](src/decode/) | MJPEG → ARGB8888 decoder (host libjpeg, device `dlopen(libjpeg.so)` with vendored IJG 6b headers) |
| [`src/canvas/`](src/canvas/) | Lock-free double-buffered shared-memory canvas (daemon ↔ mod) |
| [`src/compositor/`](src/compositor/) | PiP/full-screen ARGB scaler + border/alpha compositor |
| [`src/mod/`](src/mod/) | `duss_hal_display_push_frame` interposer + config/maps parser; OpenDJI `odji_mod_entry` compatible |
| [`device/`](device/) | `gogglecam_capture` daemon (usbfs / V4L2 / file input) |
| [`tools/`](tools/) | Read-only probe scripts, deploy helper, example config |
| [`tests/`](tests/) | Host unit + end-to-end tests |
| [`docs/`](docs/) | Architecture, feasibility, hardware, protocol, install, roadmap |
| [`findings/`](findings/) | Static recon evidence notes (N3/G2 images, libjpeg ABI, UVC module gap) |
| [`third_party/libjpeg6b/`](third_party/libjpeg6b/) | IJG libjpeg 6b public headers (license in `README.ijg`) matching stock `/system/lib64/libjpeg.so` ABI |

## Documentation

- [docs/architecture.md](docs/architecture.md) — pipeline, data flow, latency budget, N3 vs G2 notes
- [docs/feasibility.md](docs/feasibility.md) — what is proven, what is assumed, what the probe must answer
- [docs/hardware.md](docs/hardware.md) — BOM, USB role/VBUS, mount and power notes
- [docs/protocol.md](docs/protocol.md) — UVC capture, MJPEG framing, shm ABI, config keys
- [docs/install.md](docs/install.md) — bench deployment, toggles, recovery, mod loading
- [docs/roadmap.md](docs/roadmap.md) — milestones and open experiments
- [findings/2026-12-23-recon.md](findings/2026-12-23-recon.md) — static recon behind the design choices

## Credits & license

MIT — see [LICENSE](LICENSE). GoggleCam is independent work by the OpenDJI community; it builds on the public OpenDJI research/display-hook patterns and USB Video Class public specifications. "DJI", "Goggles N3" and "Goggles 2" are trademarks of DJI; this project is not affiliated with or endorsed by DJI.
