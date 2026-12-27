# Battery control

**Status: built, off by default, tested only against a simulated inverter. No write has ever been sent to a real one.**
`docs/features-plan.md` lists the supervised steps for the first one.

The model is [sofarsolar-mqtt](https://github.com/vbartusevicius/sofarsolar-mqtt), which already does this from an ESP8266
on the inverter's RS485 port. Register facts below come from that project unless marked otherwise.

**Measured through the logger's USB port**, reading only: `0x1110` is 3, Passive, and `0x1187` to `0x118C` are all 0, which
fits the battery being idle. Writing has not been tried there.

## Registers

| Register | Meaning |
|---|---|
| `0x1110` | working mode, `3` = Passive. The commands below only work in this mode |
| `0x1184` | passive timeout in seconds, `0` = never (factory default). The shortest other setting is 300 s |
| `0x1185` | after a timeout: `0` = standby, `1` = previous mode |
| `0x1187`-`0x1188` | wanted grid power, signed 32-bit W |
| `0x1189`-`0x118A` | lowest battery power, signed 32-bit W |
| `0x118B`-`0x118C` | highest battery power, signed 32-bit W |

`0x1187` to `0x118C` are written together with function `0x10`. Positive battery power charges, negative discharges. The
high word comes first.

## Modes

| Mode | Lowest / highest battery power | Effect |
|---|---|---|
| **monitor** (new, default) | nothing is written | the inverter keeps whatever it was doing |
| `auto` | -limit / +limit | normal self-use within a limit |
| `charge` | N / N | charges at N W; a negative N discharges |
| `standby` | 0 / 0 | battery idle |
| `battery_saver` | 0 / +maximum | charges from solar surplus, never discharges |

`battery_saver` can also top up from the grid when charge falls to a set minimum, up to a set target. If the inverter
does not respect the 0 / +maximum window for 10 samples in a row, it falls back to adjusting a fixed charge target from
measured grid power.

## Rules to carry over
1. **Write only on change.** Whether these registers wear out is unknown, so treat every write as wear. Unchanged values
   are never re-sent, unless `0x1184` is not zero; then at half that time.
2. **One place writes.** Web, MQTT and automations all go through it.
3. In fallback mode, ignore changes under 100 W, and stop writing after 10 minutes at 0 W.
4. Do not read `0x1187` back to confirm a write: the readable copy can lag by minutes. Trust the reply, then watch what
   the battery does.
5. Wait at least 20 ms of silence before each request. Check address, function, length and CRC of every reply: a late
   reply to an earlier question looks valid.
6. A failed write is retried on a later step, never in a tight loop.
7. Never act on a charge level that has not been read since start-up. A default of 0 % would start a grid charge.
8. Timers must survive the clock wrapping, and keep "not set" apart from 0.

## What must differ here
- **Monitor is the default.** The ESP8266 firmware starts in `auto`, which writes once at boot. A new logger must not
  write anything until its owner picks a mode.
- **Check `0x1110` first.** If the inverter is not in Passive mode, refuse and say so. Never change that mode ourselves.
- **Only one controller.** If the ESP8266, this logger or a Home Assistant automation send commands at the same time, they
  override each other and cause extra writes. Turn control off in one before enabling it in the other.
- **OpenBeken's general commands must not reach these registers.** Done: only the inverter driver can send on that line.
  Control gets its own commands with limits.
- Limits must fit the inverter, not only the 20 kW model.

## Order of work
1. ~~Read-only Modbus driver.~~ Done, also on the real inverter.
2. The decision logic as a part of `firmware/inverter/`, with the same test cases as the original, including clock wrap
   and lost replies.
3. The simulated inverter accepts writes to `0x1187`-`0x118C` only, counts them, and can ignore the window, fail or reply
   late.
4. One supervised write on the real inverter: `standby`, then `auto`. **Needs the owner's go-ahead.** This shows whether
   the USB port accepts control at all.
5. The remaining modes, then a day of counting writes.

The console command is `inverterControl KEY VALUE`, for example `inverterControl control on`, then
`inverterControl battery_mode standby`. Turning it off writes nothing: **the last battery window stays in force**, because
the passive timeout of this inverter is off.

## Code and licence
sofarsolar-mqtt descends from Sofar2MQTT, which is GPL-3.0. This repository is MIT. The files with the control logic
(`SaverAlgorithm.h`, `Mode.h`, `PassiveWriteCache.h` and others) show only Valentinas Bartusevičius in their history, so
he can choose to offer them under MIT too. Code from other authors must not be copied here.
