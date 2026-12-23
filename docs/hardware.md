# Hardware: strapping a C920 to Goggles N3 / Goggles 2

## Bill of materials

| Item | Notes |
|---|---|
| DJI Goggles N3 (`ZV300`) or Goggles 2 (`ZV900`, model RCDS18) | Owned unit; root/ADB access for mods as documented by OpenDJI |
| Logitech C920 / C920 HD Pro | USB IDs `046d:082d`, `046d:0892`, `046d:08e5`, `046d:085c` supported by default; any UVC MJPEG camera can be tried with `--any-uvc` or `--vid/--pid` |
| Powered USB-C hub or USB-C OTG adapter + powered USB 2.0 hub | Must source stable 5 V to the camera; external power bank/USB supply. Prefer a hub with a USB-C upstream data port and USB-A downstream ports |
| Short USB-C→hub and USB-A→C920 cables | Keep the run short and strain-relieved; C920 cable is captive |
| Mount | 3D-printed bracket, Velcro, or elastic strap on top/front of the goggles; keep off vents, buttons, antennas and the battery/charging port if separate |
| Optional: USB power meter / Type-C breakout | Measure VBUS and current during host-mode experiments |
| Optional: second C920 on a PC | Validate usbfs capture code before debugging the goggles |

C920 weight is about 160 g with the clip; balance it over the head strap so the
front-heavy goggles do not slide down. Point the lens forward for a spotter /
forward view; point it backward for a passenger/observer view. The C920's
microphone is not used in this version (USB audio capture is out of scope).

## USB roles, power and the ADB catch

Both N3 and G2 have a **single dual-role USB-C port**. In normal PC mode the
goggles are a USB **device** (RNDIS + mass storage + DUML, rooted ADB
composition). To talk to a C920 the goggles must be USB **host**:

- A plain C-to-C cable between a PC and the goggles lets the goggles take the
  device role (documented in OpenDJI `findings/digital-video/display-path.md`
  and community Virtual Flight guides). For host mode use an OTG adapter/hub
  that presents the host role, and verify the role in sysfs.
- **Host mode drops the gadget/ADB** on the same port. Plan for this: push both
  binaries and config, arm the mod, and start the capture daemon with
  `--wait-device 300` **before** switching role. The daemon waits for the camera
  and starts publishing as soon as it enumerates; the UI mod picks it up.
- **VBUS is unverified on N3/G2.** Third-party G3 setups hang dongles off the
  USB-C OTG port; OpenDJI's VBUS analysis showed the `vbus5v0_typec` regulator
  can stay off when the TCPM is bypassed. A self-powered hub avoids relying on
  the goggles' 5 V rail and prevents C920 current draw from causing brownouts.
- Use OpenDJI's `keep_awake.sh` / `/data/sysmode/ac103_disable_shutdown` if you
  are bench-testing for long periods; the stock idle path can suspend USB or
  power off the goggles.

### Practical bench wiring

```text
  [external 5 V / power bank] ──► [powered USB hub]
                                     ├─ upstream USB-C ──► goggles USB-C (host data role)
                                     └─ USB-A ───────────► Logitech C920
```

If your hub back-feeds power into the goggles that is fine only if it matches
the goggles' charging input expectations; check polarity/standard USB-C PD
behavior. A USB-C OTG adapter with a separate power input + a powered hub is
the most controlled arrangement.

## Mechanical notes

- Route the C920 cable backward along the strap and strain-relieve it at the
  goggles; a USB-A plug pointing sideways can catch on clothing.
- Do not cover the goggles' forward cameras/sensors (if present on your model)
  or vent holes.
- The display is 1920×1080; a 4:3 C920 image at 640×480 scales to e.g. 480×360
  for PiP or 1440×1080 letterboxed for full-screen (`mode=full`).
- Check balance and heat after 10–15 minutes of bench operation.

## Electrical / safety

- Powered hub only for first tests; never feed 5 V into a data-only port.
- If the goggles reset or the camera drops when plugged directly into the
  goggles, that is the expected VBUS/current limitation — switch to a powered
  hub and record the behavior in an issue.
- Never fly relying on this display as your only see-and-avoid.
