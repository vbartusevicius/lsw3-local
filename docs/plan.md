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
| Modbus | our driver | to be written |
| Licence | chip SDK Apache 2.0; none shown for the main repository | source files MIT; none found for the vendor library |

HFeasy would be quicker to install once. OpenBeken wins because its update problem can be fixed in source.

The port is in `firmware/openbeken/`: one folder of board files, and six small general patches that add no LSW-3 code to
OpenBeken. OpenBeken itself is pinned in `upstream.env`, so moving to a new release means changing the pin and
re-running the tests.

Now, from OpenBeken 1.18.331: app 728,856 of 819,200 bytes, update file 361,703 of 524,288. The inverter tables take
about 200 KB of the app. Compiled without the port, our build matches the official release apart from build times.

| Checked | How |
|---|---|
| The file installs, and damaged files are refused | this logger's own bootloader, in an emulator |
| Power loss at every install step | same |
| Our update code never touches the bootloader or stock settings | the real C code on simulated flash, with failures injected |
| The app starts at its new address | emulator, up to the start of its operating system |
| Install from the stock web page, start-up, watchdog, Wi-Fi, factory MAC address, web update | on the test logger |
| Detecting and reading a simulated Sofar G3 and Deye, MQTT messages | on the test logger |
| Reading a real Sofar HYD three-phase | on the test logger |
| Going back to the stock firmware over serial | on the test logger |
| Going back over the web, by sending OpenBeken the stock 1.53 file | on the test logger |

The port also copies the module's MAC address and radio calibration from the stock settings on first start. OpenBeken's
settings storage overwrites some stock data above the app.

## Steps
1. ~~Build unmodified OpenBeken, then the LSW-3 variant without Modbus.~~ Done.
2. ~~Prove that flash can be written over serial, in an unused area.~~ Done.
3. ~~Install the variant through the stock web page.~~ Done.
4. ~~Restore the backup. Install the variant again.~~ Done.
5. ~~Check start-up, Wi-Fi, watchdog and a web update.~~ Done.
6. ~~Modbus reading, simulated and real inverter.~~ Works. **Next: let it run for days and compare it with the display.**
7. Only then try a sealed logger.
8. Battery control, after one supervised write on the real inverter.

Later, if wanted: Modbus TCP or Solarman's port 8899 for existing integrations.

Every flash write on the spare needs a fresh go-ahead.

## Open questions

### Before a sealed logger
1. Does it run for days, through nights and lost Wi-Fi?
2. Can a logger that fails to start be recovered over USB? First check: does Nuvoton pin 20 drop to 0 V while the
   button is held, and stay there through the restart?
3. What is the stock data at `0xF4000`-`0xFDFFF` for, which OpenBeken overwrites? After going back over the web, stock
   started, opened its own Wi-Fi and web page, and accepted an update. Its cloud connection was not tried.

### Inverter
4. Do the values agree with the inverter's display? They agree with each other so far.
5. Why do the timed charging hours read as impossible values such as 58:88?
6. How does stock firmware find the speed, 115200 baud on a real inverter and 9600 with a computer?
7. Does the inverter accept control writes through its USB port? Known to work over RS485 only.
8. Can the stock firmware be made to write, for example by a cloud command? None seen offline.

### Minor
9. Are NET and COM the right way round? See [LEDs](leds.md).
10. Where does module pin 9 go?
11. How slow can the GPIO24 signal be?

## Before publishing binaries
- Ask the OpenBeken maintainers about the licence.
- Offer them the six patches.
