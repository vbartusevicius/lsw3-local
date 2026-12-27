# Local firmware for the Solarman LSW-3

Research towards open firmware for the Solarman LSW-3 Wi-Fi stick logger: read the inverter locally, publish over
MQTT, and need no cloud.

> **Do not install this on a logger you need.** OpenBeken runs on one test logger, installed through the stock web page.
> It has only read a simulated inverter, never a real one. If a build ever fails to start, rescue needs the box opened.

![Antenna board with the Wi-Fi module](photos/antenna-board-module-side.jpg)

## Why
Newer Solarman firmware can close the local ports that Home Assistant integrations rely on. The LSW-3 is built around
a Wi-Fi module that can run other software, so it should not need replacing.

## Where it stands

| Question | Status |
|---|---|
| Identify the hardware and trace the pins | Done, a few pins left |
| Back up the full flash | Done: independent reads match the chip's own checksum |
| Run our own code on the logger | Done, from RAM only |
| Stop the watchdog restarting it | Done: 15 minutes without a restart |
| See what stock firmware asks the inverter | Done: 45 register blocks, all reads |
| Install through the stock web page | Done, on one logger |
| Restore the stock firmware over the serial header | Done |
| Go back to the stock firmware over the web | Done: it starts and asks for its inverter again |
| Recover a sealed logger over USB | Tried, not working yet |
| Firmware: a small [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App) variant | Starts, passes the watchdog, joins Wi-Fi and updates itself over the web |
| Detect and read the inverter | Works with a simulated Sofar G3 and Deye. **Not tried on a real inverter** |
| Other inverter families | 35 tables, checked against ha-solarman's code. Most have to be chosen by hand. **None tried on real hardware** |
| MQTT and Home Assistant | Messages checked with a test broker. **Not tried with Home Assistant** |
| Control the battery | Not started |

## Does this apply to my logger?
Everything was measured on **one** unit: an LSW-3 with a USB plug, firmware `LSW3_15_270A_1.53`, and an
`HF-LPT230-0 U(2M)` module. Other LSW-3 versions may differ. The LSW-5 is different hardware.

## Documents
- [Hardware](docs/hardware.md): boards, full pin map, watchdog, button
- [Stock firmware](docs/stock-firmware.md): memory layout, update format, bootloader
- [Inverter protocol](docs/inverter-protocol.md): what the logger asks, and how that maps to Home Assistant
- [Architecture](docs/architecture.md): how inverters are detected and read, and how to add one
- [LEDs](docs/leds.md): what they mean
- [Battery control](docs/battery-control.md): design for charge and discharge modes, not built yet
- [Bench guide](docs/bench-guide.md): wiring, backup, simulated inverter
- [Plan](docs/plan.md): firmware base, requirements, open questions
- [Lab log](docs/lab-log.md): what was tried, and when
- [AGENTS.md](AGENTS.md): purpose, structure and rules for anyone changing the code

## Safety
- Keep the logger off the inverter while working on it.
- Use **3.3 V** serial signals only.
- Make and check a backup before writing anything. Restoring a full one needs the serial header, so an open box.
- Keep flash dumps private: they can hold Wi-Fi passwords and device keys. `backups/` is ignored by Git.
- Never choose "erase" or "unlock" on the Nuvoton chip. There is no copy of its program.

## Licence
The inverter tables in `firmware/inverter/definitions` come from ha-solarman, MIT, © its authors. The rest is
[MIT](LICENSE). This project is not affiliated with Solarman, Hi-Flying or
Sofar. No vendor firmware is included.
