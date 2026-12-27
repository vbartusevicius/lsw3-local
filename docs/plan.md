# Plan

Only what is still open. What was done, and when, is in the [lab log](lab-log.md).

## Not on the logger yet
Built and tested with a simulated inverter: the network server, calculated values, the overview page, battery control and
the guard against other websites. Next: install the current build, and let it run for days.

## Before a sealed logger
1. Does it run for days, through nights and lost Wi-Fi?
2. Can a logger that does not start be recovered over USB? The bootloader's menu did not open in 15 minutes of trying (the
   script for that, `tools/usb_menu_test.py`, is in commit `f4ed69d`). First check: does Nuvoton pin 20 drop to 0 V while the
   button is held, and stay there through the restart?
3. What is the stock data at `0xF4000`-`0xFDFFF` for, which OpenBeken overwrites? After going back over the web, stock
   started, opened its own Wi-Fi and web page, and accepted an update. Its cloud connection was not tried.

## First writes on a real inverter
**Each step needs the owner's go-ahead.**

1. `standby`. It equals what the inverter holds now, so nothing should be written.
2. `charge` with 300 W for two minutes, then `standby`, and check that it was written. **Not** Watch only or Turn off: they write
   nothing, so the 300 W would stay. This shows whether the USB port accepts writes at all. Known to work over
   RS485 only.
3. A day of `battery_saver`, counting the writes.

## Upstream
- OpenBeken has no licence ([issue 191](https://github.com/openshwprojects/OpenBK7231T_App/issues/191), open since 2022). The
  owner decided on 2026-12-27 to publish builds anyway.
- Offer them the seven patches.

## History on the 8 MB chip
The logger's second flash chip is not used by OpenBeken. Reading it is built, and it was read twice: both reads are the same,
and every byte is `FF`. **Before anything is written,** compare the id at `/spiflash` with the chip's (BoyaMicro 25Q64): a chip
that does not answer also reads as `FF`.

Then, in 6 MB:

| Use | Size |
|---|---|
| One record of 16 bytes every 5 minutes: time, solar, home, grid, battery, charge, state | 4.6 KB a day, about 3.7 years |
| Daily totals | tiny, kept for good |
| Events: faults, inverter on and off, restarts, every control write | 256 KB ring |

- It gives week, month and year charts, a CSV download, and history that survives restarts, without Home Assistant.
- A ring of 4 KB sectors with a sequence number and a checksum. Written once an hour, so a power cut costs at most an hour.
- Needs the real time: from the network, else from the inverter. Without either, a record is marked "time unknown".
- Settings and updates stay in the internal flash: the bootloader cannot read this chip.
- Done when tests on a simulated chip cover power loss at every step, a full ring, damaged sectors and an unknown chip, and
  going back to stock still works.

There is little room for it: see the sizes in [AGENTS.md](../AGENTS.md#facts-that-brick-loggers).

## More control
From sofar-modbus 0.35, solax-modbus, evcc and sofarsolar-mqtt. "Now" was read from the real inverter.

| Registers | Setting | Now | Rule | Plan |
|---|---|---|---|---|
| `1184`-`1185` | passive timeout, and what follows it | 0 = never | both together | next |
| `1023`-`1024` | export limit, in 100 W | off, 0 | both together | next |
| `1105`-`1106` | output limit in 0.1 % | off, 100 % | both together; not stored, so safe to repeat | next |
| `1044`-`105B` | battery cut-offs: 80 % on grid, 90 % off grid, 5 % buffer | | read, change, write back with a commit word; stored | later |
| `1111`-`111F` | timing mode: charge 00:01-23:00, discharge 23:01-23:59, 1000 W | | commit word. solax-modbus gave up on it | later |
| `1120`-`112F` | time of use, and self-use rule 8 | | select, wait, change, commit; stored | later |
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
