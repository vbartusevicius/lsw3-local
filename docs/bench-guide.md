# Bench guide

The tools need macOS and Python 3.9 or newer, with nothing to install. Run them from the repository root.
Keep the logger disconnected from the inverter while the box is open or wires are attached. To install and use the
firmware you do not need any of this: see the [user guide](user-guide.md).

## Simulated inverter: no opening needed
Plug the logger's USB plug into the computer.

```sh
python3 tools/fake_inverter.py --baud 9600                # for stock firmware
python3 tools/fake_inverter.py                            # for our firmware, 115200 baud like a real Sofar
python3 tools/fake_inverter.py --baud 9600 --listen-only  # only show what the logger asks
```

The first request can take a few minutes. Writes are refused and logged. The values are invented. Keep stock firmware
offline, and our firmware off your real MQTT broker, or they end up in your history.

## Serial header: needs the board exposed

| Adapter | Logger |
|---|---|
| `GND` | `GND` |
| `TXD` | `RX` |
| `RXD` | `TX` |

1. **Check that the adapter's `TXD` is about 3.3 V.** 5 V can damage the module.
2. Leave the adapter's `VCC` disconnected. Power the logger through its own USB plug.
3. Keep the wires short. A USB dock worked, but dropped out once; the tools check every write and can carry on.

The CH341T adapter used here (USB ID `1a86:5523`) needed WCH's macOS driver. It then appears as
`/dev/cu.wchusbserial…`. The logger shows up under the same prefix, with a longer number that is its **serial number**,
so remove it from anything you publish.

## Back up the flash
```sh
python3 tools/backup_flash.py /dev/cu.wchusbserialXXXX
```
Start it, then turn the logger's power off for 5 seconds and on again. It reads the flash twice, checks both reads
against the chip's checksum and saves them in `backups/`. It refuses to send write or erase commands.

It uses a RAM helper from [BK7231GUIFlashTool](https://github.com/openshwprojects/BK7231GUIFlashTool). The helper has
no stated licence, so the tool downloads it and checks its hash instead of shipping it here.

## Restore the flash
A full restore worked on the test logger: about 1 MB in one pass.

```sh
python3 tools/write_flash.py PORT selftest          # writes, checks and erases two unused sectors
python3 tools/write_flash.py PORT compare DUMP.bin  # writes nothing
python3 tools/write_flash.py PORT restore DUMP.bin  # writes only what differs, after asking
```
Each one waits for you to restart the logger. The tool keeps writing within 150 seconds of a restart, because the
watchdog acts after about 180. If it asks for another restart, it carries on where it stopped.

| Speed | Errors in 256 packets of 1 KB |
|---|---|
| 115200 | 0 |
| 230400 | 2 |
| 460800, the default | 44 to 60 retries per full read; every block is still checked |

These are for reading. Writing always runs at 115200.

## Other tools

| Tool | What it does |
|---|---|
| `tools/fake_inverter.py --model deye --trouble 25` | pretends to be another inverter, on a bad line |
| `tools/serial_log.py PORT` | records what the firmware prints; never sends anything |
| `tools/backup_spiflash.py LOGGER FILE.bin` | copies the second flash chip over Wi-Fi, with our firmware running |

None of these writes to flash. The scripts of finished experiments (watchdog timing, keep-alive from RAM, the bootloader menu
over USB, disassembling) are in the history, last in commit `f4ed69d`.

## Build and test the firmware
Needs Docker, git and Python 3.

```sh
firmware/openbeken/build.sh lsw3   # build/out/lsw3/OpenRDA5981_LSW3_YYYY.MM.DD.HHMM.bin
tools/check.sh                     # unit tests, web page in every situation, other websites kept out
tools/check.sh install             # installs the newest build in an emulator, with your backup from backups/
```
Install on a logger only if **all** of this passes. Even then, **it does not mean the firmware works on hardware.**

`check.sh tests` and `check.sh page` run one half. To look at the page yourself: `python3 tools/web_mock.py`, then open
`http://localhost:8080/?scene=day`. Pictures of every situation are in `build/reports/web`.

## Releases
Every push to `main` that changes more than documents is tested and built. If all passes, GitHub publishes a release with the
file, tagged with the time in UTC, such as `2026.12.27.1940`. The same version is shown on the logger's page and in Home
Assistant.

The install check needs your private backup, so GitHub cannot run it. **Run it before you push**: `tools/check.sh install`. Before a
released file goes on a logger, run it on exactly that file: `tools/check.sh install FILE.bin`. If it fails, delete the
release.

## Update from a terminal
```sh
curl --data-binary @FILE.bin http://LOGGER/api/ota
curl -X POST http://LOGGER/api/reboot
```
If the web page has a password, add `--user admin` to both; curl then asks for it.
It is offline for about 40 seconds. Do not cut the power during that time. Files made for other OpenBeken devices are
refused.

## When an inverter does not answer
The line test works over Wi-Fi, with the box closed. It can only send reads. Normal reading pauses until you resume it.

```sh
curl "http://LOGGER/inverter_test?baud=115200&function=3&start=0x400&count=50&time=3000"   # ask once
curl "http://LOGGER/inverter_test?baud=9600&time=15000"                                    # only listen
curl "http://LOGGER/inverter_test"                                                         # show the bytes
curl "http://LOGGER/inverter_test?resume=1"
```
Use it with battery control off. `time` starts a test, up to 600000 ms. Speeds go from 1200 to 921600. Values out of range are ignored without a message.
Try other speeds first: 115200, 9600, 19200, 38400, 57600 and 4800 are tried automatically, others are not.

## Update the inverter tables
Change the version in `tools/update_definitions.sh` and run it. It must report "0 differences", and then that ha-solarman's own
code can read and write through the logger's network server, with a simulated inverter.
