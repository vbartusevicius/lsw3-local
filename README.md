# Local firmware for the Solarman LSW-3

Research towards open firmware for the Solarman LSW-3 Wi-Fi stick logger: read the inverter locally, publish over
MQTT, and need no cloud.

> **There is no firmware to install yet.** Nothing here has written to a logger's flash. This repository holds the
> hardware map, what we learned about the stock firmware, and the bench tools.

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
| Write to flash and restore it | **Not tested** |
| Install through the stock web page | **Not tested** |
| Recover a sealed logger over USB | Tried, not working yet |
| Working firmware | Not started. Plan: a small [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App) variant |

## Does this apply to my logger?
Everything was measured on **one** unit: an LSW-3 with a USB plug, firmware `LSW3_15_270A_1.53`, and an
`HF-LPT230-0 U(2M)` module. Other LSW-3 versions may differ. The LSW-5 is different hardware.

## Documents
- [Hardware](docs/hardware.md): boards, full pin map, watchdog, button
- [Stock firmware](docs/stock-firmware.md): memory layout, update format, bootloader
- [Inverter protocol](docs/inverter-protocol.md): what the logger asks, and how that maps to Home Assistant
- [Bench guide](docs/bench-guide.md): wiring, backup, simulated inverter
- [Plan](docs/plan.md): firmware base, requirements, open questions
- [Lab log](docs/lab-log.md): what was tried, and when

## Safety
- Keep the logger off the inverter while working on it.
- Use **3.3 V** serial signals only.
- Make and check a backup before writing anything. Restoring one is still untested.
- Keep flash dumps private: they can hold Wi-Fi passwords and device keys. `backups/` is ignored by Git.
- Never choose "erase" or "unlock" on the Nuvoton chip. There is no copy of its program.

## Licence
[MIT](LICENSE). This project is not affiliated with Solarman, Hi-Flying or
Sofar. No vendor firmware is included.
