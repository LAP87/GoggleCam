# Security, scope & responsible use

GoggleCam is **hobby/bench research software for personally owned hardware**.
It is not affiliated with or endorsed by DJI.

## Scope

- Use only on devices you own or are explicitly authorized to test.
- No DJI firmware binaries, keys, calibration data, or flight logs are included
  or redistributed in this repository.
- The code does not write `/system`, boot, radio, or calibration partitions.
  On-device writes are under the state directory (`/data/local/tmp/gogglecam/`
  when writable, `/data/local/gogglecam/`, or `/data/gogglecam/` on G2) and the
  UI process's own framebuffer mappings; no persistent USB-role setting is
  written by GoggleCam itself.

## Risks

- Rooting/modding goggles can void warranty and carries a brick risk. Follow
  the OpenDJI backup/safe-restore guidance for your unit before experimenting.
- Switching the USB-C port to host mode can drop the ADB/gadget connection;
  keep physical access to power-cycle the device. Do not rely on ADB being
  available while hosting.
- An overlay mod runs inside `dji_glasses`; a bug can crash or freeze the UI.
  Use the odji loader crash guard or a tested relaunch path, and start with
  `pip=0` / no `pip-on` flag.
- Powered hubs/cables: verify 5 V polarity and current limits; do not
  back-feed power into ports not designed for it.
- Do not fly relying on this display as the sole means of see-and-avoid. Keep
  visual observers and follow local regulations.

## Privacy

A forward-facing webcam on goggles records/display what is in front of the
wearer. Respect bystanders' privacy; do not record or stream people without
consent. The C920's microphone is not captured by this version.

## Reporting

Please report security/reliability issues privately to the maintainers or via a
GitHub security advisory rather than a public issue with exploit details.
