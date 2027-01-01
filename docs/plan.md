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
   - one rule of timing, changed by a minute and back, in passive mode; then the same with time of use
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
12. **Values of a real Deye three-phase.** One was read, with its battery off; nothing was compared with its display. Do the added ones read right, does `590` include a second battery, does a large import show above 32.7 kW, and are the fault
    names, battery health and limits, and the mode right? Power per phase in
    the details can be wrong by 65,536 W for up to 30 s when it changes sign, as its two words are read apart.

13. **Change a setting of a real Deye.** Built from Deye's document and tested with a simulated inverter only. Its owner has to agree to each step: first save what a slot already has plus or minus
    one percent, and compare with the display; then the work mode. Does it take one register at a time, and keep to its own limits above the ranges of small models?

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
6. Home Assistant entities for limits and schedules.
7. The other settings [below](#more-settings).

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
