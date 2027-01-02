<h1 align="center">lsw3-local</h1>

<p align="center">
  <b>Your solar inverter's data, straight from the Solarman LSW-3 Wi-Fi stick. No cloud.</b><br>
  Open firmware with its own web page, MQTT and Home Assistant. Installed over Wi-Fi, without opening the box.
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#update">Update</a> ·
  <a href="#go-back-to-the-original-firmware">Go back to the original</a> ·
  <a href="docs/user-guide.md">User guide</a> ·
  <a href="docs/home-assistant.md">Home Assistant</a> ·
  <a href="https://github.com/vbartusevicius/lsw3-local/releases">Releases</a>
</p>

<p align="center">
  <a href="https://github.com/vbartusevicius/lsw3-local/actions/workflows/firmware.yml"><img alt="Build and test status" src="https://github.com/vbartusevicius/lsw3-local/actions/workflows/firmware.yml/badge.svg"></a>
  <a href="LICENSE"><img alt="Licence: MIT" src="https://img.shields.io/badge/licence-MIT-blue"></a>
</p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/page-dark.png">
    <img alt="The logger's own web page: 4.2 kW from the sun flows to the home, the battery and the grid; the battery is at 65 %; totals for today" src="docs/images/page-light.png" width="840">
  </picture>
  <br><sub>The logger's own page, here with simulated values</sub>
</p>

> [!WARNING]
> **Early days: do not install this on a logger you need.** It runs on one opened test logger and has read one real
> inverter, a Sofar HYD three-phase. One owner installed it on a sealed logger, where it runs. If a build does not start, a
> [rescue over USB](docs/user-guide.md#rescue-over-usb) may help. It worked twice. Otherwise the box has to be opened.

## Why
Newer Solarman firmware can close the local port that Home Assistant integrations rely on. The stick itself is fine: inside
is an ordinary Wi-Fi module that can run other software.

- **Local.** The web page, MQTT and Home Assistant work without internet and without an account.
- **Home Assistant finds it by itself**, with 44 common values and 86 more on the Sofar.
- **It remembers.** Everything is saved on the stick. When MQTT was away, it gets what it missed, with the time.
- **Your other tools keep working.** ha-solarman and Modbus TCP programs can read through it, on ports 8899 and 502,
  and change settings if you allow it.
- **Reads only, unless you say otherwise.** Changing settings is off until you allow it: for the logger, which knows the
  Sofar G3, and separately for other programs.
- **There is a way back**, over the web, to the original firmware.

## Does it fit my logger?
All of these must be true:

- It is an **LSW-3**, best with a USB plug. With a COM (DB9) plug it was tried on one logger. The LSW-5 is different hardware.
- Its status page shows one of these firmware versions:

  | Version starts with | Does it fit? |
  |---|---|
  | **`LSW3_15_270A`** | Yes. It runs on a logger that came with 1.53. |
  | **`LSW3_15_MQTT_270A`** | It should, **but nobody has tried it yet**. Its code for updates matches 1.53's; its bootloader was not seen. |
  | **`LSW3_15_FFFF`** | The software matches, **but nobody has tried it yet**. Only with a USB plug: nobody has tried it with this version and a COM (DB9) plug. |
  | **`LSW3_32U_5406`** | It installs and runs on one sealed logger with a COM (DB9) plug that came with 1.0B. Its owner reports that it reads a Deye SUN-20K-SG05LP3. |
  | anything else | Not checked. Do not install. |

- For the full page and Home Assistant values: a **Sofar G3 / HYD**. Deye three-phase 48 V hybrids get them too. For
  others, [35 tables](docs/architecture.md) give a plain list of values. Tried on real hardware: the Sofar, and
  one Deye three-phase, whose values were not yet compared with its display.

## Install
Takes about 5 minutes. Nothing has to be opened.

1. **Download both files first.** You will be offline in step 2.
   - the new firmware, `OpenRDA5981_LSW3_….bin`, from [Releases](https://github.com/vbartusevicius/lsw3-local/releases)
     (if there is none yet, [build it](docs/bench-guide.md#build-and-test-the-firmware))
   - the original, [`LSW3_15_270A_1.53.bin`](firmware/original/LSW3_15_270A_1.53.bin), for the way back. If yours is an
     `LSW3_15_MQTT_270A` or `LSW3_15_FFFF`, read [which file to take](#which-original-for-other-versions) first
2. Join the logger's own Wi-Fi, `AP_` and a number. The password, if there is one, is on the sticker.
3. Open `http://10.10.100.254/iweb.html`. The usual login is `admin` / `admin`.
4. Under **Upgrade application**, choose the new firmware and press **Upload**. *Not* under "Upgrade customized webpage".
5. **Leave it plugged in for 2 minutes.** It restarts by itself.
6. Join the new Wi-Fi, `OpenRDA5981_` and a number, and open `http://192.168.4.1`.
7. **Config → Configure WiFi**: enter your 2.4 GHz network. Then **Config → Configure MQTT**: enter your broker.

Find the logger's new address in your router and open it. The inverter shows up about 20 seconds after start. Set a
password in **Config**: there is none by default, so anyone in your network can open the page.

## Update
Open `http://LOGGER/ota`, choose the new file, press **START OTA**, and wait about 40 seconds. Do not cut the power. Use only
files from this project: OpenBeken's own files for this chip do not fit this logger.

## Go back to the original firmware
Works from the web page, without wires. It was done on the test logger, which started the original firmware within 34
seconds.

1. **If you used battery control, undo it first.** The inverter keeps the last limits, also when the logger is gone.
   Do it while the inverter answers: at night the page may hide these settings. Choose **Automatic**, press **Apply** and wait for **Active**. Set the
   export limit and the schedules back if you changed them. Then press **Turn off** under **Logger**, **Inverter control**, and confirm. If the logger
   switched your inverter to passive mode, set the mode you had before on the inverter as well. Then erase the saved history with `inverterStorage clear` in
   OpenBeken's console and wait 5 minutes: nobody has tried yet whether the original firmware minds it.
2. Get [`LSW3_15_270A_1.53.bin`](firmware/original/LSW3_15_270A_1.53.bin) and check that it is complete:
   ```sh
   shasum -a 256 LSW3_15_270A_1.53.bin
   # db9301430f20cb3343caf0a0c8a391b4536db1866d1113a7f681da48eb8d8cd2
   ```
3. Open `http://LOGGER/ota`, choose that file and press **START OTA**. The page warns that the name does not match. That is
   expected.
4. **Leave it plugged in for 2 minutes.**
5. If it does not come back into your network, join its `AP_` Wi-Fi and set it up at `http://10.10.100.254`, as when it was new.

The serial number and factory data stay. **Not checked:** whether it reconnects to the Solarman cloud.

### Which original for other versions?
**No way back was tried on these loggers yet.** Get the file before you install, and keep it.

For **`LSW3_15_MQTT_270A`**, two files can be uploaded:

- `LSW3_15_MQTT_270A_1.22.bin` from [solarman-firmwares](https://github.com/cvandesande/solarman-firmwares) is from the same
  line as yours. It can [stop local access on port 8899](https://github.com/davidrapan/ha-solarman/issues/1262) until a setting is changed.
- `LSW3_15_270A_1.53.bin` is older and from the other line. It is the one that was tried, on a logger that came with it.

The `LSW3_15_MQTT_270A_1.10.bin` published there **is not an update file**, and `/ota` cannot install it as it is.

For **`LSW3_15_FFFF`**, take the file with your own version number. Solarman's update server had them in December 2026; the addresses are in
[this list](https://github.com/dasrecht/deye-firmware/issues/35). The five we looked at are valid update files.

For **`LSW3_32U_5406`**, an owner got `LSW3_32U_5406_1.0B.bin` from Solarman's update server. We do not have it and have not checked it.

<details>
<summary><strong>The web page does not open any more</strong></summary>

1. Unplug the logger for 10 seconds and plug it in again. Wait 2 minutes.
2. Look for a Wi-Fi network called `OpenRDA5981_…`. If it is there, the firmware runs, but could not join your network: go
   on at `http://192.168.4.1`, and from there to `/ota`.
3. Look at the [lights](docs/leds.md). Fast blinking READY means a problem that the firmware itself has noticed.
4. If there is no Wi-Fi network and no light flashes within 10 seconds, the firmware does not start. The box has to be opened, and the flash written
   over the [serial header](docs/bench-guide.md#serial-header-needs-the-board-exposed). That needs a backup of the same
   logger, made before. First try the [rescue over USB](docs/user-guide.md#rescue-over-usb): it worked twice on our test logger. The firmware that fails has to be a version that includes it. With a COM (DB9) plug this rescue was never tried.

A power cut while installing should not do harm: the bootloader starts again. This was tested for every step, but in an
emulator only.

</details>

## Change settings of the inverter
<p align="center">
  <img alt="Scrolling through the logger's page: power now, the last 24 hours, the inverter mode with its timing rules, and the logger's own settings" src="docs/images/tour.gif" width="720">
  <br><sub>The logger's own page, with simulated values. <a href="docs/battery-control.md#settings-of-other-inverters">A Deye</a> and <a href="docs/home-assistant.md#control">Home Assistant</a> look like this</sub>
</p>

Keep the battery for an outage, top it up between two levels, or charge with a fixed power. From the page, MQTT or Home
Assistant. The export limit and the inverter's own mode can be changed, too. It writes to the inverter as rarely as it can, because its memory may wear out.
All of this is for a Sofar G3. A Deye three-phase 48 V hybrid has its own settings instead.

> [!IMPORTANT]
> On a real inverter, **only charging with a fixed power, battery saver at night and the limits of peak shaving were tried**. The rest ran
> against a simulated one. Read
> [how it works](docs/battery-control.md) before you turn on Inverter control.

## How it works

```mermaid
flowchart LR
  I[Inverter] <-->|USB plug, Modbus| L[LSW-3 with this firmware]
  L --> W[Web page]
  L -->|MQTT| H[Home Assistant]
  L -->|ports 502 and 8899, read only by default| T[ha-solarman, Modbus tools]
```

It is [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App) plus a small part for this board and an inverter
library. The logger's own bootloader stays, and only the app is replaced. That is why the original web page can install it,
and why the original can come back.

<table>
  <tr>
    <td width="50%"><img alt="Antenna board with the Hi-Flying Wi-Fi module" src="photos/antenna-board-module-side.jpg"></td>
    <td width="50%"><img alt="USB board with the plug and the USB-to-serial chip" src="photos/usb-board.jpg"></td>
  </tr>
  <tr>
    <td align="center"><sub>The Wi-Fi module that runs the firmware</sub></td>
    <td align="center"><sub>The plug is real USB: the inverter sees a serial adapter</sub></td>
  </tr>
</table>

## What was tried, and what was not

| | Status |
|---|---|
| Install, update and go back over the web | works, on one opened logger |
| The same on a **sealed** logger | installing worked on one, `LSW3_32U_5406_1.0B` with a COM (DB9) plug. Update and going back **not tried** |
| Rescue a logger that does not start [over USB](docs/user-guide.md#rescue-over-usb) | worked twice, on the opened logger. On a sealed one **not tried** |
| Read a real Sofar HYD three-phase | works; the owner compared the values |
| Read a real Deye three-phase 48 V hybrid | works on one, reported by its owner; values **not yet compared** |
| Home Assistant finds the device | works |
| Longest run without a restart | almost 69 hours, on a real Sofar. Longer was **not tried** |
| Slow or lost Wi-Fi | with a simulated router only |
| Saved history | works on the logger's memory chip |
| Sending what MQTT missed | with a simulated broker only |
| Other inverters | tables checked against ha-solarman's code, none on real hardware |
| Battery control | charging with 2 kW worked on a real Sofar, and battery saver ran for a night without a write; the rest with a simulated inverter only |
| Battery saver on a Deye | **experimental**, with a simulated inverter only. Off until you turn it on |
| Settings the inverter keeps | peak shaving limits were written on a real Sofar and read back; mode, export limit, timing and time of use with a simulated inverter only |
| Reading through ports 502 and 8899 | both worked on a real Sofar; one program read it for 15 hours |
| Writing through ports 502 and 8899 | with a simulated inverter only |
| Restart and reset with the button | both restarts work; the settings reset was **not tried** on a logger |

The [lab log](docs/lab-log.md) says what was done, and when. Did you try it on your logger?
[Tell us how it went](https://github.com/vbartusevicius/lsw3-local/issues/new?template=test-report.yml), also when everything worked.

## Build it yourself
Needs Docker, git and Python 3.

```sh
firmware/openbeken/build.sh lsw3    # result: build/out/lsw3/OpenRDA5981_LSW3_….bin
```

Before a file goes on a logger, run `tools/check.sh` and `tools/check.sh install`: see the [bench guide](docs/bench-guide.md#build-and-test-the-firmware).

<details>
<summary><strong>All documents</strong></summary>

| For owners | For developers |
|---|---|
| [User guide](docs/user-guide.md) | [Rules and structure](AGENTS.md) |
| [Home Assistant](docs/home-assistant.md) | [Architecture, and adding an inverter](docs/architecture.md) |
| [What the lights mean](docs/leds.md) | [Bench guide](docs/bench-guide.md): wiring, backup, tests, releases |
| [Battery control](docs/battery-control.md) | [Interfaces](docs/interfaces.md): web, MQTT, console, Modbus |
| | [Hardware](docs/hardware.md), [stock firmware](docs/stock-firmware.md), [inverter protocol](docs/inverter-protocol.md) |
| | [Plan](docs/plan.md), [lab log](docs/lab-log.md) |

</details>

## If you open the box
- Keep the logger off the inverter while the box is open or wires are attached.
- Use **3.3 V** serial signals only.
- Make a backup before you write anything, and keep it private: it can hold your Wi-Fi password.
- Never choose "erase" or "unlock" on the Nuvoton chip. There is no copy of its program.

## Licence
[MIT](LICENSE), with two exceptions: `firmware/inverter/definitions/` is generated from ha-solarman, also MIT, © its
authors. `firmware/original/` is **Solarman's software**, kept here for the way back and not covered by the MIT licence.

This project is not affiliated with Solarman, Hi-Flying, Sofar or Deye.
