# Local firmware for the Solarman LSW-3

Open firmware for the Solarman LSW-3 Wi-Fi stick logger: reads the inverter locally, publishes over MQTT with Home
Assistant discovery, and needs no cloud. It is [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App) with a
small addition for this logger. Battery control for Sofar G3 is built in, but **off until
you turn it on, and never tried on a real inverter**.

> **Early days: do not install this on a logger you need.** It runs on one test logger and reads one real inverter, since
> 2026-12-27. If a build ever fails to start, rescue needs the box opened.

![Antenna board with the Wi-Fi module](photos/antenna-board-module-side.jpg)

## Why
Newer Solarman firmware can close the local ports that Home Assistant integrations rely on. The LSW-3 is built around
a Wi-Fi module that can run other software, so it should not need replacing.

## Where it stands

| Question | Status |
|---|---|
| Install through the stock web page, without wires | Works, several times on one logger. **Not tried on a sealed one** |
| Update over the web | Works |
| Go back to the stock firmware over the web | Works |
| Restore a full backup over the serial header | Works, box open |
| Rescue a sealed logger whose firmware does not start | **Not possible yet** |
| Run without restarts | 7 hours 26 minutes with a simulated inverter |
| Detect and read the inverter | Works on one real Sofar HYD three-phase: 44 common values, 86 more. The owner compared values and they match |
| Other inverter families | 35 tables, checked against ha-solarman's code. Most have to be chosen by hand. **None tried on real hardware** |
| MQTT and Home Assistant | Works: the new device appeared in Home Assistant by itself |
| Control the battery | Built and tested against a simulated inverter. **Never tried on a real one.** Off by default |

## Does this apply to my logger?
Everything was measured on **one** unit: an LSW-3 with a USB plug, firmware `LSW3_15_270A_1.53`, and an
`HF-LPT230-0 U(2M)` module. Other LSW-3 versions, for example with a round RS485 connector, may differ. The LSW-5 is
different hardware.

## Documents
- [User guide](docs/user-guide.md): install, set up, read the values, go back to stock
- [Hardware](docs/hardware.md): boards, full pin map, watchdog, button
- [Stock firmware](docs/stock-firmware.md): memory layout, update format, bootloader
- [Inverter protocol](docs/inverter-protocol.md): what the logger asks, and how that maps to Home Assistant
- [Home Assistant](docs/home-assistant.md): Energy dashboard, cards, automations
- [Features plan](docs/features-plan.md): what is being built, and what can be written to the inverter
- [LEDs](docs/leds.md): what they mean
- [Architecture](docs/architecture.md): how inverters are detected and read, and how to add one
- [Battery control](docs/battery-control.md): design for charge and discharge modes, not built yet
- [Bench guide](docs/bench-guide.md): wiring, backup, simulated inverter, building, line test
- [Plan](docs/plan.md): firmware base, requirements, open questions
- [Lab log](docs/lab-log.md): what was tried, and when
- [AGENTS.md](AGENTS.md): purpose, structure and rules for anyone changing the code

## Safety
- Keep the logger off the inverter while the box is open or wires are attached.
- Use **3.3 V** serial signals only.
- Make and check a backup before writing anything. Restoring a full one needs the serial header, so an open box.
- Keep flash dumps private: they can hold Wi-Fi passwords and device keys. `backups/` is ignored by Git.
- Never choose "erase" or "unlock" on the Nuvoton chip. There is no copy of its program.

## Licence
[MIT](LICENSE), with two exceptions:
- `firmware/inverter/definitions/` is generated from ha-solarman, also MIT, © its authors.
- `firmware/original/` holds one stock update file, for going back. It is **Solarman's software**, not ours, and the MIT
  licence does not cover it.

This project is not affiliated with Solarman, Hi-Flying, Sofar or Deye.
