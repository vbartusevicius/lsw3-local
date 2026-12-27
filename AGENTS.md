# lsw3-local

## Purpose
Local, cloud-free firmware for the Solarman LSW-3 stick logger: read the inverter over Modbus RTU, publish over MQTT,
work with Home Assistant. It is **OpenBeken plus a small LSW-3 board port**, not a fork that drifts away.

## The idea
- The logger is a sealed box. It must be possible to install through the **stock logger's own web page**, update over
  the web afterwards, and never need opening.
- The Hi-Flying bootloader stays in place. We replace only the app.
- OpenBeken does the general work (Wi-Fi, MQTT, web page, Home Assistant). We add only what this board needs, written so
  it can be offered upstream.
- Read-only towards the inverter for now. Battery control follows `docs/battery-control.md`: off by default, one place that
  writes, and only on change.

## OpenBeken must stay updatable
- `firmware/openbeken/upstream.env` pins one release. Nothing from upstream is copied into this repository.
- What we add are **new files**, which the build copies into OpenBeken: `firmware/openbeken/lsw3/` for this board,
  `firmware/openbeken/driver/` for the driver, `firmware/inverter/` for the inverter library. `lsw3/board.mk` picks the
  sources, start address and linker settings.
- Use existing extension points before touching upstream code:

  | Need | How |
  |---|---|
  | run before OpenBeken starts | `mbed_main()`, the SDK's own hook for board code |
  | feed the external watchdog | linker `--wrap` on `HAL_Run_WDT`, which OpenBeken calls every second, also in safe mode |
  | replace web updates | `board.mk` leaves out `hal_ota_rda5981.c` and builds `lsw3_ota.c` |
  | upload page at `/ota` | `OBK_OTA_EXTENSION`, OpenBeken's own switch for it |
  | keep other commands off the inverter line | linker `--wrap` on `HAL_UART_SendByte` |
  | inverter and MQTT features | an OpenBeken driver, `firmware/openbeken/driver/` |

- Six patches remain in `firmware/openbeken/patches/`, all general and meant for upstream: load a board file, another code
  offset in the SDK, the full MAC address in the device name, the Wi-Fi scan, the entry for our driver, and sending on the
  serial port, which used to hang. **No `#if LSW3` in upstream files.** A new patch needs a reason why no extension point
  works.
- Never edit `build/`. It is recreated by every build.
- To move to a new release: change the pin, run `build.sh baseline`, then `build.sh lsw3`, then the firmware tester. If a
  patch no longer applies, fix the patch. Do not add fuzz or skip it.
- If something is useful to other OpenBeken boards, send it upstream instead of growing the patches.

## What must be here

| Part | Where | Job |
|---|---|---|
| lsw3-local firmware tester | `firmware/tester/` | packs and checks update files; installs them with the logger's own bootloader in an emulator, including power cuts |
| OpenBeken build | `firmware/openbeken/` | reproducible Docker build: unmodified baseline and LSW-3 variant |
| Simulated inverter | `tools/fake_inverter.py` | stands in for the inverter; refuses writes |
| Flash backup | `tools/backup_flash.py` | read-only, verified |
| Flash restore | `tools/write_flash.py` | the only tool that writes flash; asks first, writes only what differs |
| Hardware and protocol facts | `docs/` | each marked measured, code or guess |
| Inverter library | `firmware/inverter/` | detects and reads inverters; see `docs/architecture.md` |
| OpenBeken driver | `firmware/openbeken/driver/` | connects the library to the serial port, web page and MQTT |
| Inverter tables | `tools/update_definitions.sh` | generates them from ha-solarman and compares the results |
| Stock firmware | `firmware/original/` | one file, the way back over the web; Solarman's, not MIT |
| User guide | `docs/user-guide.md` | keep it true: it is what an owner follows |

## Facts that brick loggers
1. **The SDK assumes 1 MB flash and masks addresses.** Until `rda5981_set_flash_size(0x200000)` has succeeded, a write to
   `0x18101000` lands on the bootloader. Only `lsw3_flash.c` may write above 1 MB.
2. **Upstream's own `.bin` and `_ota.img` files are wrong for this board.** They include another bootloader or address.
   Only publish files made by `test_firmware.py pack`.
3. **Flip GPIO24 every second** through OpenBeken's watchdog call, or an external chip restarts the logger after 3 to 4
   minutes.
4. Never write below `0x1800C000`, except the update request in the boot settings at `0x18004000`.
5. The app starts at `0x1800C000` and may be 800 KB at most. The update file may be 512 KB. Now: 712 KB and 353 KB.
6. GPIO23 is the external flash's hold line. Do not drive it low, and do not use serial `RTS`.

## Commands
```sh
python3 -m unittest discover -s tests          # no hardware; run it in lsw3-tester too, for the flash-writing tests
firmware/openbeken/build.sh baseline           # must match the upstream release, apart from build times
firmware/openbeken/build.sh lsw3               # result in build/out/lsw3/
docker build -t lsw3-tester firmware/tester
docker run --rm --network none -v "$PWD:/r:ro" lsw3-tester \
  python -B /r/firmware/tester/test_firmware.py install /r/build/out/lsw3/FILE.bin --flash /r/backups/DUMP.bin
```

## Code
- `firmware/inverter/definitions/definitions.cpp` is generated. Change `tools/gen_definitions.py` or the pinned version in
  `tools/update_definitions.sh`, and run that script: it must end with "0 differences".
- Inverter knowledge goes into one `Profile` class. If supporting an inverter needs a change anywhere else, the design is
  wrong: fix that first.
- The library is C++14 without exceptions, allocation or OpenBeken headers. Use `enum class` and small types, not bare
  numbers. One class, one job. Interfaces only where something really has two implementations.
- lwIP turns names like `send` and `read` into macros. `write` is one too. Do not use them for methods.
- Unknown is not zero. Never publish a value that was not read.
- New behaviour gets a test with a simulated inverter first.

## Rules
- **Never write to a logger's flash without the owner's clear go-ahead for that exact step.** Reading is fine.
- A file may go on hardware only after every unit test **and** every tester check passes. The emulator does not cover
  Wi-Fi, timing or start-up of our app, so passing is necessary, not proof.
- **A simulator only repeats our assumptions.** The real inverter was silent because the Mac, not the logger, had set the
  speed in every test. Look for what a test takes for granted.
- Order on hardware: spare with serial wires first; restore proven; sealed logger last.
- Never commit flash dumps, MAC addresses, serial numbers or Wi-Fi details. `backups/` is private. The only vendor file here
  is the one in `firmware/original/`, by the owner's decision.
- Say what was measured and what was not. Do not call untested firmware safe.
- Builds and tests run in Docker with pinned versions. Only USB tools run on the Mac.
