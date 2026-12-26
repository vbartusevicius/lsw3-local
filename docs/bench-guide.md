# Bench guide

The tools need macOS and Python 3.9 or newer, with nothing to install. Run them from the repository root.
Keep the logger disconnected from the inverter.

## Simulated inverter: no opening needed
Plug the logger's USB plug into the computer.

```sh
python3 tools/fake_inverter.py --seconds 900     # answer reads with invented values
python3 tools/fake_inverter.py --listen-only     # only show what the logger asks
```

The first request can take a few minutes. Writes are refused and logged. The values are invented, so keep the logger
offline or they could reach a Solarman account.

## Serial header: needs the board exposed

| Adapter | Logger |
|---|---|
| `GND` | `GND` |
| `TXD` | `RX` |
| `RXD` | `TX` |

1. **Check that the adapter's `TXD` is about 3.3 V.** 5 V can damage the module.
2. Leave the adapter's `VCC` disconnected. Power the logger through its own USB plug.
3. Keep the wires short, and plug the adapter in directly rather than through a dock.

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

**Restoring a backup has not been tested.**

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

None of them writes to flash.

## Reading firmware
```sh
docker build -t lsw3-re tools/re
docker run --rm -v "$PWD:/repo" -w /repo lsw3-re python tools/re/unpack_firmware.py LSW3_15_270A_1.53.bin app.dec
docker run --rm -v "$PWD:/repo" -w /repo lsw3-re python tools/re/disasm.py app.dec --base 0x1800C000 range 0x18023CC4 0x18023D06
```
Get the firmware from [solarman-firmwares](https://github.com/cvandesande/solarman-firmwares). Do not commit it.

## Check the tools
```sh
python3 -m unittest discover -s tests
```
No hardware needed. The tests include the safety refusals: no flash writes, no inverter writes, no menu programming.
