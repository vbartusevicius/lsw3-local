# Plan

## Requirements
1. **Install through the stock logger's own web page.** The case is sealed, and opening it damages it.
2. Later updates over the web, and ideally a way back over USB.
3. Read the inverter locally and publish over MQTT. No cloud needed.
4. Read-only towards the inverter first. Then battery control as in [Battery control](battery-control.md).

## Firmware base: OpenBeken
The aim is a small LSW-3 variant that can be offered back to OpenBeken, not a separate product.

| | OpenBeken | HFeasy |
|---|---|---|
| Install through the stock web page | needs a new start address and packaging | right address and file format already |
| Web updates on this 2 MB module | needs its own update routine, in visible source | needs patches inside a closed 1 MB library |
| MQTT, Wi-Fi setup, web page | yes, plus Home Assistant discovery | yes |
| Modbus | to be written | to be written |
| Licence | chip SDK Apache 2.0; none shown for the main repository | source files MIT; none found for the vendor library |

HFeasy would be quicker to install once. OpenBeken wins because its update problem can be fixed in source.

The port is in `firmware/openbeken/`: one folder of board files, and four small general patches that add no LSW-3 code to
OpenBeken. OpenBeken itself is pinned in `upstream.env`, so moving to a new release means changing the pin and
re-running the tests.

First build, from OpenBeken 1.18.331: app 503,728 bytes, update file about 313 KB. Compiled without the port, our build
matches the official release apart from build times.

| Checked | How |
|---|---|
| The file installs, and damaged files are refused | this logger's own bootloader, in an emulator |
| Power loss at every install step | same |
| Our update code never touches the bootloader or stock settings | the real C code on simulated flash, with failures injected |
| The app starts at its new address | emulator, up to the start of its operating system |
| Install from the stock web page, start-up, watchdog, Wi-Fi, factory MAC address, web update | on the test logger |
| Detecting and reading a simulated Sofar G3 and Deye, MQTT messages | on the test logger |
| Going back to the stock firmware over serial | on the test logger |
| Going back over the web, by sending OpenBeken the stock 1.53 file | on the test logger |

The port also copies the module's MAC address and radio calibration from the stock settings on first start. OpenBeken's settings storage overwrites some stock data above the app.

## Steps
1. ~~Build unmodified OpenBeken, then the LSW-3 variant without Modbus.~~ Done.
2. ~~Prove that flash can be written over serial, in an unused area.~~ Done.
3. ~~Install the variant through the stock web page.~~ Done.
4. ~~Restore the backup.~~ Done. Install the variant again.
5. ~~Check start-up, Wi-Fi, watchdog and a web update.~~ Done.
6. Modbus reading: ~~simulated inverter~~ done; **next, the real one, reading only**.
7. Only then try a sealed logger.
8. Battery control, after one supervised write on the real inverter.

Later, if wanted: Modbus TCP or Solarman's port 8899 for existing integrations, and more inverter families.

Every flash write on the spare needs a fresh go-ahead.

## Open questions

### Blocking
1. Can a logger that fails to start be recovered over USB? First check: does Nuvoton pin 20 drop to 0 V while the
   button is held, and stay there through the restart?
2. Is everything normal in the stock firmware after going back over the web? It starts and polls the inverter; its Wi-Fi and
   settings still need checking. OpenBeken overwrites `0xF4000`-`0xFDFFF`, where
   stock keeps data of unknown purpose. The app, factory data and serial number are kept.

### Inverter
3. Does the real inverter use the same settings, 9600 baud and address 1? Only the simulator has been tested.
4. Which of the 26 registers that stock firmware does not read are needed? See
   [Inverter protocol](inverter-protocol.md).
5. Can the stock firmware be made to write, for example by a cloud command? None seen offline.
6. Does the inverter accept control writes through its USB port? Known to work over RS485 only.

### Minor
7. Do NET, COM and READY light as described in [LEDs](leds.md)?
8. Where does module pin 9 go?
9. How slow can the GPIO24 signal be?

## Before publishing binaries
- Ask the OpenBeken maintainers about the licence.
