# Battery control

**Off by default. Only part of it was tried on a real inverter**, a Sofar HYD three-phase: see [what was tried](../README.md#what-was-tried-and-what-was-not).
The rest was tested against a simulated Sofar G3. The [plan](plan.md#must) has the next steps.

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

- A sample is taken every 5 seconds, or every 10 with that [reading interval](user-guide.md). The window counts as ignored when the battery discharges with more than 300 W, or when
  it does not charge although more than 300 W is exported and the charge is under 95 %.
- `loop` ignores changes under 100 W, except to start and stop.
- After 10 minutes at 0 W, `loop` no longer repeats it.

### Battery saver without a window
**Experimental: simulated only, nobody has tried it on a real inverter.** Some inverters cannot be told a window of power. For those, battery saver changes some of their own settings.
So far that is a Deye three-phase hybrid with a 48 V battery:

| Strategy | When | What it does |
|---|---|---|
| `hold` | normally | the inverter charges from the sun and does not discharge while the grid is there |
| `topup` | charge is at or below the floor | the inverter charges from the grid, up to the target |

> **Before you turn it on, write down these settings of your inverter.** It keeps whatever it was told last. If the logger breaks or is unplugged for good, battery
> saver's settings stay: the battery is not used while the grid is there, or is kept charged from the grid up to the target. What you had before is then only in the
> logger, and you have to set it by hand. To remove a logger that works, choose `monitor` first, while the inverter is awake, and wait until the page no longer says that it gets its settings back.

**How to turn it on:** open **Experimental** on the logger's page, read the risks, and turn it on there; then choose `battery_saver` as the battery mode. Turning it off there brings your
settings back. The section appears only where it can work: the inverter has a battery, its charge in % is known, the battery is managed by that and not by its voltage, and all the settings can be
read. What you allow counts only for that family of inverters.

On a Deye it changes 14 settings: time of use is turned on for every day, and in each of the six slots

| Strategy | Battery in the slot | Charges from |
|---|---|---|
| `hold` | 100 % | the sun only |
| `topup` | the target | the grid, too |

Whether a slot charges from a generator stays as you have it, but while holding it would charge up to 100 %. Grid charging must also be allowed in the battery menu on the display; the charging current is
set there, so there is no top-up power here. Time of use needs at least one day before you start, or battery saver stops with `cannot_bring_back`: the logger could not write "no day" again. If the battery is
switched to being managed by its voltage meanwhile, no top-up starts and a running one ends. **Nobody knows yet whether the battery supplies the house in an outage while it holds.** Starting takes up to 14 writes and each top-up up to 24.

- **It writes only when that changes**, one setting after the other, with the limits below. `monitor` and `battery_saver` are the only modes.
- **Halfway does no harm.** Charging from the grid is turned off before a level is raised, and on only after the levels are set.
- **A top-up starts** after the charge was at or below the floor for a minute, and once the limit on writes has room for starting and ending it. With many settings that can
  take an hour. **Ending one never waits for that limit.**
- **What you had is stored first**, in two copies, and comes back when the mode goes to `monitor`, also after a power cut. Nothing is changed while it cannot be stored.
- **If the inverter refuses or adjusts a value**, or does not take the limits, everything is brought back and battery saver stops. A setting it refuses to take back is
  tried three times, and does not hold up the others. Only while charging from the grid cannot be turned off, no charge level is raised.
- **One wrong reading changes nothing.** A value that the logger did not set has to stay for a minute before it counts as yours. So it takes about a minute to start, and one
  more at the end until the record is given up. An inverter that shows wrong values for longer than that can still mislead it.
- **A record that is damaged, or of another inverter or version, is never used and never overwritten.** Set the settings by hand, then send [`forget_before yes`](interfaces.md#control-keys).
- **What you change meanwhile stays**, on the inverter or anywhere else, also if something changes it all the time. Battery saver then stops, the mode goes to `monitor`, and only the rest is brought back. A change on the
  inverter's display in the same second in which the logger writes that setting can be lost.
- **Before you install an older version**, turn battery saver off and wait until your settings are back. An older version turns control off and leaves the inverter as it is.
- **Turning control off writes nothing**, as always, so the inverter stays as it is. Turn control on with the mode `monitor` to get your settings back.
- **If settings were changed while control was off or the logger had no power, it asks** and writes nothing until you answer: "Bring back all" (`battery_mode monitor`) or
  "Keep the changed ones" (`forget_before yes`), which brings back only the rest. It cannot know which you want. The same happens if the power goes while the inverter is
  adjusting a value. What you keep is stored at once. A setting that you set to just what battery saver sets counts as not changed, so compare them on the inverter afterwards.

## The inverter's own mode
`passive` lets the logger control the battery. In every other mode the inverter follows its own rules, and battery control
waits.

| Mode | The inverter |
|---|---|
| `self_use` | uses the sun for the house, then the battery, then the grid |
| `time_of_use` | follows rules with dates, weekdays and times that are stored in it |
| `timing` | follows charging and discharging times that are stored in it |
| `peak_shaving` | keeps buying and selling within limits that are stored in it |
| `export_first` | sells before it charges the battery. Probably only newer inverter software |

The rules, times and limits are set in the same place: see [below](#limits-and-schedules). **Off-grid and generator are not
offered:** they can disconnect the house from the grid.

## Limits and schedules
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="images/sofar-timing-dark.png">
    <img alt="Inverter mode of a Sofar: six modes, and the timing rules as a bar over the day" src="images/sofar-timing-light.png" width="620">
  </picture>
</p>

What `peak_shaving`, `timing` and `time_of_use` go by. The inverter keeps it, also without the logger. **Reading was tried on a real
inverter, and writing the limits of peak shaving. Writing timing and time of use was not, nor the peak shaving mode itself.**

| | What | Limits here |
|---|---|---|
| Peak shaving | most bought, most sold | 100 to 50000 W each. The mode is refused until both are set |
| Timing | 4 rules: charge and discharge, each with times and power, every day | 100 to 20000 W |
| Time of use | 8 rules: charge up to a level, with times, power, first and last day, weekdays | 30 to 100 %, 100 to 20000 W |

- Of rules that apply at the same time, the first counts. Times can go past midnight.
- **The inverter shows one rule of each kind at a time**, and only that one can be changed. Choosing another is a write too.
  **Read all rules** on the page chooses each in turn: 3 writes for timing, 7 for time of use. A real Sofar showed all
  timing rules, but refused one of time of use now and then, and took the same choice later. So a refused choice is asked for twice more, 3 and 6 seconds
  later. Whether it has all 8 is not known yet. The logger remembers
  the rules until it restarts, another inverter answers, or another program changes one.
- If the inverter is in that mode, it follows a change at once.
- A rule is written whole, with a last register that starts saving. What the inverter then says there decides whether it is "done"
  or "refused". That is read again after up to 30 seconds. If the rule does not show up in 100 seconds, the page says that instead.
- **Time of use has a ninth rule, which is really its self-use mode.** It is never shown, chosen or written. The same goes for a rule with
  something in its reserved registers.

## Export limit
The most that is sold to the grid, in steps of 100 W; 0 sells nothing. It works in every mode, and the inverter keeps it
without the logger. Not tried on a real inverter:

- **Check the first one.** Most sources say the register counts 100 W. One old list of Sofar says percent of the rated power.
  Set a limit, then compare with the inverter's screen.
- A three-phase inverter probably needs its grid meter for this.
- If the register holds something other than on or off, the limit is not shown and not changed.

**Do not lift a limit that your grid operator demands.**

## Settings of other inverters
A **Deye three-phase 48 V** hybrid takes its work mode, time of use, peak shaving and selling, [each on its own](interfaces.md#settings-of-the-inverter). There are
no battery modes for it. Same switch, and the rules below count. **Not tried on a real Deye.**

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="images/deye-mode-dark.png">
    <img alt="Inverter mode of a Deye: three work modes, time of use as a bar over the day with six slots, and peak shaving" src="images/deye-mode-light.png" width="620">
  </picture>
</p>

- One change is one write, of one register or of the two that hold a large number. The logger reads them again just before, and writes their other bits as they are.
- The register is read again after every write. "Done" means that it shows the new value.
- The ranges are those of the biggest models. What a smaller one does with too much was not tried.
- The logger does not check that the slots follow each other in time.

## When it writes
1. **Only on change.** Nobody knows whether these registers wear out, so every write counts as wear. At the start, the wanted
   window is compared with the one the inverter holds, and equal means no write.
2. **An unchanged window is repeated only if the inverter has a passive timeout**, then every half of it.
   With a timeout under about 15 minutes, these repeats alone reach the limits in rule 5. Control then stops, and the inverter
   does what `0x1185` says.
3. **Only for a recognised inverter that answers**, and only what is listed for its family. A model chosen by hand is not enough. Everything on this page is for a
   Sofar G3; other families have [their own settings](#settings-of-other-inverters). The battery window also needs passive
   mode; everything else can be changed from any mode.
4. **The inverter's mode, its limits and its schedules change only when the owner asks**, once. None is repeated by itself later.
5. **What the owner changes has no limit**, on the page, over MQTT or from an automation. Each change is stored in the inverter's memory (EEPROM), which
   wears out after very many writes; solax-modbus speaks of about 100,000. How often is up to the owner. The page says so from 20 in an hour on.
   **The same order sent again is not a change:** if the inverter does not do what was asked, repeats count as the logger's own, and stop at 10 in an hour.
   Two different orders that take turns are two changes each time, so they have no limit.
   **What the logger writes by itself has one:** at 20 in an hour, or 200 in a day, control stops. Those are repeated windows and the battery
   saver's own steps, and the steps already wait at 10 in an hour and 150 in a day. 3 refusals, or 5 tries without an answer, stop control too, but battery saver
   first tries another way after refusals. "Start again" goes on once the limit has room again, and a changed battery control setting at once. **A restart of the logger also goes on, and counts from zero.**
   Turn time of use off before changing many of its slots: the inverter goes by a schedule that is half changed.
6. Failed writes are tried again after 5 seconds, then twice as long each time.
7. Nothing is decided from a charge that has not been read since the start.
8. **One place writes** for the logger. Web, MQTT and console all go through it.
9. **The latest order wins.** Other programs can write through ports 502 and 8899 only if the owner
   [allows it](user-guide.md#read-from-another-tool-modbus-tcp-and-solarman-v5). When one writes the inverter's mode (`0x1110`) or the battery
   window (`0x1187`-`0x118C`), the battery mode goes to `monitor`, and the page says why. The logger does not write a battery window again until
   the owner chooses a mode. **While control is off, the mode stays**, and turning control on goes on with it. An order for the inverter's mode, limits or schedules that is still waiting is cancelled when another program
   writes the same registers. Tested with a simulated inverter only.

After a write, the inverter's reply is trusted. `0x1187` is not read back at once: the readable copy can lag by minutes.

**Use one controller only.** The logger notices only what goes through its own ports. Another device on the inverter, such as an
ESP8266, or an automation that sends commands over MQTT, overrides it and causes extra writes.

**Not adapted to the inverter:** the limit is 20 kW for every model.

## Registers
From sofarsolar-mqtt, unless marked **measured**. High word first.

| Register | Meaning | On the real inverter (**measured**, reading only) |
|---|---|---|
| `0x1023` | export limit: `0` = off, `1` = on; `2` is another kind, left alone | 0 |
| `0x1024` | the limit, in 100 W (see [above](#export-limit)) | 0 |
| `0x1111` | timing: the rule shown, 0 to 3. Written alone, it only chooses | 0 |
| `0x1112` | bit 0 = charging on, bit 1 = discharging on | 3 |
| `0x1113`-`0x1116` | charge from, until, discharge from, until: hour × 256 + minute | 00:01, 23:00, 23:01, 23:59 |
| `0x1117`-`0x111A` | power of charging and discharging, 32-bit W | 1000 each |
| `0x111B`-`0x111E` | reserved, 0 | 0 |
| `0x111F` | written as 1 to save; then 0 = saved, 1 = still saving, `FFFB` and above = failed | 0 |
| `0x1120` | time of use: the rule shown, 0 to 7. **8 is self use: never write it** | 0 |
| `0x1121` | on or off | 0 |
| `0x1122`-`0x1123` | from, until | 00:00, 02:00 |
| `0x1124` | charge up to, % | 90 |
| `0x1125`-`0x1126` | power, 32-bit W | 4000 |
| `0x1127`-`0x1128` | first and last day: month × 256 + day | 1 October, 28 February |
| `0x1129` | weekdays, bit 0 = Monday | all |
| `0x112A`-`0x112E` | reserved, 0 | 0 |
| `0x112F` | like `0x111F` | 0 |
| `0x1130`-`0x1133` | peak shaving: most bought, most sold, 32-bit W | 0, 0. Written as 5000, 5000, and read back |
| `0x1110` | storage mode: `0` self use, `1` time of use, `2` timing, `3` passive, `4` peak shaving, `7` export first | 3 |
| `0x1184` | passive timeout in seconds, `0` = never, otherwise 300 or more. Our code allows up to 21600 | 0 |
| `0x1185` | after a timeout: `0` = standby, `1` = previous mode | |
| `0x1187`-`0x1188` | wanted grid power, signed 32-bit W | 0 |
| `0x1189`-`0x118A` | lowest battery power, signed 32-bit W, positive charges | 0 |
| `0x118B`-`0x118C` | highest battery power | 0 |

`0x1187` to `0x118C` are written together with function `0x10`, and so are `0x1023` and `0x1024`, `0x1111` to
`0x111F`, `0x1120` to `0x112F`, and `0x1130` to `0x1133`. Only `ControlWrite` can make
a write, and no command uses its function for the passive timeout yet.

## Code and licence
sofarsolar-mqtt descends from Sofar2MQTT, which is GPL-3.0. This repository is MIT. The files with the control logic show only
Valentinas Bartusevičius in their history, so he can offer them under MIT too. Code from other authors must not be copied
here.
