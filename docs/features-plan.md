# Plan: web page, Home Assistant, Modbus TCP, control

Written 2026-12-27, after the first real inverter was read. Status of each package is in the table at the end.

## What others offer

| Idea | Seen in | Here |
|---|---|---|
| Live flow between sun, home, grid and battery | Sunsynk card, xPower card, sofarsolar-mqtt | W3 |
| Time until the battery is full or at its reserve; how long backup power would last | sofarsolar-mqtt, Sunsynk card | W2, W3 |
| Reserve zone drawn on the battery gauge | xPower card, sofarsolar-mqtt | W3 |
| Self-sufficiency, self-consumption | nearly all | W2 |
| Today as a chart, not only totals | xPower card, energy-card | W3, from the logger's own memory |
| Fault as an on/off sensor, with its name | Home Assistant Sofar, SolarEdge | W2 |
| Device page with model, serial number, firmware and link | all | W2 |
| Separate import/export and charge/discharge power | many energy cards need it | W2 |
| Storage mode, passive power, limits, cut-offs | Home Assistant Sofar, ha-solarman, solax-modbus | W4, in steps |
| Battery Saver with top-up between two charge levels | **only** sofarsolar-mqtt | W4 |
| Per-cell voltages of a BTS tower | Home Assistant Sofar | no: it needs a write to select the pack |
| Months and years of history without a server | none of them | W5 |
| Reading by other programs | ha-solarman, evcc, Home Assistant Sofar | W1 |

## What can be written to a Sofar G3
From sofar-modbus 0.35 (Home Assistant's own library), solax-modbus, evcc and sofarsolar-mqtt. "Now" was read from the real
inverter on 2026-12-27. **Nothing has been written by us.**

| Registers | Setting | Now | Rule | Plan |
|---|---|---|---|---|
| `1187`-`118C` | passive: grid power, lowest and highest battery power | 0, 0, 0 | all six together; only works in mode 3 | **step 1** |
| `1110` | storage mode: self-use, time of use, timing, passive, peak shaving, off-grid, generator, export first | 3, passive | stored | **step 2**: only self-use and passive |
| `1184`-`1185` | passive timeout, and what follows it | 0 = never | both together, shortest 300 s | step 3 |
| `1023`-`1024` | export limit, in 100 W | off, 0 | both together | step 3 |
| `1105`-`1106` | output limit in 0.1 % | off, 100 % | both together; not stored, so safe to repeat | step 3 |
| `1044`-`105B` | battery cut-offs: 80 % on grid, 90 % off grid, 5 % buffer | | read, change, write back with a commit word, read again; stored | later |
| `1111`-`111F` | timing mode: charge 00:01-23:00, discharge 23:01-23:59, 1000 W | | commit word. solax-modbus gave up on it: "not working" | later |
| `1120`-`112F` | time of use, and self-use rule 8 | | select, wait, change, commit; stored | later |
| `1004`-`1009` | clock | | harmless | later |
| `1104` | inverter on/off | on | stops production | no |
| `1029` | backup output | | can cut power to backup loads | no |
| `1035`-`1037`, `1045`-`104C`, grid codes | parallel mode, battery type and voltages, safety | | can damage or be illegal | **never** |

- solax-modbus warns that most settings go to memory that wears out after about 100,000 writes. Whether `1187` does is
  unknown. So: write only on change.
- **The passive timeout is off.** Whatever was written last stays in force if the logger disappears. Step 1 must say so.
- The timed hours are stored as hour × 256 + minute. ha-solarman reads them as hour × 100, which gave 58:88. W2 fixes it.

## Rules for all packages
- Library code in `firmware/inverter/`: C++14, no exceptions, no allocation, no waiting, no OpenBeken headers.
- One thread talks to the inverter: the driver's quick tick. Everything else hands over a question or a wish.
- Nothing is computed in the web page or in Home Assistant that the library can compute once.
- Unknown is not zero.
- Limits: app 819,200 bytes (now 728,856), update file 524,288 (now 361,703), at least 60 KB of memory free.

---

## W1. Modbus TCP and Solarman's protocol, read only
**For the owner:** ha-solarman, Home Assistant's Sofar integration and evcc can read through this logger while it keeps
publishing by itself. Writes are refused with "illegal function".

- Ports **502** and **8899**. Both accept both protocols, told apart by the first bytes: `A5 .. .. 10` is Solarman V5,
  `.. .. 00 00` is Modbus TCP.
- **Solarman V5.** Request: 11 bytes header (`A5`, length, `10 45`, sequence, serial), 15 bytes, RTU frame, sum, `15`. Answer:
  header with `10 15`, the **same sequence** and the **same serial**, then `02 01`, 12 zero bytes, RTU frame, sum, `15`. The
  length counts what is between header and sum. If the client sends serial 0, answer with our own: ha-solarman learns it
  from there. Ours is `0x80000000 | last four MAC bytes`, because ha-solarman needs a number above 2^31.
- Functions 3 and 4, 1 to 125 registers. Everything else gets exception 1. Bad counts get exception 3. No inverter: `0B`.
  A refusal from the inverter is passed on with its own code.
- Unit 0 and 255 mean the inverter. Others are passed on.
- `Monitor` gets one guest seat. Guest and own reads take turns, so neither starves. A guest never changes what the poller
  thinks about the link.
- One thread, one `select`, at most 3 clients, 5 minutes idle limit. A new client replaces the one idle longest.
- `inverterNetwork 0` turns it off, `1` on. On at start.

**Done when:** the original client code of ha-solarman, and `pysolarmanv5` and `pymodbus`, read a simulated inverter
through the real library; split, joined, damaged and oversized frames are tested; writes never reach the inverter side.

## W2. Calculated values, history, Home Assistant
**Calculated once, in `derived.*`** (kW and kWh from the common values; battery 2 is added when present):

| Key | Rule | Unknown when |
|---|---|---|
| `grid_import_power`, `grid_export_power` | negative / positive part of grid power | grid unknown |
| `battery_charge_power`, `battery_discharge_power` | positive / negative part | no battery |
| `self_sufficiency` % | (home − import) / home today, 0 to 100 | home today < 0.1 kWh |
| `self_consumption` % | (solar − export) / solar today, 0 to 100 | solar today < 0.1 kWh |
| `inverter_loss` W | solar − battery − inverter output, not below 0 | any part unknown |
| `battery_capacity` kWh | `066B` Ah × voltage × health; 51.2 V if protocol `1046` is 11 (BTS) | Ah is 0 or ≥ 10000 |
| `battery_reserve` % | 100 − `104D` | not read |
| `battery_minutes` | charging: to 100 %; discharging: to the reserve | under 50 W, or no capacity |
| `backup_minutes` | energy above 100 − `104E`, divided by home power | home under 50 W, or no capacity |
| `phase_imbalance` W | highest − lowest grid phase | not three phases |

**History:** 288 steps of 5 minutes, averages of solar, home, grid, battery and charge. About 3 KB. No clock needed: the
newest is now. Lost at restart until W5 stores it. The page asks one `History` interface, so W5 only adds a second source.

**Home Assistant:** device with maker, model, serial number, firmware and link; `binary_sensor` for *inverter answers* and
*fault*; the calculated values; fix for the timed hours. **Keys and unique ids that exist today do not change.** A guide
with the Energy dashboard settings, a flow card and three automations.

**Done when:** every formula has tests at its edges; existing ids are compared with a saved list.

## W3. Web page
The start page of the logger, instead of a list of numbers. OpenBeken's own page stays one click away.

Shapes and numbers, hardly any sentences. From top to bottom:
1. **Condition:** one line. "All good" and a few readings, or what is wrong.
2. **Now:** a band from what supplies to what takes. Its thickness is the power, its side is the direction.
3. **Battery:** charge with the reserve hatched, energy, backup time; gauges for temperature, health and cycles.
4. **Today:** source and consumed by, as two bars.
5. **Last 24 hours:** solar and home with their peaks marked; grid and battery on request; charge below.
6. **All values**, searchable, and **Logger**, with the inverter model: automatic, or fixed by the owner.
7. **Control** (W4), hidden until switched on. Not on the page yet.

One file, `firmware/openbeken/web/solar.html`, compressed at build time, served with `http_setup_gz`. No outside files, no
frameworks, under 20 KB compressed. Dark and light. Works at 360 px. Never relies on colour alone. It adapts: no battery, no
battery card; one phase, no comparison; an inverter with only a table shows the table. When data stops, it says since when
and greys out.

**Done when:** it works in a browser against a simulated logger in eight situations (day, night, charging, no battery, fault,
offline, unknown inverter, table only), with screenshots.

## W4. Control
Reuses the logic and tests of sofarsolar-mqtt, with its owner's permission. The rules are in
[Battery control](battery-control.md). **Off until the owner turns it on. No write on the real inverter without a separate
go-ahead.**

- A write is its own type, not a function code. It can only be made by one class, which knows the few allowed blocks and
  their limits. Any other address cannot be expressed.
- Modes: `monitor` (writes nothing, the default), `auto`, `battery_saver`, `charge`, `standby`.
- At start the wanted values are compared with what the inverter holds. Equal means no write.
- Refused unless the inverter is a recognised Sofar G3, online, and in passive mode.
- Every write is counted and shown. More than 20 in an hour, or 200 in a day, stops control and says so.
- Modbus TCP stays read only. A second writer would fight with this one.

**Steps on the real inverter, each with a go-ahead:** `standby`, which equals what it holds now, so nothing should be
written; then `charge` 300 W for two minutes and back; then a day of `battery_saver`.

**Done when:** all original test cases pass here too, plus a simulated inverter that ignores, refuses, delays and loses
writes; a test proves that no other address can be written.

## W5. The 8 MB flash chip
The logger has a second flash chip, a BoyaMicro 25Q64, that OpenBeken does not use. It sits on the pins of the module's
hardware SPI port: clock GPIO4, data out GPIO12, data in GPIO7, select GPIO5. GPIO23 must stay high.

**Nobody has read it yet, and stock firmware probably keeps its offline history there** (guess, from texts in its code). So:

1. **Read only first.** Show the chip's id, and offer its whole contents for download over Wi-Fi. No code for erasing or
   programming is in this build.
2. **Back it up**, twice, and compare. Look at what stock keeps there. After that, decide what may be overwritten.
3. **Then use it,** in 6 MB, leaving the rest free:

| Use | Size |
|---|---|
| One record of 16 bytes every 5 minutes: time, solar, home, grid, battery, charge, state | 4.6 KB a day, **about 3.7 years** |
| Daily totals | tiny, kept for good |
| Events: faults, inverter on and off, restarts, and every control write (W4) | 256 KB ring |

What it gives: week, month and year charts on the web page, a CSV download, faults with their time, and history that survives
restarts and updates, without Home Assistant.

- A ring of 4 KB sectors, each with a sequence number and a checksum. A power cut costs at most the record being written.
- Records are collected and written once an hour. Each sector is erased about once every 4 years, so wear does not matter.
- Needs the real time: from the network, else from the inverter's clock. Without either, records are marked "time unknown".
- Settings and firmware updates stay in the internal flash: the bootloader cannot read this chip.

**Done when:** tests on a simulated chip cover power loss at every step, a full ring, damaged sectors and an unknown chip; and
going back to stock still works after we have written to it.

---

| Package | Status |
|---|---|
| W1 Modbus TCP | built; ha-solarman, pysolarmanv5 and pymodbus read a simulated inverter through it. Not on the logger yet |
| W2 Values and Home Assistant | built, not on the logger yet. Guide: [Home Assistant](home-assistant.md) |
| W3 Web page | second version, after the owner's review: condition strip, flow band, gauges, peaks on the chart. Layout checked by `tools/web_shots.py`. Not on the logger yet |
| W4 Control | built, off by default: modes, storage mode, MQTT, Home Assistant, console. Simulator only; a normal day of battery saver takes 1 write. The web page has no buttons for it yet |
| W5 8 MB flash chip | reading is built, not tried. Next: back it up |
