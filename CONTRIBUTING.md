# Contributing

Thanks for helping get a C920 onto DJI goggles!

## Ground rules

- MIT-compatible original code only. Do not copy AGPL/GPL/no-license code
  (tinkerglass, toolya, natartos, E420Z, etc.); ideas/facts may be reimplemented
  clean-room with attribution in docs/findings.
- No vendor binaries, firmware images, keys, or flight logs in commits.
- Keep host tests green (`make test`). Add tests for new protocol/parser/
  compositor logic; hardware-only paths should log enough for someone else to
  reproduce.
- Preserve the state-directory write scope (`/data/local/tmp/gogglecam/`,
  `/data/local/gogglecam/`, or `/data/gogglecam/` on G2); never write `/system`.

## Development

```sh
make test
make host
./device/build.sh   # needs NDK r27c on PATH or opendji-mods-builder Docker image
./src/mod/build.sh
```

If you run the bench procedure in [docs/install.md](docs/install.md), please
attach `gogglecam-probe.txt`, `capture.log`, `capture.status`, `mod.log`, and a
short note on firmware/unit to your PR/issue. Negative results (host mode not
enumerating, VBUS drop, etc.) are valuable — record them.

## Style

- C11, no C++ runtime, no dependencies beyond libc/libjpeg/libpthread on host.
- Keep pure logic in testable modules; isolate device/USB/DJI HAL calls.
- Small, focused commits with clear messages; update `CHANGELOG.md` and docs
  when behavior or config changes.
