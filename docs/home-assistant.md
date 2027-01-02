# Home Assistant

You need an MQTT broker, Home Assistant's [MQTT integration](https://www.home-assistant.io/integrations/mqtt/), and the
same broker entered in the logger ([Set up](user-guide.md#set-up)). In Home Assistant, nothing is set up by hand.

The YAML below was checked for correct syntax and entity names. It has not been run in Home Assistant. The entities were: a Home Assistant took all of a
simulated Sofar and a simulated Deye without an error. The pictures are from there, with simulated values.

## What appears by itself
One device, with the inverter's model and serial number. It takes about 6 minutes until everything is there.

<p align="center"><img alt="The device in Home Assistant: battery mode, and sensors such as battery charge and power" src="images/ha-device.png" width="560"></p>

| Group | Examples |
|---|---|
| Common values | Solar power, Home power, Grid power, Battery power, Battery charge, energy today and in total |
| Calculated values | Grid import power, Grid export power, Self-sufficiency today, Battery time left, Battery reserve |
| Yes/no sensors | "Inverter answers" and "Fault" |
| Details | everything else the inverter tells, marked "diagnostic" |
| The logger itself | Wi-Fi signal, how long it runs, free memory and why it started last, marked "diagnostic" |

- **Battery power** is positive while charging. **Grid power** is positive while **exporting**.
- **The named values, the cards and the Energy dashboard below need a Sofar G3 / HYD or a Deye three-phase 48 V hybrid.** Other
  inverters have only their details.
- You only get what your inverter tells. A Sofar G3 without a battery has no battery values. Battery reserve and the times
  calculated from it exist only for Sofar G3 / HYD. "Fault" exists for inverters that tell their state.
- When the inverter is silent, its values become unavailable. "Inverter answers" then says "Disconnected".

### Find the entity ids
Home Assistant makes the id from the device name and the entity name: "Solar power" becomes `sensor.NAME_solar_power`.
Open **Settings**, **Devices & services**, **MQTT**, then the device. Click a value, then the gear, to see its id.
**Replace `NAME` in all examples below.**

## Energy dashboard
**Settings**, **Dashboards**, **Energy**:

| Field | Entity |
|---|---|
| Grid: energy consumed from the grid | Grid import total |
| Grid: energy returned to the grid | Grid export total |
| Solar production | Solar total |
| Battery: energy charged into the battery | Battery charge total |
| Battery: energy discharged from the battery | Battery discharge total |

**Why not the "today" values?** They go back to zero every night. What was counted after the last reading before that is
lost. A total never goes back, so after a gap the next reading includes everything that was missed. Do not add both: the
energy would count twice.

Power sensors are optional. If you add Grid power and Battery power, set **Type of power measurement** to **Inverted**
for both. Home Assistant expects import and discharging to be positive
([sign conventions](https://www.home-assistant.io/docs/energy/faq/#power-measurement-sign-conventions)).

## Dashboard cards
Add a card, choose **Manual**, and paste.

### Flow card
This one needs [Power Flow Card Plus](https://github.com/flixlix/power-flow-card-plus), installed from HACS.
`invert_state` is needed twice, because the card expects the opposite signs
([its options](https://cards.flixlix.com/power-flow-card-plus/configuration)).

```yaml
type: custom:power-flow-card-plus
entities:
  grid:
    entity: sensor.NAME_grid_power
    invert_state: true
  solar:
    entity: sensor.NAME_solar_power
  battery:
    entity: sensor.NAME_battery_power
    invert_state: true
    state_of_charge: sensor.NAME_battery_charge
  home:
    entity: sensor.NAME_home_power
    override_state: true
```

`override_state` shows the home power from the inverter. Without a battery, remove the `battery` part.

### Built-in cards only
```yaml
type: vertical-stack
cards:
  - type: gauge
    entity: sensor.NAME_battery_charge
    severity: {green: 50, yellow: 25, red: 0}
  - type: grid
    columns: 2
    square: false
    cards:
      - {type: tile, entity: sensor.NAME_solar_power}
      - {type: tile, entity: sensor.NAME_home_power}
      - {type: tile, entity: sensor.NAME_grid_import_power}
      - {type: tile, entity: sensor.NAME_grid_export_power}
  - type: history-graph
    hours_to_show: 24
    entities:
      - sensor.NAME_solar_power
      - sensor.NAME_home_power
      - sensor.NAME_grid_power
      - sensor.NAME_battery_power
```

## Automations
Create an empty automation, choose **Edit in YAML**, and paste one. Replace `notify.MY_PHONE` with your phone's notify
entity. If your phone has none, use the action `notify.mobile_app_MY_PHONE` and remove `target`.

### Tell me about a fault
"Faults" lists the fault numbers on a Sofar G3 / HYD. On a Deye three-phase 48 V hybrid it has numbers and names, and warnings (`W31 Battery lost`), which do not turn
"Fault" on. For others, use a fixed text.

```yaml
alias: Inverter fault
triggers:
  - trigger: state
    entity_id: binary_sensor.NAME_fault
    to: "on"
actions:
  - action: notify.send_message
    target: {entity_id: notify.MY_PHONE}
    data: {message: "Inverter fault: {{ states('sensor.NAME_faults') }}"}
```

### Tell me when the inverter is silent for 2 hours in daytime
Some inverters switch off at night, so this starts to count at sunrise. "Unavailable" means the logger itself is gone.

```yaml
alias: Inverter silent
triggers:
  - trigger: state
    entity_id: binary_sensor.NAME_inverter_answers
    to: ["off", "unavailable"]
    for: "02:00:00"
  - trigger: sun
    event: sunrise
    offset: "02:05:00"
conditions:
  - condition: state
    entity_id: binary_sensor.NAME_inverter_answers
    state: ["off", "unavailable"]
    for: "02:00:00"
  - condition: sun
    after: sunrise
    after_offset: "02:00:00"
    before: sunset
actions:
  - action: notify.send_message
    target: {entity_id: notify.MY_PHONE}
    data: {message: "The inverter has not answered for 2 hours."}
```

### Use surplus solar power
Starts when more than 1500 W is exported for 10 minutes. It must not stop just because the export drops: the appliance
itself causes that. It stops when power comes from the grid or the battery for 5 minutes, or when the values are gone.

```yaml
alias: Appliance on surplus
triggers:
  - trigger: numeric_state
    entity_id: sensor.NAME_grid_export_power
    above: 1500
    for: "00:10:00"
    id: start
  - trigger: numeric_state
    entity_id:
      - sensor.NAME_grid_import_power
      - sensor.NAME_battery_discharge_power  # remove without a battery
    above: 200
    for: "00:05:00"
    id: stop
  - trigger: state
    entity_id: sensor.NAME_grid_export_power
    to: "unavailable"
    for: "00:10:00"
    id: stop
actions:
  - action: "switch.turn_{{ 'on' if trigger.id == 'start' else 'off' }}"
    target: {entity_id: switch.MY_APPLIANCE}
```

- Set 1500 above what the appliance uses. Choose one that may be cut off at any time, such as a water heater.
- If your battery sells to the grid on a timer, that starts it too.
- It also switches off an appliance that you turned on by hand.
- A restart of Home Assistant cancels the waiting times, so a stop can be missed. This is not a safety switch.

### Warn when the battery gets near its reserve
```yaml
alias: Battery near reserve
triggers:
  - trigger: template
    value_template: >-
      {{ has_value('sensor.NAME_battery_charge') and has_value('sensor.NAME_battery_reserve')
         and states('sensor.NAME_battery_charge') | float
             <= states('sensor.NAME_battery_reserve') | float + 5 }}
    for: "00:05:00"
actions:
  - action: notify.send_message
    target: {entity_id: notify.MY_PHONE}
    data: {message: "Battery at {{ states('sensor.NAME_battery_charge') }} %, close to its reserve."}
```

## After an outage
When the broker or Home Assistant was away, the entities continue with the present values.

- **Energy dashboard:** nothing is lost, because the totals in the logger went on. All that was missed is counted in the hour of the return.
- **Curves keep a gap.** The logger sends the missed values to the broker with their time, but an MQTT sensor in Home Assistant
  has no way to take a value from the past. They are for programs that store a time with each value, such as Telegraf with
  InfluxDB: subscribe to `CLIENT/inverter/history` and use `timestamp`. [What is in them](interfaces.md#what-mqtt-missed).
- If only Home Assistant was away and the broker was not, the logger does not notice, and sends nothing again.

## Other integrations at the same time
**MQTT alone is enough.** The logger can also be read over the network, for example by an integration you already use.
Each source makes its own device, so the same value appears twice. Use only one of them in the Energy dashboard.

| Integration | Settings | State |
|---|---|---|
| [ha-solarman](https://github.com/davidrapan/ha-solarman) | logger's address, port 8899, transport `tcp`; serial number empty or 0 if it asks | works |
| [Sofar](https://www.home-assistant.io/integrations/sofar/), part of Home Assistant | Modbus TCP, logger's address, port 502, unit 1 | **not tested** |

These ports have no password. Both integrations also offer switches or settings. These give an error and change nothing,
unless you [let other apps change settings](user-guide.md#read-from-another-tool-modbus-tcp-and-solarman-v5). ha-solarman's own code wrote to a
simulated inverter this way; a real one was not tried.

## If something is wrong

| What you see | What to do |
|---|---|
| The device does not appear | Open `http://LOGGER/`. It must show the inverter's values: nothing is announced before the inverter is recognised. Then check the broker under **Config**, **Configure MQTT**. Home Assistant must use the same broker, with discovery on and the prefix `homeassistant`. A restart of the logger announces everything again. |
| Some values are missing | Wait 5 minutes. What the inverter does not tell is never announced. |
| All values are unavailable | Look at "Inverter answers". "Disconnected": the inverter is off or silent. Unavailable too: the logger has no power, Wi-Fi or broker. |
| Values stop at night | Normal for inverters that switch off without sun. The totals continue in the morning. |
| The device is there twice after a rename | Home Assistant recognises the logger by its **full** name (**Config**, **Configure Names**). Changing it makes a new device. Put the old name back, or delete the old device in Home Assistant and correct the ids in your cards. |

To rename safely, do it in Home Assistant, not in the logger.

## Control
For a Sofar G3, and a Deye three-phase 48 V hybrid [further down](#controls-of-a-deye). **Only part of this was tried on a real inverter:** see [what was tried](../README.md#what-was-tried-and-what-was-not),
and read [Battery control](battery-control.md) first. Turn on **Inverter control** under
**Logger** on the logger's own page. These entities then appear, and disappear when it is turned off:

| Entity | Values |
|---|---|
| Battery mode | `monitor`, `auto`, `battery_saver`, `charge`, `standby` |
| Charge power | -20000 to 20000 W, negative discharges |
| Automatic limit | 100 to 20000 W |
| Battery saver maximum | up to 20000 W, not below the top-up power |
| Top up from, Top up to | in %. **The battery saver charges from the grid** from 60 % up to 85 %, unless you change it. "Top up from" 0 turns that off |
| Top-up power | 0 up to the battery saver maximum, 0 = from the sun only |
| Change storage mode | `self_use`, `time_of_use`, `timing`, `passive`, `peak_shaving`, `export_first`. **Written to the inverter at once** |
| Limit grid export | on, off |
| Grid export limit | 0 to 20000 W in steps of 100. A new value also turns the limit on. **Written to the inverter at once** |
| Most bought, Most sold (peak shaving) | 100 to 50000 W. If both are still 0, set them on the logger's page first. **Written to the inverter at once** |
| Timing, rule shown; Timing, rule | the rule number from 0, and [the rule as one line](interfaces.md#limits-and-schedules). Hidden until you enable them in Home Assistant |
| Time of use, rule shown; Time of use, rule | the same |
| Timing, rule 1 to 4; Time of use, rule 1 to 8 | read only, as the same line, once the inverter has shown them (**Read all rules** on the logger's page). Hidden until you enable them |
| Reading interval in seconds | `1`, `2`, `5`, `10`: how often power is read. Every inverter has this one |
| Battery control, Battery saver strategy, Passive timeout | what it is doing now |

<p align="center">
  <img alt="Controls of a Sofar in Home Assistant" src="images/ha-controls-sofar.png" width="280">
  <img alt="Controls of a Deye in Home Assistant" src="images/ha-controls-deye.png" width="280">
  <br><sub>A Sofar and a Deye. Home Assistant cuts long names; a click shows all</sub>
</p>

### Controls of a Deye
For a three-phase 48 V hybrid. They need the same switch, and appear and disappear in the same way. All are written to the inverter at once. **Not tried on a real Deye.**

| Entity | Values |
|---|---|
| Work mode | `Export first`, `Zero export to load`, `Zero export to CT` |
| Most power sold | 0 to 65535 W |
| Sells spare solar power, Time of use, Peak shaving from the grid / from the generator | on, off |
| Grid limit, Generator limit (peak shaving) | W |
| Days of time of use | weekdays, Monday is 1: `12345` |
| Start, battery, power and source of slots 1 to 6 | hidden until you enable them in Home Assistant |
| Last setting change | `waiting`, `done`, `refused`, `no_answer`, `cancelled` or `not_shown` |
| Battery mode, Top up from, Top up to, and what battery saver is doing | only while the [Experimental](user-guide.md#experimental) battery saver is turned on, on the logger's page |

Several commands sent at once are carried out one after the other. If one fails, those after it are dropped, because they may build on it. With a new setting, the old value is back after a moment if the inverter refused it.

### Good to know
When another app changes the battery through ports 502 or 8899, **Battery mode** goes to `monitor`. Only the logger's own page says that another app
did it.

Automations may change settings as often as you want. Each change is stored in the inverter's memory (EEPROM), which wears out after very many writes.
Send them without "retain": the broker repeats retained commands at every reconnect.
