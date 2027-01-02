# Plan

Only what is still open. What works, and how well it was tried, is in the [README](../README.md#what-was-tried-and-what-was-not); what
was done, and when, in the [lab log](lab-log.md).

**Must** is what has to be true before anybody installs this on a sealed logger they need. Everything else is optional.

## Must
**Each write to a real inverter, and each step on a logger, needs the owner's go-ahead.**

1. **Run for days.** `2026.12.29.1834` ran 248106 s, almost 69 hours, without a restart, until it was updated. Before the fix it lasted about an hour at
   most. Wanted: a week.
2. **Survive lost Wi-Fi.** Switch the router off and on, several times. **Seen once:** the SDK took more than 10 s to connect,
   OpenBeken's main program waited for it, and the chip's watchdog restarted the logger. The watchdog is now fed for up to 140 s of such waiting: built,
   **not tried on a logger**. The main program still stands still for that time, and with it reading the inverter and battery control. Known gaps, never seen to fail: the SDK's Wi-Fi thread changes
   addresses and DHCP without lwIP's lock (`rda59xx_daemon.c`), the SDK unlinks timers outside it (`lwip_timeouts.c`), and OpenBeken
   starts its ping watchdog without it. A crash right after a loss of Wi-Fi would point there. Wraps that take the lock would close
   them, but they run while connecting: spare first.
3. **Lose nothing when MQTT is away**, with a real broker: an hour off, then on. Does everything arrive with its time? Is the chart
   back after a restart? How long do an erase and a snapshot hold up the main loop?
4. **Try every setting we offer on a real inverter, or hide it.**
   - export limit, for example 5000 W. Does the inverter's screen show 5000 W, or percent? Then off again
   - another mode, for example `self_use`, and back to `passive`
   - one rule of timing, changed by a minute and back, in passive mode; then the same with time of use. First **Read all rules**: does the
     inverter accept choosing a rule outside that mode, and does nothing else change?
   - a day of `battery_saver` with sun, counting the writes. A night took none
5. **Try the settings reset** with a press of 10 s, on a logger whose settings may go. The signals of the button are measured.
6. **The rest of the rescue over USB.** It [worked](lab-log.md) on the opened logger from a Mac, also after it was unplugged halfway. Still open, with the serial wires ready:
   - does a build that crashes at its start end up waiting? How long do the 7 starts take, if it hangs instead?
   - the original firmware sent this way
   - from Linux and from Windows.
   - Does the Nuvoton's restart, about every 4 minutes, leave a waiting logger waiting? It should: that start is a clean one, like plugging in
7. **Going back leaves nothing behind.** Does the stock firmware mind that the second flash chip is not empty any more? Until this is
   known, `inverterStorage clear` before going back. What is the stock data at `0xF4000`-`0xFDFFF` for, which OpenBeken overwrites?
   After going back, stock started and accepted an update; its cloud connection was not tried.

8. **First install on an `LSW3_15_MQTT_270A` logger.** The owner has a sealed one with 1.10. It should fit by
   [its code](stock-firmware.md#versions), but its bootloader was not seen and no way back was tried. The rescue in 6 only helps once our firmware runs on it, and its bootloader may differ.
9. **First install on an `LSW3_15_FFFF` logger with a USB plug**, a spare one whose owner is ready to open it. Ask for the exact version and a photo of the plug
   first. One with a COM plug needs photos of its board before anything else.

10. **The setup network may not start.** Seen once on the first start of a sealed `LSW3_32U_5406_1.0B` logger ([issue 1](https://github.com/vbartusevicius/lsw3-local/issues/1)); the cause is not known. The SDK can give up after 6 s,
    which OpenBeken does not notice. The logger now restarts once then, on the first start of a version only; after that the power has to be cut. Only tested with a simulated SDK. Worth offering upstream: `HAL_SetupWiFiOpenAccessPoint` should report it.
11. **`LSW3_32U_5406` and the DB9 plug:** it reads a Deye on one logger. Still open: going back, and whether the bootloader's rescue works through that plug.
12. **Values of a real Deye three-phase.** Its owner compared one, a SUN-20K-SG05LP3, in [issue 1](https://github.com/vbartusevicius/lsw3-local/issues/1): grid power matches
    the official meter. Still to compare: solar by day, and the battery once it is on. The values it
    showed wrongly are fixed after its data, and wait for a look at the real one. Power per phase can be 65,536 W wrong for up to 30 s when it changes
    sign, as its two words are read apart.

13. **Change a setting of a real Deye.** The owner in issue 1 already sets the most power sold with an ESP32, so that is a good first one.
    Built from Deye's document and tested with a simulated inverter only. Its owner has to agree to each step: first save what a slot already has plus or minus
    one percent, and compare with the display; then the work mode. Does it take one register at a time, and keep to its own limits above the ranges of small models?

14. **The message recorder on a real logger.** Built and simulated. Record for a day: does it reach back 2 hours, how much memory stays free, does a download disturb
    the readings? Then record while the fourth time of use rule of the Sofar is refused with error 3.

## Optional, best first
1. **Try network writes on a real inverter.** The setting is built and tested with a simulated one. Each step needs the owner's go-ahead: write a
   value the inverter already has, then make one real change from Home Assistant, then see that the battery mode goes to "Watch only".
2. **A passive timeout and an output limit.** Without a timeout, the inverter keeps the last battery limits for good when the logger
   dies. With one, the logger has to repeat them, which costs writes.
3. Week, month and year charts, and a CSV download. The data for them is saved already.
4. Offer the fixes to OpenBeken: MQTT's missing lock, one line for every RDA5981 board, and the seven patches. OpenBeken has no
   licence ([issue 191](https://github.com/openshwprojects/OpenBK7231T_App/issues/191), open since 2022). The owner decided on
   2026-12-27 to publish builds anyway.
5. Common values, and later settings, for more inverters. Each needs an owner who can compare.
6. [Battery saver for any inverter](#battery-saver-for-any-inverter), once its settings work on a real one of that family.
7. The other settings [below](#more-settings).
8. **The reading interval of 1 second on a real inverter.** Built and simulated. How often does the inverter renew its values, does it refuse or miss more reads, and
   does Wi-Fi keep up?

## Battery saver for any inverter
Today it needs an inverter whose battery can be told a window of power, as a Sofar G3 can. For others the decisions are shared, and a profile only says how its inverter does
three things. [How it works](battery-control.md#battery-saver-without-a-window). Built and simulated; no profile of a real inverter has it yet.

| State | The inverter is told | When |
|---|---|---|
| Normal | its usual rules | saver off |
| Hold | charge from the sun, do not discharge while the grid is there | charge is above the floor |
| Top up | charge from the grid, up to the target | from the floor up to the target |

- **The inverter does the quick part.** The logger writes only when the state changes, with the limits it has now, and does not steer power all the time.
- **Hold must still let the battery supply the home in an outage.** Otherwise it defeats its purpose.
- **Top up must end by itself** if the logger dies: the inverter needs a target of its own.

Steps, each one usable alone:
1. The page: it shows a Sofar's modes, and the button for its passive mode, to every family with battery control. They must come from the profile, too, and so must the fields: without a window only battery saver, floor, target and power.
2. Deye. **Guess:** raise the charge of its time of use slots to hold, and let a slot charge from the grid to top up. Setting the discharge current to 0 may also
   block the battery in an outage. First ask its owner, and read the document: does the charge of a slot count without the grid?
3. Until owners of that family have reported that it works, the page shows it under **Experimental**, closed and off. An owner can turn it on after reading:
   - **what it does:** the three states in plain words, and which settings of the inverter it changes, with their present values
   - **the risks:** nobody has tried it on this family; the battery may not supply the home in an outage, or may charge from the grid at a high price; if the logger dies,
     the last state stays; every change wears the inverter's memory a little. And how to get back: turn it off, and which settings to look at on the inverter's display
   - **what to try:** hold, top up, the grid cut off during both, the logger unplugged
   - **"It works" and "It does not work":** both open a new issue on GitHub with the model, its software version, the logger's version and the last result filled in. No
     serial number, address or name. Nothing is sent by the logger itself: the owner sees the text in the browser and sends it.

   Whether a family is experimental is one word in its profile. The same section can later hold other things that are not proven. In Home Assistant its controls appear only once it is turned on here.

### Draft: sell an amount, then stop
Not to be built yet. "Sell 20 kWh at 15 kW, then stop" would be a fourth state, **Sell**, next to the three above. As far as known, a Deye has only the rate: its "maximum
sell power" is a limit in W, and nothing in it counts kWh. The logger would count.

| The owner gives | Example | Why |
|---|---|---|
| Energy | 20 kWh | where it ends |
| Rate | 15 kW | a limit, not a promise. At best 20 kWh take 1 h 20 min; longer if the battery, the inverter or the home's own use does not leave 15 kW |
| Lowest charge | 30 % | ends there, even if less was sold |
| Latest end | 21:00 | ends there, even if less was sold |

- **Counted** is what the inverter's own total of exported energy grew by since the start, so the sun is included. Its steps, often 0.1 kWh, are the accuracy.
- **It ends** at the first of: amount sold, lowest charge, latest end, the owner's stop, a setting changed by somebody else, or no readings for some minutes. After a restart of the
  logger it does not go on.
- **The lowest charge and the end must also be in the inverter.** If the logger dies, the inverter would go on selling with what it was told last. A family that cannot
  hold such a limit itself does not get this state.
- **Never above the grid operator's limit.** The rate can only be lower than the limit that is set in the inverter for it.
- **Few writes:** only at the start and at the end, never to steer in between.

| Family | Start | End | Known |
|---|---|---|---|
| Deye | keep the present values; then lowest charge in the time of use slots, sell power, work mode that sells first | the kept values back | **guess**: the registers are known, what they do together was not tried |
| Sofar | passive mode with a window that discharges | the window or mode from before | **guess**: the window limits the battery, not the sale, so the home's use comes off. It ends by itself only with a passive timeout |

It must bring back what was there before, also after a power cut in the middle. `StateSaver` does that for the other states.

Questions for the owner who asked:
1. Does "20 kWh" mean what the meter exports, or what leaves the battery?
2. Who starts it: a button, a time, or Home Assistant with the price? With Home Assistant an automation can do all of this today: set the sell power and the work mode, and set
   them back when the exported energy has grown by 20 kWh. It has no protection if Home Assistant or the logger stops.
3. Is the sell power used for something else, such as a fixed limit of the grid operator?

## Also seen in others
Not needed to replace the stock logger, so after everything above:

- **Modbus RTU over TCP**, for tools set up for the stock logger's "transparency" mode. Only if somebody needs it.
- **Being found by tools**, as the stock logger is, on UDP port 48899. Setting the address by hand works today.
- **Numbers for Prometheus**, as OpenDTU has. `/solar.json` and MQTT have the same values.

## More settings
From sofar-modbus 0.35, solax-modbus, evcc and sofarsolar-mqtt. "Now" was read from the real inverter.

| Registers | Setting | Now | Rule | Plan |
|---|---|---|---|---|
| `1184`-`1185` | passive timeout, and what follows it | 0 = never | both together | optional 2 |
| `1105`-`1106` | output limit in 0.1 % | off, 100 % | both together; not stored, so safe to repeat | optional 2 |
| `1044`-`105B` | battery cut-offs: 80 % on grid, 90 % off grid, 5 % buffer | | read, change, write back with a commit word; stored | later |
| `1110` = 6, `1144`-`1146` | generator mode, and the generator's power | | for a generator wired to the grid port. What it does on a normal grid is not documented | only for an owner with a generator |
| `1004`-`1009` | clock | | harmless | later |
| `1104`, `1029` | inverter on/off, backup output | | stops production, or cuts power to backup loads | no |
| `1035`-`1037`, `1045`-`104C`, grid codes | parallel mode, battery type and voltages, safety | | can damage or be illegal | **never** |

solax-modbus warns that most settings go to memory that wears out after about 100,000 writes.

## Small questions
- How does stock firmware find the speed, 115200 baud on a real inverter and 9600 with a computer?
- Are NET and COM the right way round? NET should flash together with READY: see [LEDs](leds.md).
- Where does module pin 9 go? How slow can the GPIO24 signal be?
- Swapping one inverter for another without any silence in between is not noticed at once.
