# Plan

Only what is still open. What was done, and when, is in the [lab log](lab-log.md).

## Installed, but not tried
Tested in software only: writing the rules of timing and time of use, the export limit, the choice of the inverter's mode, and the
button.

## Restarts
The cause is known: OpenBeken sent MQTT messages without lwIP's lock, see the lab log of 2026-12-28. `lsw3_mqtt_lock.h` gives it the
lock. Open:

- Does the real logger now run for days? `2026.12.28.1445` has the fix and ran 15 hours without a restart, through one night. Before, it
  lasted about an hour at most.
- Offer it upstream: every RDA5981 board of OpenBeken has this fault. There it is one line, including `lwip/tcpip.h`.
- Smaller gaps of the same kind, found by reading, never seen to fail: the SDK's Wi-Fi thread changes addresses and DHCP without the
  lock when Wi-Fi is lost or comes back (`rda59xx_daemon.c`), and OpenBeken starts its ping watchdog without it. A crash right after a
  loss of Wi-Fi would point there. Wraps that take the lock would close them, but they run while connecting: spare first.

**The button, on the spare first:** does 1 s restart it? Do all LEDs light after 12 s, or does the Nuvoton restart the module
before that? Does GPIO25 stay at 3.3 V when nobody touches it?

## Before a sealed logger
1. Does it run for days, through nights and lost Wi-Fi?
2. Can a logger that does not start be recovered over USB? The bootloader's menu did not open in 15 minutes of trying (the
   script for that, `tools/usb_menu_test.py`, is in commit `f4ed69d`). First check: does Nuvoton pin 20 drop to 0 V while the
   button is held, and stay there through the restart?
3. What is the stock data at `0xF4000`-`0xFDFFF` for, which OpenBeken overwrites? After going back over the web, stock
   started, opened its own Wi-Fi and web page, and accepted an update. Its cloud connection was not tried.

## Writes on a real inverter
**Each step needs the owner's go-ahead.** Charging with 2 kW worked, so the USB port accepts writes. Still open:

1. A day of `battery_saver`, counting the writes.
2. An export limit, for example 5000 W. Does the inverter's screen show 5000 W, or percent? Then turn it off again.
3. Another inverter mode, for example `self_use`, and back to `passive`.
4. One rule of timing, changed by a minute and back, while the inverter is in passive mode. Then the same with time of use.

## Upstream
- OpenBeken has no licence ([issue 191](https://github.com/openshwprojects/OpenBK7231T_App/issues/191), open since 2022). The
  owner decided on 2026-12-27 to publish builds anyway.
- Offer them the seven patches.

## History
The logger says that saving works on its real chip. Still to check there:

1. How long do an erase and a snapshot hold up the main loop?
2. Does the chart come back after a restart, and does a broker get everything after an hour away?
3. Does the stock firmware mind that the chip is not empty any more? It was empty when it left. Until this is known, `inverterStorage clear`
   before going back.

Then: week, month and year charts, and a CSV download. The data for them is saved already.

## More control
From sofar-modbus 0.35, solax-modbus, evcc and sofarsolar-mqtt. "Now" was read from the real inverter.

| Registers | Setting | Now | Rule | Plan |
|---|---|---|---|---|
| `1184`-`1185` | passive timeout, and what follows it | 0 = never | both together | next |
| `1105`-`1106` | output limit in 0.1 % | off, 100 % | both together; not stored, so safe to repeat | next |
| `1044`-`105B` | battery cut-offs: 80 % on grid, 90 % off grid, 5 % buffer | | read, change, write back with a commit word; stored | later |
| `1110` = 6, `1144`-`1146` | generator mode, and the generator's power | | for a generator wired to the grid port. What it does on a normal grid is not documented | only for an owner with a generator |
| `1004`-`1009` | clock | | harmless | later |
| `1104`, `1029` | inverter on/off, backup output | | stops production, or cuts power to backup loads | no |
| `1035`-`1037`, `1045`-`104C`, grid codes | parallel mode, battery type and voltages, safety | | can damage or be illegal | **never** |

solax-modbus warns that most settings go to memory that wears out after about 100,000 writes.

## Small questions
- How does stock firmware find the speed, 115200 baud on a real inverter and 9600 with a computer?
- Can the stock firmware be made to write, for example by a cloud command? None seen offline.
- Are NET and COM the right way round? NET should flash together with READY: see [LEDs](leds.md).
- Where does module pin 9 go? How slow can the GPIO24 signal be?
- Swapping one inverter for another without any silence in between is not noticed at once.
