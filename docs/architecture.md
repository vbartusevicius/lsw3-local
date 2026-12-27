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
| `Monitor` | switches between detecting and polling |
| `ModbusClient` | one request at a time, never blocking; checks address, function, length and checksum |
| `RegisterStore` | the latest registers. What was not read is unknown, never zero |
| `Metric` | the list of things we publish, the same for every inverter |
| `publish` | JSON and Home Assistant messages |
| `LineTest` | asks one question at any speed and shows every byte that comes back, for finding faults |
| `SerialPort` | the interface the firmware or a test fills in |

Rules that keep it that way:
- **Writing is impossible, not just unused.** `FunctionCode` has only the two read functions.
- The library includes nothing from OpenBeken. The tests run exactly the code that runs on the logger.
- No memory is allocated and nothing waits.
- Signs are the same everywhere: battery power is positive while charging, grid power is positive while exporting. A
  profile turns the inverter's own sign around if needed.
- Home Assistant keys in `metric.cpp` never change.

## Two kinds of values
- **Common values** (44 for Sofar G3): the same names, units and signs for every inverter, checked every 5 to 30 seconds.
  They are on the main page and in the MQTT topic `CLIENT/inverter`.
- **Details**: everything else in the inverter's table, including settings, which are shown but cannot be changed. They
  are on the page `/inverter_all`, and in `CLIENT/inverter/0`, `/1` and so on. Names and signs follow ha-solarman. In
  Home Assistant they are marked "diagnostic".

Details of a second battery or an extra solar input appear once they show anything other than zero.

The tables come from [ha-solarman](https://github.com/davidrapan/ha-solarman) (MIT). `tools/update_definitions.sh`
generates them from a pinned version and then gives the same registers to ha-solarman's own code and to ours. Values must
be equal. Known, intended differences: we list every active fault instead of only "Problem", and show nothing where
ha-solarman fills in a default.

## Detection
1. A profile can have a fingerprint: a few registers to read, and a check whether the answer can only be its family.
2. All of those are tried. **Exactly one must match.** With none or several, nothing is published: a wrong guess would
   look like real numbers. The web page shows how each profile judged the inverter.
3. All this starts 20 seconds after power-on, at 115200 baud, then at 9600. The speed belongs to the connection, not to
   the inverter family.
4. When the inverter stops answering, detection starts again, so moving the logger to another inverter works.
5. Most families have no fingerprint we trust. Their owner chooses on `/inverter_all`, or with the command
   `inverterProfile NAME`. `inverterProfile auto` goes back.

| Recognised by itself | How |
|---|---|
| Sofar G3, HYD 3PH and EP, KTL-X G3, ZCS Azzurro three-phase | serial number at `0x0445`, possible state at `0x0404` |
| Sofar HYD-ES | serial number at input register `0x2002` starting with `SM1E` or `ZM1E` |
| Deye string, micro, single-phase and three-phase hybrid, low and high voltage | known device type at `0`, serial number at `3` |

Inverter firmware differs inside a family too. If a block is refused, it is read in smaller parts. If a part is refused
as well, only those values disappear.

A serial number alone is not enough. Sofar used the same first letters for older inverters with other registers, so the
place where the number is found matters more.

## Add an inverter
1. Best: add it to ha-solarman, then update the pinned version here. It can then be chosen by hand.
2. To recognise it by itself, add a profile with a fingerprint, as in `profiles/sofar_hyd_es.*`, and list it in
   `profiles.cpp`.
3. To give it common values, add blocks and sensors, as in `profiles/deye.cpp`.
4. Add a simulated inverter to `firmware/inverter/tests/test_inverter.cpp`.
5. Say "untested" in its name until someone has compared it with a real inverter.

## What LSW-3 loggers are used with
From public sources, not tested here:

Deye, Sofar, Solis, KSTAR, Afore, INVT, Chint, ZCS Azzurro and others. The 35 tables here cover 30 published definitions,
some with variants. **Only Sofar G3 has read a real inverter**, a HYD three-phase with software V120005.

- Solarman gives each inverter maker its own logger firmware. The number in the name says which: `270A` for this Sofar
  version, `1214` on a KSTAR logger, `FFFF` on many Sofar and Deye ones.
- Solarman lists 9600 baud as the default, and USB, RS485, RS232 and TTL versions of its stick loggers. This port was
  only tried on the **USB** version with an `HF-LPT230` module.
- The common local interface is Modbus wrapped in Solarman's own protocol on TCP port 8899. We do not offer it yet.

Sources: [ha-solarman](https://github.com/davidrapan/ha-solarman) (30 inverter definitions),
[homeassistant-solax-modbus](https://github.com/wills106/homeassistant-solax-modbus),
[Home Assistant Sofar](https://www.home-assistant.io/integrations/sofar),
[pysolarmanv5](https://github.com/jmccrohan/pysolarmanv5/issues/11),
[Solarman](https://www.solarmanpv.com/products/stick-logger/).
