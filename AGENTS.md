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
- Read-only towards the inverter, unless its owner allows more. There are two permissions, both off by default:
  - **our own control** follows `docs/battery-control.md`: one place that writes, only a `ControlWrite`, only what the recognised profile takes, and only on change;
  - **other programs** in the network, `docs/interfaces.md`: what they write is passed on unchanged and once, as the stock firmware does.
    Only `Monitor::seatGuest` takes it, and it asks `GuestAccess` first. Our own code never writes this way.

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
  | keep other websites out | linker `--wrap` on `HTTP_ProcessPacket`, and `HTTP_COMMON_HEADERS` |
  | our page at `/` | linker `--wrap` on `http_fn_empty_url` |
  | know why it restarted | `mbed_main()`, linker `--wrap` on `HAL_RebootModule`, `error` and `mbed_die`, own fault and tick handlers, and a `.kept` part of the memory, `lsw3_watch.c` |
  | no restart while a slow router answers | linker `--wrap` on `HAL_ConnectToWiFi`, `HAL_DisconnectFromWifi` and `HAL_SetupWiFiOpenAccessPoint`, `lsw3_wifi_wait.c` |
  | threads that end, or are too many | linker `--wrap` on `rtos_create_thread` and `rtos_delete_thread`, `lsw3_threads.c` |
  | lwIP's lock for OpenBeken's MQTT | `-include` of `lsw3_mqtt_lock.h` for `new_mqtt.c`, in `board.mk` |
  | no log lines into a connection while that lock is held | linker `--wrap` on `LOG_SetCommandHTTPRedirectReply` |
  | inverter and MQTT features | an OpenBeken driver, `firmware/openbeken/driver/` |

- Seven patches remain in `firmware/openbeken/patches/`, all general and meant for upstream: load a board file, another code
  offset in the SDK, the full MAC address in the device name, the Wi-Fi scan, the entry for our driver, sending on the
  serial port, which used to hang, and the headers of every page. **No `#if LSW3` in upstream files.** A new patch needs a reason why no extension point
  works.
- Never edit `build/`. It is recreated by every build.
- To move to a new release: skill `update-openbeken`. If a patch no longer applies, fix the patch. Do not add fuzz or skip it.
- If something is useful to other OpenBeken boards, send it upstream instead of growing the patches.

## What must be here

| Part | Where | Job |
|---|---|---|
| lsw3-local firmware tester | `firmware/tester/` | packs and checks update files; installs them with the logger's own bootloader in an emulator, including power cuts |
| OpenBeken build | `firmware/openbeken/` | reproducible Docker build: unmodified baseline and LSW-3 variant |
| Simulated inverter | `tools/fake_inverter.py` | stands in for the inverter; refuses writes |
| Flash backup | `tools/backup_flash.py` | read-only, verified |
| Flash restore | `tools/write_flash.py` | writes over the serial pins; asks first, writes only what differs |
| Rescue over USB | `tools/rescue_usb.py` | sends an app to a closed logger whose bootloader waits for one. On macOS, Linux and Windows: `tools/usb_port.py` |
| Checks | `tools/check.sh` | one command for all tests; the web page is checked against `tools/web_mock.py` |
| Reference | `docs/` | hardware and protocol facts, each marked measured, code or guess; `interfaces.md` for everything others can call |
| Open work, history | `docs/plan.md`, `docs/lab-log.md` | only what is open; only what happened. Nowhere else |
| Inverter library | `firmware/inverter/` | detects and reads inverters; see `docs/architecture.md` |
| OpenBeken driver | `firmware/openbeken/driver/` | connects the library to the serial port, web page and MQTT |
| Inverter tables | `tools/update_definitions.sh` | generates them from ha-solarman, compares the results, and reads through our network server with its code |
| Stock firmware | `firmware/original/` | one file, the way back over the web; Solarman's, not MIT |
| User guide | `docs/user-guide.md`, `README.md` | keep them true: they are what an owner follows |
| Pipeline | `.github/workflows/firmware.yml` | a push to `main` is checked, built, tagged `YYYY.MM.DD.HHMM` (UTC) and released |

## Facts that brick loggers
1. **The SDK assumes 1 MB flash and masks addresses.** Until `rda5981_set_flash_size(0x200000)` has succeeded, a write to
   `0x18101000` lands on the bootloader. Only `lsw3_flash.c` and `lsw3_rescue.c` may write above 1 MB.
2. **Upstream's own `.bin` and `_ota.img` files are wrong for this board.** They include another bootloader or address.
   Only publish files made by `test_firmware.py pack`.
3. **Flip GPIO24 every second** through OpenBeken's watchdog call, or an external chip restarts the logger after 3 to 4
   minutes.
4. Never write below `0x1800C000`, except the update request and the marker to wait for an app over USB, both in the boot settings at
   `0x18004000` and only through `ChangeBootConfig`.
5. The app starts at `0x1800C000` and may be 800 KB at most. The update file may be 508 KB. On
   2027-01-01: 759 KB and 437 KB, so 41 KB are left for the app.
6. **While an app arrives over USB, the PC must not fall silent.** With power on, the bootloader then starts the unfinished app, for good.
   Unplugging is safe. Never set the marker anywhere but in `lsw3_rescue.c`.
7. GPIO23 is the external flash's hold line. Do not drive it low, and do not use serial `RTS`.

## Commands
```sh
tools/check.sh                       # unit tests, web page, guard; `tests` or `page` for one half
firmware/openbeken/build.sh lsw3     # build/out/lsw3/OpenRDA5981_LSW3_VERSION.bin, VERSION is the time in UTC
tools/check.sh install               # that file in the bootloader emulator, with the private backup
tools/check.sh rescue                # its app over USB to that bootloader, which waits for it because of a marker
firmware/openbeken/build.sh baseline # must match the upstream release, apart from build times
```

## Agents and skills
In `.claude/`. Permissions there stop edits of generated files, and ask before flash writes, updates and the usual
battery control commands. They match text only: the rules below still count.

| Agent | Model | For |
|---|---|---|
| `scout` | Haiku | where is it, what uses it |
| `docs-auditor` | Sonnet | are the documents still true |
| `inverter-researcher` | Sonnet | registers and fingerprints from public sources |
| `safety-reviewer` | Opus | faults that brick, write wrongly or let others in; before hardware |

Skills: `verify`, `add-inverter`, `update-openbeken`. Only the owner starts `/deploy`.

## Code
- `firmware/inverter/definitions/definitions.cpp` is generated. Change `tools/gen_definitions.py`, our additions in `tools/own_definitions/`, or the pinned
  version in `tools/update_definitions.sh`, and run that script: it must report "0 differences".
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
- Builds and tests run in Docker with pinned versions. Only USB tools run on the computer itself.
