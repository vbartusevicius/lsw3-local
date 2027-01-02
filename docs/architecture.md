# How the inverter software is built

LSW-3 loggers are sold with many inverters, and inverter firmware differs too. So the part that knows inverters is a
small library of its own, and one inverter family is one class in it.

```
 web page   MQTT / Home Assistant   LEDs        firmware/openbeken/   OpenBeken driver and board files
        \            |             /
         \           |            /
                  Monitor                       firmware/inverter/    no OpenBeken, no chip, no operating system
                /         \
         Detector         Poller                both are an Activity: "what should be read next?"
                \         /
      ModbusClient       Profile                the wire            one inverter family
            |                 \
       SerialPort              SofarG3, Deye, SofarHydEs, Listed
                                  \
                                   Definition   generated tables: every value ha-solarman knows
```

| Part | Its one job |
|---|---|
| `Profile` | what one family is: how to recognise it, which registers to read, what they mean |
| `Detector` | reads every profile's fingerprint and accepts exactly one match |
| `Definition` | a table of values for one inverter: name, unit, registers, scale. Generated, not typed |
| `Details` | the values from that table that this inverter really has |
| `PollPlan` | turns the needed registers into as few reads as possible, and splits a read the inverter refuses |
| `Poller` | keeps the values of the detected inverter fresh, and drops them when they get old |
| `Monitor` | switches between detecting and polling; gives one seat to a request of another program, and one to the logger's own write |
| `ModbusClient` | one request at a time, never blocking; checks address, function, length and checksum |
| `RegisterStore` | the latest registers. What was not read is unknown, never zero |
| `Section` | how the inverter is set, as tables for the page. Each profile lists its own |
| `Setting` | one thing the owner may change: register, bits, range. Each profile lists its own |
| `Metric` | the list of things we publish, the same for every inverter |
| `derived` | values no inverter reports, such as self-sufficiency and time left; calculated once for everybody |
| `History` | the last 24 hours in 5-minute steps, in memory |
| `Recorder` | what is stored, and what MQTT still has to get; see [Storage](#storage) |
| `RecordLog` | a ring of records on a flash chip that survives a power cut at any moment |
| `MessageLog`, `message_text` | what is said on the inverter's line while the owner records it, and each message as JSON; see [Recorded messages](#recorded-messages) |
| `MessageListener` | the interface through which `ModbusClient` tells every question and answer, and who wanted it |
| `snapshot` | all known registers of one moment, packed |
| `FlashChip` | the interface the board or a test fills in |
| `publish`, `web` | JSON for MQTT, Home Assistant and the web page |
| `ControlWrite` | the few things that may be written, and nothing else: a `Setting`, or what the write class of a family makes, such as `SofarG3Write` |
| `Controls` | everything that can be changed, by the names that commands have; the one place that lists a family whose control needs a state, such as `SofarG3Control` |
| `BatteryPort` | how one family is told the battery power to stay within. A profile that has one gets battery control |
| `BatteryControl` | the battery modes; `BatterySaver` finds the window for one of them, `WritePolicy` decides when a write is really needed |
| `BatteryStates`, `StateSaver` | for inverters without such a window: a profile says which of its settings mean Hold and Top up, and the saver sets them and brings back what the owner had. Until the profile says `isTried()`, the page offers it under Experimental only |
| `InverterSettingControl` | changes a `Setting` of a profile, once, when the owner asks |
| `StorageModeControl`, `ExportLimitControl`, `ScheduleControl` | the same for what a Sofar G3 keeps in several registers; in its folder, with `schedule`: what is valid, and as text |
| `WriteTurn` | one writer at a time, and a limit of 20 an hour and 200 a day for what the logger writes by itself |
| `ReadingPace` | how often power is read: 1, 2, 5 or 10 seconds |
| `control_commands`, `control_settings`, `control_entities` | the settings by name, their JSON, and what Home Assistant is told |
| `LineTest` | asks one question at any speed and shows every byte that comes back, for finding faults |
| `SerialPort` | the interface the firmware or a test fills in |
| `modbus_pdu` | which requests of other programs may be passed on, what they write, and what their answer looks like |
| `GuestAccess` | the owner's setting for other programs: off, read only, or read and write, from everybody or one address |
| `gateway` | parses Modbus TCP and Solarman V5 requests and writes the answers; no sockets, no OpenBeken |
| `inverter_server` | the server loop: one thread, two listening sockets (502 and 8899), up to 3 clients; seats network requests as guests on the `Monitor`, which asks `GuestAccess`; compiled from the same source on device and host |
| `drv_inverter*` | the OpenBeken driver: serial port and MQTT, and `_web`, `_control`, `_net`, `_file`, `_storage`, `_messages` for the page, control, the server's port layer, stored settings, the recorder and the recorded messages |

Rules that keep it that way:
- **The logger itself can only write a `ControlWrite`**, made from a `Setting` or by the write class of a family. That class alone checks the
  values, so each of its functions refuses what is out of range. Only battery control and the four classes for the inverter's own settings make them, and only after the owner turned control on. `Monitor::takes` has the last word:
  a recognised inverter, and a write that its own profile lists.
- **What other programs write goes another way**: `inverter_server` to `Monitor::seatGuest`, as bytes. It is refused there unless the owner
  allowed it, sent once, never repeated, and never counted as ours. When it changes who decides over the battery
  (`Profile::steersBattery`), battery control stops writing.
- The library includes nothing from OpenBeken. The tests run exactly the code that runs on the logger.
- No memory is allocated. Nothing waits, except a few milliseconds for the second flash chip.
- Signs are the same everywhere: battery power is positive while charging, grid power is positive while exporting. A
  profile turns the inverter's own sign around if needed.
- Home Assistant keys in `metric.cpp` never change.

## Two kinds of values
- **Common values** (44 for Sofar G3): the same names, units and signs for every inverter that has them, checked every 5 to
  30 seconds. Today these are **Sofar G3 and the Deye three-phase 48 V hybrid**; all others have details only.
- **Details**: everything else in the inverter's table, including its settings. Names and signs follow
  ha-solarman. A power whose two words are read one after the other is put right when its sign changed in between. In Home Assistant they are marked "diagnostic".

Details of a second battery or an extra solar input appear once they show anything other than zero. The points of a grid curve or of the
wind table are settings, not measurements: they appear only while that function is on (`part_of_previous` in `tools/own_definitions/`).

Where they can be read: [Interfaces](interfaces.md).

### Calculated values
Calculated once, in `derived.cpp`, from the common values. Unknown when any part is unknown, but a second
battery that was not read is left out.

| Key | Rule | Also unknown when |
|---|---|---|
| `grid_import_power`, `grid_export_power` | negative / positive part of grid power | |
| `battery_charge_power`, `battery_discharge_power` | positive / negative part of battery power | |
| `self_sufficiency` % | (home - import) / home today, 0 to 100 | home today under 0.1 kWh |
| `self_consumption` % | (solar - export) / solar today, 0 to 100 | solar today under 0.1 kWh |
| `inverter_loss` W | solar - battery - inverter output, not below 0 | |
| `battery_capacity` kWh | rated Ah × voltage × health; rated voltage 51.2 V for BTS batteries | an implausible Ah, voltage or health; always on a Deye, and with it both times below |
| `battery_reserve` % | Sofar: 100 - discharge limit on the grid (`104D`). Deye: the charge at which it shuts down (`115`) | Deye: the battery is managed by its voltage |
| `battery_minutes` | charging: to 100 %; discharging: to the reserve | under 50 W |
| `backup_minutes` | energy above the off-grid limit (`104E`), divided by home power | home under 50 W |
| `phase_imbalance` W | highest - lowest grid phase | not three phases |

The tables come from [ha-solarman](https://github.com/davidrapan/ha-solarman) (MIT). `tools/update_definitions.sh`
generates them from a pinned version and then gives the same registers to ha-solarman's own code and to ours. Values must
be equal. Known, intended differences: we list every active fault instead of only "Problem", and show nothing where
ha-solarman fills in a default.

## Storage
On the logger's second flash chip, 8 MB, which the bootloader does not know. A damaged one costs the history, not the logger.

- **Raw registers are stored, not values.** Everything we publish can be calculated from them again, by the same code, also
  what a later version adds. The profile's id is stored with them.
- 1 MB holds the steps of the chart, 6 MB the snapshots, 1 MB the [recorded messages](#recorded-messages). Each is a ring of 4 KB sectors with rising numbers; the next sector is
  erased ahead of time, always anew after a start.
- Each record has its own checksums, the number of the start and the uptime. **The time is added later** when it was not
  known yet, and so is the mark that MQTT got it: flash can turn ones into zeros without erasing.
- A snapshot counts as delivered when the connection was up when it was taken, and had no error for 60 seconds. OpenBeken
  reports a message without confirmation after 30 to 35. One that was sent again counts as soon as nothing is unconfirmed.
- What MQTT missed is sent only when the connection has room for it and a live message. The network has 16 KB of memory for
  everything, so its buffers stay as OpenBeken has them.
- Time runs on the system timer from the last answer of the time server. OpenBeken's own seconds count the turns of a loop
  and fall behind.
- Three failed writes in a row, or a chip that is busy for 10 minutes, stop the recording, and the page says so.
- The chip's id must be `684017`. With another one, nothing is written.

### Recorded messages
Off until the owner presses Record. It only listens, so nothing on the line changes.

- Two rings: 576 KB for successful reads, 448 KB for everything else, so that the many reads do not push out what somebody looks for weeks later. Successful
  reads of other programs are with the other reads.
- In the simulation with a Sofar G3, the reads went back 2.4 hours, and there was room for 199 battery writes a day over 30 days.
- A read that fails in the same way again is counted, and told once an hour. A simulated night without an inverter took 44 entries for 30,747 questions.
- Reads wait in memory for up to a minute, and are lost when the power goes. The others are written within a second or two.
- A profile's `registerName()` and `valueName()` name what is no `Setting`.
- Nothing is hidden, also not the serial number: the owner decides who gets the log. The page says so beside the download.
- It needs 4 KB of free memory while it records.

## Detection
1. A profile can have a fingerprint: a few registers to read, and a check whether the answer can only be its family.
2. All of those are tried. **Exactly one must match.** With none or several, nothing is published: a wrong guess would
   look like real numbers. OpenBeken's page, `/index`, shows how each profile judged the inverter.
3. All this starts 20 seconds after power-on. It tries 115200 baud, then 9600, 19200, 38400, 57600 and 4800, up to about 15 seconds each.
   The speed belongs to the connection, not to the inverter family. Once an inverter has answered, a search tries the speed that worked
   and one other in turn. After a restart it begins with 115200 again.
4. When the inverter stops answering, detection starts again, so moving the logger to another inverter works.
5. Most families have no fingerprint we trust. Their owner chooses on the overview page or `/inverter_all`, or with the command
   `inverterProfile NAME`. `inverterProfile auto` goes back. The choice is kept in `/inverter.cfg`, and it stays when nothing
   answers. A damaged file, or a model the firmware does not know, means automatic.
6. A chosen model is read without checking it. **Writing still needs the inverter's own fingerprint to fit**: battery
   control does nothing for an owner who chose Sofar G3 for another inverter.

| Recognised by itself | How |
|---|---|
| Sofar G3, HYD 3PH and EP, KTL-X G3, ZCS Azzurro three-phase | serial number at `0x0445`, possible state at `0x0404` |
| Sofar HYD-ES | serial number at input register `0x2002` starting with `SM1E` or `ZM1E` |
| Deye string, micro, single-phase and three-phase hybrid, low and high voltage | known device type at `0`, serial number at `3` |

**Deye three-phase** also has 217 values from Deye's own document, V105.4, that ha-solarman does not have: `tools/own_definitions/deye_p3.yaml`, which also says
what was left out. Registers from 1000 up are not read: V104 and V105 of the document give them different meanings. One real Deye was read ([issue 1](https://github.com/vbartusevicius/lsw3-local/issues/1)), but its values were not compared with its display yet.
Names of faults and warnings come from Deye's V104.1, chapter 5.5; V105.4 has none. Fault codes are only shown while the inverter says "Fault", warnings always. Health and the limits for
charging and discharging are what the battery reports, and left out while it reports nothing. None of this was seen on a real Deye yet.

Inverter firmware differs inside a family too. If the inverter refuses a read for details, it is split into smaller ones, and
only the values of a refused part disappear. A block of common values gets one shorter try, and is dropped after 3 refusals.

**Sofar ME3000SP** has to be chosen by hand: `sofar-hybrid`, shown as "sofar hybrid, variant 1", the table ha-solarman
[lists for it](https://github.com/davidrapan/ha-solarman/wiki/Supported-Devices). Variant 2 would show its battery voltage ten times too high. It gives details only, no
battery control: it is controlled with Modbus function `42`, which neither we nor our network server send. Not tried on a real one. Owners report loggers with
`LSW3_15_FFFF`; which plug they have is not known.

A serial number alone is not enough. Sofar used the same first letters for older inverters with other registers, so the
place where the number is found matters more.

## Rescue
A closed logger whose new firmware does not start should be repairable over its USB plug. `lsw3_rescue.c` counts the starts of each
version, before OpenBeken starts:

1. A version is **proven** once it has had Wi-Fi or, as far as OpenBeken knows, its own network for 90 s without a break: long enough to update it over the web. After that
   nothing is written any more.
2. After 6 starts that did not get that far, the 7th sets a [marker](stock-firmware.md#hi-flying-menu-opens-over-usb) in the boot settings. OpenBeken's safe
   mode comes earlier, but only for a start that fails within 5 s.
3. If the 7th start fails too, the bootloader waits for an app over USB. If it works, the marker is cleared.

A good update never touches the boot settings for this. The record is in the last sector of the staging area, `0x1817F000`, one page for each event.

**It does not help** if the app fails before `mbed_main()`, if it runs well for 90 s and fails later, or for firmware that was not made with this.
Cutting the power 7 times before a new version is proven counts as failing, too, or 6 times if it restarted itself because its own network did not start. A version that runs on without any network is not proven, but
does not restart by itself either. If its own network does not start, a logger restarts once, and only on the first start of a version: more often could
lead to the 7th start, which is bad for a logger whose plug no app was ever sent through.

## Who may ask the web server
`lsw3_guard.c` judges every request before OpenBeken's web server reads it, through a linker `--wrap` on
`HTTP_ProcessPacket`. A browser always says that it is one, and a page cannot lie about where it comes from. So:

1. The headers must be complete and unambiguous. If they arrive in parts, it waits up to 3 seconds for the rest.
2. An `Origin` that is not the logger is refused, always.
3. Anything that is not a browser is allowed.
4. A browser has to use a name that cannot belong to a website, against names that suddenly point into your home.
5. A list of pages that only show something may be opened from anywhere, without a query. Everything else needs an `Origin`
   or `Referer` of the logger. A new page that changes something needs nothing; a new page to bookmark goes into the list.

While the logger's own open setup network is on, only rules 1 and 2 count.

`build.sh` stops when one of our wraps is missing from the firmware, because the linker says nothing about that. Patch 0007
lets `board.mk` choose the headers of every page: no other website may show ours in a frame. `tests/browser_guard.py` checks
all this with real browsers.

## Add an inverter
1. Best: add it to ha-solarman, then update the pinned version here. It can then be chosen by hand. Values that only a maker's own document has go into
   `tools/own_definitions/`, in the same format and under the same file name.
2. To recognise it by itself, add a profile with a fingerprint, as in `profiles/sofar_hyd_es/`, in a folder of its own, and list it in
   `profiles.cpp`. Every family has the same files: `profile.*`, and `sections.cpp` if it shows how it is set.
3. To give it common values, add blocks and sensors, as in `profiles/deye/profile.cpp`.
4. If the logger may tell its battery a window, give the profile a `BatteryPort` in `battery()`, accept its write in `takes`, and say in `steersBattery` which registers decide over the battery. Without that, the
   logger does not notice when another program takes over.
   If it cannot, but some of its settings have the same effect, give the profile `BatteryStates` in `batteryStates()`: the keys, up to 16, their values for Hold and Top up, and `judge()`, whether the battery is there and managed by its charge. See `profiles/deye/battery.cpp`. Read the rules in
   `control/battery_states.h` first: the battery must still supply the home in an outage, and topping up must end by itself. It is an experiment, which the owner has to turn on and which the page explains, until `isTried()` says that owners have seen it work.
5. Add a simulated inverter to `firmware/inverter/tests/test_inverter.cpp`.
6. Say "untested" in its name until someone has seen it work with a real inverter.

### Add a section or a setting to one that is there
Nothing outside the profile changes: the page draws what it gets, in a drawer of any name.

- **A section**: a function that reads the registers and writes rows, and a line in the profile's `Section` table. See `profiles/deye/sections.cpp`. It
  opens nothing while the registers are unknown. A row that starts with a `DaySlot` is a part of the day: the page draws those as a bar over 24 hours.
- **A setting**: a line in the profile's `Setting` table, and `.with("its_key")` on the cell that shows it. The page, the commands, the limits and reading back
  come with it, and so does the control in Home Assistant. Only with a source for the register and its range. The profile must read that register, or the setting never appears. At most 61 in one profile, 52 with a `BatteryPort`, or 55 with `BatteryStates`. The key `inverter_mode` belongs to the line that shows the mode.
  With `about`, one explanation per option, a choice says what each does; the mode then becomes cards.
  A number below zero needs only a lowest value below zero. One over two registers names their order, `HighFirst` or `LowFirst`.
  `tests/invented_brand.h` has all of these, and its test shows that a profile is enough.
- Something that only makes sense as several registers at once, like a rule of a Sofar, needs a write class in the folder of its profile, and `Profile::takes` to accept it.

## What LSW-3 loggers are used with
From public sources, not tested here:

Deye, Sofar, Solis, KSTAR, Afore, INVT, Chint, ZCS Azzurro and others. The 35 tables here cover 30 published definitions,
some with variants. **Only Sofar G3 has read a real inverter**, a HYD three-phase with software V120005.

- Solarman gives each inverter maker its own logger firmware. The number in the name says which: `270A` for this Sofar
  version, also in the newer `MQTT_270A` line, `1214` on a KSTAR logger, `FFFF` on many Sofar and Deye ones.
- Solarman lists 9600 baud as the default, and USB, RS485, RS232 and TTL versions of its stick loggers. This port was
  only tried on the **USB** version with an `HF-LPT230` module.
- The common local interface is Modbus wrapped in Solarman's own protocol on TCP port 8899. This firmware offers it too.

Sources: [ha-solarman](https://github.com/davidrapan/ha-solarman) (30 inverter definitions),
[homeassistant-solax-modbus](https://github.com/wills106/homeassistant-solax-modbus),
[Home Assistant Sofar](https://www.home-assistant.io/integrations/sofar),
[pysolarmanv5](https://github.com/jmccrohan/pysolarmanv5/issues/11),
[Solarman](https://www.solarmanpv.com/products/stick-logger/).
