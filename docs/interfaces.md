# Interfaces

What the firmware offers besides OpenBeken's own pages and commands. `LOGGER` is its address, `CLIENT` its MQTT client id.

## Signs and missing values
Battery power is positive while charging, grid power while exporting. A value that was not read is left out, never zero.

## Web

| Address | What |
|---|---|
| `GET /` | goes to `/solar` once Wi-Fi is connected; OpenBeken's own page before that |
| `GET /solar` | the overview page |
| `GET /solar.json` | inverter, common and calculated values, facts about the logger |
| `GET /solar/history.json` | the last 24 hours: 288 steps of 5 minutes. After a restart it needs the time before the older ones are back |
| `GET /solar/details.json?from=N` | everything else, in parts; `next` is the following `from` |
| `GET /solar/restarts` | why the logger started, the last times, as text: see [below](#why-it-restarted) |
| `GET /solar/sections.json` | how the inverter is set, as the page shows it; and, while control is on, which of its [own settings](#settings-of-the-inverter) can be changed |
| `GET /solar/messages.json?ring=R&from=P` | the [recorded messages](#recorded-messages) |
| `POST /solar/messages?do=D` | `record` forgets the old ones and starts, `stop` keeps them, `delete`. Carried out within a second or two |
| `GET /solar/models.json` | supported models, and the chosen one |
| `POST /solar/model?use=ID` | choose a model, or `auto` |
| `POST /solar/model?interval=SECONDS` | read power every 1, 2, 5 or 10 seconds. `logger` of `/solar.json` has it as `power_interval` |
| `GET /solar/control.json` | battery control, same content as MQTT |
| `POST /solar/control?key=K&value=V` | one [control key](#control-keys) |
| `POST /solar/network?access=A` | what [other programs](#modbus-tcp-and-solarman-v5) may do: `off`, `read`, `write` or `write ADDRESS` |
| `GET /index` | OpenBeken's own page, with the common values and how each profile judged the inverter |
| `GET /inverter` | common values as JSON |
| `GET /inverter_all`, `POST /inverter_all?use=ID` | all values and the model, as a plain page |
| `GET /inverter_test` | [line test](bench-guide.md#when-an-inverter-does-not-answer): reads only |
| `GET /spiflash` | id of the second flash chip. With `?from=0&count=65536`: its contents, at most 64 KB at a time |
| `/ota`, `POST /api/ota` | update |

Every `POST /solar/...` needs the header `X-Requested-With: solar`. OpenBeken's web password, if set, covers all pages in
this table that the project adds. Which websites may ask is in
[Architecture](architecture.md#who-may-ask-the-web-server).

In safe mode, neither the inverter part nor `/spiflash` runs.

### Recorded messages
`ring` is `reads` for successful reads, or `notable` for everything else. `from` is empty for the oldest, `tail` for the newest ones, or `next` of the answer
before. Ask again at once while `more` is true. `next` is `null` while the chip is busy: wait a moment and ask the same again if `more` is true. `state` is `off`, `recording`, `busy`,
`failed` or `no_chip`.

| Member | Meaning |
|---|---|
| `b`, `u`, `t` | which start of the logger, seconds since then, and since 1970. `t` is missing while the time is unknown |
| `by` | `logger`, `web-page`, `mqtt` (also Home Assistant), `console`, or the address of another program |
| `is` | `ok`, `refused`, `no_answer`, `damaged`; or `started`, `found`, `lost`, `missed` with a `text` instead of the rest |
| `do`, `function`, `at`, `n` | `read`, `write` or `function`; the Modbus function, first register and how many |
| `name`, `value` | of the setting, when they are known |
| `error`, `ms` | Modbus exception of a refusal; how long the answer took |
| `times`, `until` | it stands for so many repeats of one that is listed already |
| `sent`, `got` | all bytes with their checksum. The inverter's serial number is among them |

### Why it restarted
`restart` in `logger` of `/solar.json` is one word. `/solar/restarts` has a line for each of the last starts, the newest last, with the
time, uptime and free memory of a second before. The numbers are places in the program, for whoever has the `OpenBeken.elf` of that
version.

| Word | Meaning |
|---|---|
| `power` | the power was off, another firmware ran before, or the button was held for about 5 s |
| `asked` | the web page, a command or an update asked for it |
| `button` | the button, held for about 1 s, or for 10 s or more |
| `network` | its own setup network did not start, so it tried once more with a restart. Only on the first start of a version |
| `crash` | the processor reported a fault |
| `halted` | the operating system or a library gave up |
| `stuck` | the main program stood still for 2 seconds or more, until the watchdog came |
| `unexplained` | none of these left a trace: the watchdog while interrupts were off, or a reset from outside. Before `2026.12.28.1200` also most crashes |

The last two also say `after`, how long after the last round of the main program the system's clock still ran, and `last`, where the
program was then. `code` of a crash is CFSR, HFSR and the address it wanted, as the ARM manual explains them; `trace` is what had
called it, the newest first.

In safe mode a crash and a stuck program leave no trace. The file is written only when settings were ever stored.

## MQTT

| Topic | Content |
|---|---|
| `CLIENT/inverter` | common and calculated values, every 10 s; every 1 or 2 s if power is [read that often](user-guide.md#reading-interval) |
| `CLIENT/inverter/0`, `/1`, ... | details, up to 12 per message |
| `CLIENT/inverter/history`, `/history/0`, `/history/1`, ... | [what MQTT missed](#what-mqtt-missed) |
| `CLIENT/inverter/control` | battery control, on every change and once a minute while it is on; once more when it is turned off |
| `CLIENT/inverter/settings` | the [settings of the inverter](#settings-of-the-inverter) by key, on every change and once a minute while control is on. Not for a Sofar |
| `CLIENT/inverter/rules` | for a Sofar: all rules of [timing and time of use](#limits-and-schedules) that the inverter has shown since the logger started or another program changed them, on every change and once a minute while control is on. null is one not seen yet |
| `CLIENT/inverter/logger` | the logger itself, once a minute: `signal` in dBm, `uptime` in seconds, `free_memory` in bytes, and `restart`, [why it started last](#why-it-restarted) |
| `CLIENT/inverter/set/KEY` | commands, one [control key](#control-keys) each. Listened to only while control is on. Up to 32 wait for their turn; what does not get one within 2 minutes is dropped, and so is what waits behind one that failed |

**Anyone who can publish to your broker can turn control on:** OpenBeken runs every console command sent to
`cmnd/CLIENT/COMMAND`, also `inverterControl` and `inverterNetwork`. Read from its code, not tried. Protect the broker with a password.

Home Assistant discovery is sent under OpenBeken's discovery prefix, one entity every 2 seconds.

### What MQTT missed
Sent after the connection is back, the oldest first, at most 4 messages a second and only after 10 seconds of live values. On
a slow connection fewer: live values go first. Each snapshot is one message like `CLIENT/inverter`, and then the details as in
`CLIENT/inverter/0`, `/1` and so on, with the same numbers. All of them also have:

| Key | Meaning |
|---|---|
| `timestamp` | when it was measured, in seconds since 1970, UTC |
| `age_s` | how long ago that was when it was sent |

- While the logger does not know the time, `timestamp` is left out and `age_s` is right all the same. Both are left out for values from
  before a restart, when the time was not known until then.
- Nothing is recorded while the inverter does not answer, or in the first minute after it was found.
- Live values count as delivered when the connection stays up without an error for a minute, and those sent again when the
  broker has confirmed them. So nothing is lost when the broker goes away unnoticed, but a snapshot can come twice, with the
  same `timestamp`.
- While no broker is set, snapshots are kept but not sent later.

### Keys of `control`

| Key | Values |
|---|---|
| `enabled`, `mode` and the six numbers | the settings |
| `modes`, `fields` | the battery modes and numbers that this inverter offers. Left out without battery control |
| `experimental` | `on` or `off`: whether the owner lets [battery saver without a window](battery-control.md#battery-saver-without-a-window) run where nobody has reported yet that it works. Left out where there is no such thing or it cannot work now |
| `storage_modes` | the modes of a Sofar G3 itself that `storage_mode` can be set to. Left out for others |
| `reading_interval` | seconds between two readings of power |
| `condition`, `text` | `off`, `monitoring`, `waiting`, `not_supported`, `not_recognised`, `not_passive`, `active`, `bringing_back` or `stopped`; and the same in words |
| `reason` | why it stopped: `refused`, `no_answer`, `too_many_writes`. Without a window also `setting_refused`, `setting_not_seen`, `cannot_bring_back`, `limits_do_not_fit`, `record_unusable`, `changed_meanwhile`, why it waits: `not_stored`, `too_many_writes`, and `still_changed` while control is off |
| `strategy` | battery saver only: `window`, `loop` or `topup`; without a window `hold` or `topup` |
| `taken_over` | `true` when another program changed the battery, so the logger only watches. Left out otherwise |
| `lowest`, `highest` | the battery window in W |
| `writes_hour`, `writes` | writes in the last hour, and since start |
| `passive_timeout_s`, `timeout_action` | read from the inverter; `standby` or `previous` |
| `storage_mode`, `storage_request` | the mode now; and `waiting`, `done`, `refused`, `no_answer` or `cancelled`. Schedules also have `not_shown`: taken, but not seen in the registers after 100 s |
| `export_limit_on`, `export_limit`, `export_request` | the export limit in the inverter, in W, left out while it is not known; and the same words |
| `refusal` | the error number (Modbus exception) of the last write that the inverter refused. Left out before the first |
| `setting`, `setting_request` | the [inverter's own setting](#settings-of-the-inverter) changed last, and the same words |
| `peak_shaving`, `timing`, `time_of_use`, `schedule_request` | what the inverter's modes go by, [as in the commands](#limits-and-schedules), left out while not known; and the same words |

## Control keys
The same on the web, over MQTT and in the console. What they do: [Battery control](battery-control.md).

| Key | Values | Default |
|---|---|---|
| `control` | `on`, `off`. Under `inverter/set/` only `off` works | `off` |
| `battery_mode` | `monitor`, `auto`, `battery_saver`, `charge`, `standby`. Without a window only the first and `battery_saver` | `monitor` |
| `charge_power` | -20000 to 20000 W, negative discharges | 0 |
| `auto_limit` | 100 to 20000 W | 16384 |
| `saver_max_power` | `top_up_power` to 20000 W: lower the top-up power first | 20000 |
| `charge_floor` | "Top up from", 0 to 95 %, 0 = never | 60 |
| `charge_target` | "Up to", at least 5 above the floor, at most 100 % | 85 |
| `top_up_power` | 0 to `saver_max_power` W, 0 = from the sun only | 2000 |
| `storage_mode` | `self_use`, `time_of_use`, `timing`, `passive`, `peak_shaving`, `export_first` | writes at once |
| `export_limit` | 0 to 20000 W in steps of 100. Also turns the limit on | writes at once |
| `export_limit_on` | `on`, `off`. `on` is refused while the limit is 0 W | writes at once |
| `reading_interval` | 1, 2, 5 or 10 seconds, for every inverter. The [same setting](user-guide.md#reading-interval) as on the page; nothing is written to the inverter | 5 |
| `experimental` | `on`, `off`. `on` only while control is on and the report has `experimental`. Both set the mode to `monitor`; `off` also brings back what battery saver changed. Counts only for this family of inverters | `off` |
| `forget_before` | `yes` gives up a record of [battery saver without a window](battery-control.md#battery-saver-without-a-window) that cannot be used, or, when the reason is `changed_meanwhile`, keeps what was changed and brings back the rest. Refused otherwise | |

### Settings of the inverter
For a **Deye three-phase 48 V** hybrid. The keys above from `battery_mode` to `export_limit_on` do nothing there, except `battery_mode`, `charge_floor` and `charge_target` once `experimental` is on; until then the `condition` of battery control is `not_supported` or `monitoring`. These do nothing on a Sofar. **Not tried on a real inverter.**

| Key | Values | Register |
|---|---|---|
| `inverter_mode` | `Export first`, `Zero export to load`, `Zero export to CT` | 142 |
| `sell_solar` | `Yes`, `No` | 145 |
| `sell_power` | 0 to 65535 W | 143 |
| `slots` | time of use: `On`, `Off` | 146, bit 0 |
| `slots_days` | its weekdays in order, at least one, Monday is 1: `12345` | 146, bits 1 to 7 |
| `slot1_time` to `slot6_time` | start, in steps of 5 minutes: `05:30` | 148 to 153 |
| `slot1_power` to `slot6_power` | 0 to 32000 W | 154 to 159 |
| `slot1_charge` to `slot6_charge` | 0 to 100 % | 166 to 171 |
| `slot1_source` to `slot6_source` | charges from `Solar`, `Grid`, `Generator` or `Grid, generator` | 172 to 177, bits 0 and 1 |
| `grid_shaving`, `gen_shaving` | peak shaving from the grid, from the generator: `On`, `Off` | 178, two bits each |
| `grid_shaving_power`, `gen_shaving_power` | 0 to 40000 W, 0 to 16000 W | 191, 190 |

`/solar/sections.json` has `sections`, each a title, a state and rows, and `settings`, those that can be changed. `saver` lists what an [experiment](#control-keys) changes, each with its `name`, what it is `now`, what you `had`, and its value for `hold` and `topup`; `advice` is what to set on the inverter first. A setting with a choice can have `about`,
one explanation per option. The row of a time slot ends with `{"from":0,"to":300,"level":80,"charges":true}`: minutes since midnight, and `level` is left out if
the inverter goes by voltage. `rules` has the lines below for `timing` (4) and `time_of_use` (8), in order; null is one that the
logger has not read since it started or another program changed them.

### Limits and schedules
One line each, exactly like this. What it means: [Battery control](battery-control.md#limits-and-schedules). All write at once.

| Key | Value | Example |
|---|---|---|
| `peak_shaving` | most bought, most sold, W | `5000 3000` |
| `peak_shaving_buy`, `peak_shaving_sell` | one of them, W | `5000` |
| `timing` | rule, then charging and discharging: on or off, times, W | `0 on 22:00-06:00 3000 off 18:00-21:30 2500` |
| `time_of_use` | rule, on or off, times, target %, W, first and last day, weekdays from 1 = Monday | `0 on 00:00-02:00 90 4000 10-01 02-28 12345` |
| `timing_slot`, `time_of_use_slot` | the rule to show, 0 to 3 and 0 to 7 | `1` |

A rule can be changed only while the inverter shows it: the page chooses it first. The page and Home Assistant's names count rules from 1.

## Console commands

| Command | What |
|---|---|
| `inverterProfile ID` | choose a model; `auto` goes back. Kept |
| `inverterInterval SECONDS` | read power every 1, 2, 5 or 10 seconds. Kept |
| `inverterNetwork off`, `read`, `write` or `write ADDRESS` | what other programs may do on [ports 502 and 8899](#modbus-tcp-and-solarman-v5). `0` and `1` mean `off` and `read`. Kept |
| `inverterStorage clear` | erases the stored history and the recorded messages. Takes minutes |
| `ntp_setServer ADDRESS` | OpenBeken's own: the time server. Kept |
| `inverterControl KEY VALUE` | one control key. Kept, except the inverter's mode, limits and schedules: these the inverter keeps |

## Modbus TCP and Solarman V5
Ports **502** and **8899**, read only unless the owner allows more, **without a password**, whatever the web password is. Both ports take both protocols:
`A5 .. .. 10` at the start is Solarman V5, `.. .. 00 00` is Modbus TCP.

| Setting | Functions passed on |
|---|---|
| `off` | none, the ports are closed |
| `read`, the default | `01` to `04` |
| `write` | also `05`, `06`, `0F`, `10`, `16` and `17` (hexadecimal), to any register, unchanged |
| `write ADDRESS` | the same, but only this IPv4 address may write. It can be faked, so it prevents mistakes, not attacks |

- Exceptions: `01` for a function that is not known or not allowed, `03` for a count that does not fit, `0B` when the inverter did not answer or
  is not found. A refusal from the inverter keeps its own code.
- With `write`, everything that the page changes **in the inverter** can be changed here, too: the registers are in the tables above and in
  [Battery control](battery-control.md). What the logger does itself, such as battery saver, has no register. That goes over MQTT.
- **A write is sent once.** After `0B` it may have been carried out or not. The stock firmware would send it again.
- Unit 0 and 255 mean the inverter. Others are passed on.
- After a write without an answer, nothing is asked for a second, so that a late answer cannot be taken for another one.
- The setting cannot be changed during an update.
- Writes are not limited. `logger` of `/solar.json` has `access`, the words of the setting. After the first write, until the restart, it also has
  `outside`: `writes` in all, `writes_hour` (counts up to 20), and of the last one `age_s`, `function`, `start`, `count`, `from` and `result`:
  `waiting`, `confirmed`, `refused` or `unconfirmed`.
- At most 3 clients, closed after 5 minutes without a request. A fourth replaces the one idle longest.
- Solarman V5: an answer has the sequence and the serial number of the request. For serial number 0 it has the logger's own:
  `0x80000000` plus the last four bytes of the MAC address, because ha-solarman needs a number above 2^31.

## Files on the logger
The history is not a file: it is on the second flash chip, see [Architecture](architecture.md#storage).

`/inverter.cfg` keeps the chosen model, `/reading.cfg` the reading interval, `/battery.cfg` the control settings, `/before.cfg` and `/before2.cfg` what the owner had before [battery saver](battery-control.md#battery-saver-without-a-window) changed it, `/network.cfg` what other programs may do, `/messages.cfg` whether messages are recorded, `/restarts.txt` why it
restarted. A damaged file counts as "automatic", "off" and "read only".
