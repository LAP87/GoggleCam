# Protocol & interfaces

## 1. UVC over usbfs

`src/uvc/uvc_capture.c` implements just enough of UVC 1.1 for MJPEG capture:

1. **Enumerate** `/sys/bus/usb/devices` for `046d:082d` (etc.) or, with
   `--any-uvc`, a USB interface with class `0e` (Video). Opens
   `/dev/bus/usb/BBB/DDD` R/W.
2. **Read descriptors** with `USBDEVFS_CONTROL` `GET_DESCRIPTOR(device)` and
   `GET_DESCRIPTOR(config)`. `uvc_proto.c` parses:
   - VC interface and VC header (`baInterfaceNr` → VS interface);
   - VS interface alt settings + isochronous IN endpoints:
     effective bytes/microframe = `(wMaxPacketSize & 0x7ff) *
     (1 + ((wMaxPacketSize >> 11) & 3))`;
   - VS MJPEG format descriptors (`bFormatIndex`);
   - VS MJPEG frame descriptors (`bFrameIndex`, `wWidth`, `wHeight`,
     `dwMaxVideoFrameBufferSize`, discrete or continuous frame intervals).
3. **Selection** (`gc_uvc_select_format`): exact/nearest resolution and the
   frame interval closest to `10,000,000 / fps` (100 ns units, e.g. 333333 for
   30 fps). Default request: 640×480 @ 30 fps MJPEG.
4. **Claim** VC and VS interfaces (`USBDEVFS_CLAIMINTERFACE`, fallback
   `USBDEVFS_DISCONNECT_CLAIM` if a kernel driver such as `uvcvideo` is bound).
5. **Probe / commit**: class control requests with `bmRequestType=0xA1`
   (GET) / `0x21` (SET), `wIndex = VS interface`, `wValue = control << 8`:
   - `GET_LEN` (0x85, control 0x0100) to discover struct length (default 34,
     UVC 1.1; accepts 26–64);
   - `GET_CUR` / `SET_CUR` `VS_PROBE_CONTROL` (0x01) with `bmHint=1`,
     `bFormatIndex`, `bFrameIndex`, `dwFrameInterval`;
   - `GET_CUR` probe, `SET_CUR` `VS_COMMIT_CONTROL` (0x02), then `GET_CUR`
     commit for `dwMaxVideoFrameSize` and `dwMaxPayloadTransferSize`.
   Struct layout (packed, 34 bytes for UVC 1.1) matches
   `struct uvc_streaming_control` in `<linux/usb/video.h>`.
6. **Alt setting**: choose the smallest isochronous IN alt whose effective
   packet size ≥ committed payload size (or the largest if none/unknown).
   Set via `USBDEVFS_SETINTERFACE` (fallback standard `SET_INTERFACE`).
7. **Stream**: 12 URBs × 32 isochronous packets (`USBDEVFS_URB_TYPE_ISO`,
   `USBDEVFS_URB_ISO_ASAP`, buffer per URB = `pkt_size * 32`). Reap with
   `USBDEVFS_REAPURBNDELAY` and resubmit; stop with `USBDEVFS_DISCARDURB`,
   drain, set alt 0, release interfaces.

### UVC payload reassembly

Each isochronous packet starts with a 2..N byte payload header:

- byte 0 `bHeaderLength`: total header length including these bytes (must be
  ≥2 and ≤ packet length);
- byte 1 `bmHeaderInfo`: bit0 `FID`, bit1 `EOF`, bit2 `PTS`, bit3 `SCR`,
  bit4 `RES`, bit5 `STI`, bit6 `ERR`, bit7 `EOH` (see `<linux/usb/video.h>`);
- optional PTS/SCR/etc bytes are skipped by advancing to `bHeaderLength`.

Reassembly rules (`gc_uvc_assembler_packet`):

- `FID` toggles once per frame. First packet sets `last_fid`. A later packet
  with a different `FID` finishes any open previous frame (even without `EOF`)
  and starts the next frame.
- Same `FID` with `EOF` finishes the current frame; subsequent same-`FID`
  packets after EOF are out-of-sync and dropped until the next toggle.
- `ERR` marks the frame bad and drops it; payload of an errored packet is not
  appended. An empty EOF after an error still counts the frame dropped.
- Header length invalid (0, 1, >packet) increments `bad_packets` and drops only
  that packet.
- Completed frames must start with JPEG SOI `FF D8`; if a camera omits the final
  EOI `FF D9` on the last iso packet, a synthetic EOI is appended when there is
  room. Oversized frames (>4 MiB default) are dropped.
- Frames are decoded to ARGB8888 and published into the shared canvas.

### Optional V4L2 backend

`src/uvc/v4l2_capture.c` implements `VIDIOC_QUERYCAP`, `S_FMT` (MJPEG/JPEG),
`REQBUFS`/`QUERYBUF`/`mmap` ×4, `QBUF`/`STREAMON`, poll + `DQBUF`, then
`STREAMOFF`/munmap. Use when `/dev/videoN` exists (kernel UVC built-in or a
loaded module).

## 2. MJPEG decode ABI

Host builds link the system libjpeg with its own headers. The device build
(`-DGC_JPEG_DLOPEN`) includes the vendored IJG 6b headers
(`JPEG_LIB_VERSION 62`) and resolves `jpeg_std_error`, `jpeg_CreateDecompress`,
`jpeg_destroy_decompress`, `jpeg_read_header`, `jpeg_start_decompress`,
`jpeg_read_scanlines`, `jpeg_finish_decompress` from `libjpeg.so` via
`dlopen`/`dlsym`. A compile-time `_Static_assert` checks
`sizeof(struct jpeg_decompress_struct) == 0x278`, matching the stock
N3/G2/G3 `libjpeg.so`. The stock **AOSP** `jpeg_source_mgr` is not the plain
IJG layout: Android adds `start_input_byte`, `current_offset` and
`seek_input_data` before the callback pointers (init_source at 0x20,
term_source at 0x40). Device builds therefore use a custom source manager
with those fields and `_Static_assert`s on every offset; host builds use the
system libjpeg layout. Errors longjmp back and clean up; the in-memory source
manager feeds a synthetic EOI at end-of-buffer. Output pixels are `0xAARRGGBB`
(opaque), optionally nearest-neighbour scaled to the configured canvas size.

## 3. Shared-memory canvas (`cam-canvas.shm`)

Fixed-size file mapped by both processes (`src/canvas/canvas_shm.h`):

```c
#define GC_CANVAS_MAGIC    0x47434d31u /* "GCM1" */
#define GC_CANVAS_VERSION  2u
#define GC_CANVAS_MAX_W    1280u
#define GC_CANVAS_MAX_H    720u

typedef struct {
    uint32_t width, height, stride, format; /* format = 1 (ARGB8888) */
    uint32_t frame_id;      /* producer monotonic 1,2,3... */
    uint32_t fps_x100;      /* fps * 100 */
    uint32_t flags;         /* bit 0 = valid frame */
    uint64_t timestamp_us;  /* CLOCK_MONOTONIC */
} gc_canvas_hdr_t;

typedef struct {
    uint32_t magic, version;
    volatile uint32_t seq;      /* odd while writer busy, even stable */
    volatile uint32_t active;   /* 0/1 index into pixels[] */
    uint32_t reserved;
    gc_canvas_hdr_t hdr;
    uint32_t pixels[2][1280*720]; /* double buffer, 0xAARRGGBB */
} gc_canvas_shm_t;
```

- Writer: `seq++` (odd), copy rows into `pixels[active ^ 1]`, fill `hdr`, flip
  `active`, `seq++` (even). Only one writer (the capture daemon).
- Reader: load `seq` (must be even), copy `hdr` and `width*height` pixels from
  `pixels[active]`, re-load `seq`; success iff unchanged and even. Retries
  `max_tries` (default 3). Validates magic/version/format/dimensions.
- File size must be ≥ `sizeof(gc_canvas_shm_t)` (~7.4 MiB). Default path:
  `<state-dir>/cam-canvas.shm`, where the state dir is
  `/data/local/tmp/gogglecam` on N3/G3 when accessible to the process,
  `/data/local/gogglecam` on N3 builds that deny `/data/local/tmp` to
  `su:s0` (live on build 38448), and `/data/gogglecam` on G2;
  `GOGGLECAM_DIR` overrides it.

## 4. Overlay mod config and flags

Config: `<state-dir>/gogglecam.conf` (reloaded every 250 ms):

| Key | Values | Default |
|---|---|---|
| `pip` / `enabled` | `1/0`, `on/off`, `true/false` | `0` (off) |
| `corner` | `top-right`, `top-left`, `bottom-right`, `bottom-left`, `center` (or enum 0..4) | `top-right` |
| `mode` | `pip`, `full` | `pip` |
| `margin` | pixels from screen edge; clamped | `24` |
| `width` / `width_px` | PIP content width; `0` = `1920/4 = 480` | `0` |
| `border` / `border_px` | 0..32 px | `3` |
| `border_color` | `0xAARRGGBB` (border drawn opaque) | `0xFF2FD3C8` |
| `bg_color` | fullscreen letterbox colour `0xAARRGGBB` | `0xFF000000` |
| `alpha` | 0..255 source opacity (blends over destination) | `255` |
| `shm` / `shm_path` | canvas path | `<state-dir>/cam-canvas.shm` |

Runtime flags (take precedence over config), all under `<state-dir>`:

- `pip-on` → enabled
- `pip-off` → disabled (wins over `pip-on`)
- `capture-off` → capture daemon stops its loop

Mod runtime behavior:

- Scans `/proc/self/maps` for exact `1920*1080*4 = 8,294,400`-byte rw mappings
  whose name contains `dmabuf`, `ion` or `gralloc` (max 4 surfaces). Rescans at
  1 Hz or whenever no surface is known; validates `mincore()` before drawing.
- Interposes `duss_hal_display_push_frame()`: saves args, draws the PiP into
  every active surface when enabled, then calls the real function. It never
  suppresses a frame.
- Before first draw, backs up the outer PiP rectangle (content + border) per
  surface; restores exact pixels on disable, config geometry change, or surface
  set change, then repushes once.
- Worker repush: when a new camera `frame_id` arrives and the stock UI has been
  idle ≥18 ms, calls the real push with the last frame to present an idle
  screen update. Calls `odji_health_signal()` if the odji loader is present.
- Logs state transitions to `<state-dir>/mod.log`.

## 5. Capture daemon CLI

```text
gogglecam_capture [--source usbfs|v4l2|file]
  [--device PATH] [--input PATH] [--vid HEX] [--pid HEX] [--any-uvc]
  [--width N] [--height N] [--fps N] [--shm PATH]
  [--dynamic-fps 0|1] [--ae-mode N] [--exposure N] [--powerline N] [--gain N]
  [--log PATH] [--status PATH]
  [--duration SEC] [--max-frames N] [--wait-device SEC] [--loop]
```

- `usbfs` (default): auto-find C920 family, or `--vid/--pid/--any-uvc`; with
  `--wait-device SEC` it retries every 500 ms until the camera appears (useful
  when starting before switching USB role).
- `v4l2`: `/dev/video0` or `--device`.
- `file`: length-prefixed frames `[u32le len][JPEG bytes]...`; a seekable file
  starting with `FF D8` is treated as one raw JPEG (`--loop` repeats). Used for
  host tests and demos.
- `--dynamic-fps 0|1` sets UVC `CT_AE_PRIORITY_CONTROL` (V4L2
  `exposure_dynamic_framerate`). Default is **0** (constant frame rate): the
  C920 otherwise lets low-light auto-exposure fall from 30 to 15–20 fps.
  `--ae-mode` uses UVC CT values (1 manual, 2 auto, 4 shutter, 8 aperture),
  `--exposure` is in UVC 100 µs units, `--powerline` is 0 off / 1 50 Hz /
  2 60 Hz, and `--gain` is the raw UVC gain. With `/dev/videoN` (V4L2) the
  same options map to the corresponding V4L2 controls.
- Status file (if `--status`): `source= frames= drops= bytes= width= height=
  fps= shm=` and log lines every 2 s.
