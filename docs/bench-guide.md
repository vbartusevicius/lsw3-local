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

Use 115200 for any future write. Finish it within 3 minutes of a restart, or the watchdog may interrupt it.

## Other tests

| Tool | What it does |
|---|---|
| `tools/watchdog_test.py PORT` | times how long the logger runs without the keep-alive signal |
| `tools/keepalive_test.py PORT` | runs `firmware/keepalive` from RAM and flips GPIO24 every second |
| `tools/usb_menu_test.py` | tries to open the bootloader menu over USB; sends only a space and `G` |
| `tools/fake_inverter.py --model deye --trouble 25` | pretends to be another inverter, on a bad line |
| `tools/serial_log.py PORT` | records what the firmware prints; never sends anything |

None of these writes to flash.

## Reading firmware
```sh
docker build -t lsw3-re tools/re
docker run --rm -v "$PWD:/repo" -w /repo lsw3-re python tools/re/unpack_firmware.py firmware/original/LSW3_15_270A_1.53.bin app.dec
docker run --rm -v "$PWD:/repo" -w /repo lsw3-re python tools/re/disasm.py app.dec --base 0x1800C000 range 0x18023CC4 0x18023D06
```
Other versions are in [solarman-firmwares](https://github.com/cvandesande/solarman-firmwares).

## Check the tools
```sh
python3 -m unittest discover -s tests
```
No hardware needed. Run them in the `lsw3-tester` image as well, because some need tools that macOS lacks. They include
the safety refusals: no flash writes, no inverter writes, no menu programming.

## Build and test the firmware
```sh
firmware/openbeken/build.sh lsw3
docker build -t lsw3-tester firmware/tester
docker run --rm --network none -v "$PWD:/r:ro" lsw3-tester \
  python -B /r/firmware/tester/test_firmware.py install /r/build/out/lsw3/OpenRDA5981_LSW3_1.18.331.bin --flash /r/backups/DUMP.bin
```
`DUMP.bin` is your own backup. The tester only reads it. **A pass does not mean the firmware works on hardware.**

```sh
docker run --rm --network none -v "$PWD:/r:ro" -w /r lsw3-tester python -B -m unittest discover -s tests
```
Install only if **both** pass.

## Update from a terminal
```sh
curl --data-binary @build/out/lsw3/OpenRDA5981_LSW3_1.18.331.bin http://LOGGER/api/ota
curl -X POST http://LOGGER/api/reboot
```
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
Try other speeds first: 115200 and 9600 are tried automatically, others are not.

## Update the inverter tables
Change the version in `tools/update_definitions.sh` and run it. It must end with "0 differences".
