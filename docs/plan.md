# Plan

## Requirements
1. **Install through the stock logger's own web page.** The case is sealed, and opening it damages it.
2. Later updates over the web, and ideally a way back over USB.
3. Read the inverter locally and publish over MQTT. No cloud needed.
4. Read-only towards the inverter until writing has been designed and tested.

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

Changes OpenBeken needs (checked in `e7b73ac`, with OpenRDA5981 `46cd5bf`):
- start the app at `0x1800C000`
- package it as an `HF-LPBX300 Image` file
- place updates at `0x18100000` and set the flag in the boot settings at `0x18004000`
- flip GPIO24 every second, starting early in boot; keep GPIO23 high
- use the serial port on GPIO1/2, already an OpenBeken option
- add a Modbus driver

Release 1.18.331 is about 502 KB unpacked and 296 KB as an update, so it should fit. Its settings storage sits clear of
the app and update areas, but overwrites some stock data.

## Steps
1. Build unmodified OpenBeken, then the LSW-3 variant without Modbus. Compare the file with stock 1.53.
2. On the spare, with serial connected: install stock 1.53 through the web page.
3. Prove that a backup can be restored.
4. Install the variant. Check start-up, Wi-Fi, watchdog and a second web update.
5. Add Modbus reading, tested against the simulated inverter, then the real one.
6. Only then try a sealed logger.

Every flash write on the spare needs a fresh go-ahead.

## Open questions

### Blocking
1. Does OpenBeken start correctly from the Hi-Flying bootloader?
2. Does the stock web page accept stock 1.53, and then a file we made?
3. Can a full backup be written back?
4. Can a logger that fails to start be recovered over USB? First check: does Nuvoton pin 20 drop to 0 V while the
   button is held, and stay there through the restart?

### Inverter
5. Does the real inverter use the same settings, 9600 baud and address 1? Only the simulator has been tested.
6. Which of the 26 registers that stock firmware does not read are needed? See
   [Inverter protocol](inverter-protocol.md).
7. Can the stock firmware be made to write, for example by a cloud command? None seen offline.

### Minor
8. Which LEDs do module pins 7, 13 and 14 drive, by board label (D1 to D3)?
9. Where does module pin 9 go?
10. How slow can the GPIO24 signal be?

## Before publishing binaries
- Ask the OpenBeken maintainers about the licence.
