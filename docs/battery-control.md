# Battery control

**Off by default, and tested only against a simulated Sofar G3. No write has ever been sent to a real inverter.** The
[plan](plan.md#first-writes-on-a-real-inverter) has the supervised steps for the first one.

The model is [sofarsolar-mqtt](https://github.com/vbartusevicius/sofarsolar-mqtt), which does this from an ESP8266 on the
inverter's RS485 port. Settings, topics and commands: [Interfaces](interfaces.md#control-keys).

## Modes

| Mode | Lowest / highest battery power | Effect |
|---|---|---|
| `monitor`, the default | nothing is written | the inverter keeps whatever it was doing |
| `auto` | -limit / +limit | normal self-use within a limit |
| `charge` | N / N | charges at N W; a negative N discharges |
| `standby` | 0 / 0 | battery idle |
| `battery_saver` | see below | charges from the sun, never discharges |

**Turning control on goes on with the last mode**, also after a restart. With any mode but `monitor` that can write at once.

**Turning control off writes nothing.** The last window stays in force as long as the inverter keeps it: for good, if its
passive timeout is 0.

### Battery saver

| Strategy | When | What it does |
|---|---|---|
| `window` | normally | writes 0 / +maximum once. The inverter follows the sun by itself |
| `loop` | the inverter ignores that window for 10 samples, or refuses it 3 times | writes a fixed power, adjusted from the measured grid power at most once a minute; stopping does not wait |
| `topup` | charge is at or below the floor, 60 % by default | charges with the top-up power, **also from the grid**, up to the target |

- A sample is taken every 5 seconds. The window counts as ignored when the battery discharges with more than 300 W, or when
  it does not charge although more than 300 W is exported and the charge is under 95 %.
- `loop` ignores changes under 100 W, except to start and stop.
- After 10 minutes at 0 W, `loop` no longer repeats it.

## When it writes
1. **Only on change.** Nobody knows whether these registers wear out, so every write counts as wear. At the start, the wanted
   window is compared with the one the inverter holds, and equal means no write.
2. **An unchanged window is repeated only if the inverter has a passive timeout**, then every half of it.
   With a timeout under about 15 minutes, these repeats alone reach the limits in rule 5. Control then stops, and the inverter
   does what `0x1185` says.
3. **Only for a recognised Sofar G3 that answers.** A model chosen by hand is not enough. The battery window also needs passive
   mode; the storage mode can be changed from any mode.
4. **The storage mode changes only when the owner asks.** Off-grid and generator are not offered: they can disconnect the
   house.
5. **More than 20 writes in an hour, or 200 in a day, stops control.** So do 3 refusals, or 5 tries without an answer,
   but battery saver first tries another way after refusals. "Start again", or any control command, goes on. **A restart of the
   logger also goes on, and counts from zero.**
6. Failed writes are tried again after 5 seconds, then twice as long each time.
7. Nothing is decided from a charge that has not been read since the start.
8. **One place writes.** Web, MQTT and console all go through it, and Modbus TCP cannot write at all.

After a write, the inverter's reply is trusted. `0x1187` is not read back at once: the readable copy can lag by minutes.

**Use one controller only.** If an ESP8266 or a Home Assistant automation also sends commands, they override each other and
cause extra writes.

**Not adapted to the inverter:** the limit is 20 kW for every model.

## Registers
From sofarsolar-mqtt, unless marked **measured**. High word first.

| Register | Meaning | On the real inverter (**measured**, reading only) |
|---|---|---|
| `0x1110` | storage mode, `3` = passive | 3 |
| `0x1184` | passive timeout in seconds, `0` = never, otherwise 300 or more. Our code allows up to 21600 | 0 |
| `0x1185` | after a timeout: `0` = standby, `1` = previous mode | |
| `0x1187`-`0x1188` | wanted grid power, signed 32-bit W | 0 |
| `0x1189`-`0x118A` | lowest battery power, signed 32-bit W, positive charges | 0 |
| `0x118B`-`0x118C` | highest battery power | 0 |

`0x1187` to `0x118C` are written together with function `0x10`. Only `ControlWrite` can make a write, and no command uses its
functions for the passive timeout and the export limit yet.

## Code and licence
sofarsolar-mqtt descends from Sofar2MQTT, which is GPL-3.0. This repository is MIT. The files with the control logic show only
Valentinas Bartusevičius in their history, so he can offer them under MIT too. Code from other authors must not be copied
here.
