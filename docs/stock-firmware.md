# Stock firmware

Unit tested: `LSW3_15_270A_1.53`, SDK build `23-YZ (2021-09-13 13:56 2M)`. The app in its flash is byte-identical to
the published 1.53 file once unpacked (**measured**).

Addresses are as the chip sees them. Subtract `0x18000000` for the offset in a flash dump.

## Memory layout
From the vendor's 2 MB layout header, checked against this unit's bootloader and dump where possible.

| Address | Contents |
|---|---|
| `0x18001000` | bootloader, `HF-LPBX30-2MB Bootloader V3.0.10` |
| `0x18004000` | boot settings, including update flags |
| `0x18005000` to `0x1800BFFF` | chip and logger settings |
| **`0x1800C000`** | **app**, 736,176 bytes in 1.53, 800 KB maximum |
| `0x180D4000` | user data, 160 KB. Also scratch space for serial updates |
| `0x18100000` | web updates wait here until the bootloader installs them |
| `0x18180000` | web pages |

1 MB modules use a different layout, with updates at `0x1809F000`. Firmware built for those cannot update itself on
this logger without changes.

## Web update file
The page is `http://<logger>/iweb.html`. A file has a 256-byte header followed by the LZMA-compressed app.

| Offset | Contents |
|---|---|
| 0 | `HF-LPBX300 Image` |
| 16 | compressed length |
| 20 | checksum of everything from offset 24 to the end |
| 24 | type, `1` in every file seen |
| 28 | unpacked length |
| 32 | checksum of the unpacked app |

Both checksums use the CRC-32 polynomial with start value 0 and no final inversion. This matches every published file.

`firmware/tester/test_firmware.py` packs and checks these files. The stock 1.53 web page and this logger's bootloader
accept them (**measured**, several times).

## How an update is installed
From this unit's bootloader (**code**, run in an emulator, and working on the logger):

1. The running firmware stores the file at `0x18100000`. In the boot settings it writes that address at offset 20 and
   `0x0A0A55A0` at offset 12, then updates the checksum at offset 4, which covers offsets 8 to 127.
2. After a restart, the bootloader checks the file **before** erasing the app. A damaged file is ignored.
3. It unpacks the app to `0x1800C000`, checks it, and writes `0x0505AA50` at offset 12.
4. If power is lost while installing, it starts again on the next boot (emulator only).

Limits: 512 KB for the file (our firmware takes 508 KB and keeps the last sector for its [rescue record](architecture.md#rescue)), 800 KB for the app, and an LZMA dictionary of at most 64 KB.

A file with correct outer checksum but a wrong inner one would be tried forever, so check files with the tester.

## What it does with requests from the network
From the code of 1.53, not tried on the wire. Both of its network connections, with programs at home and with the cloud, lead to the same
place, `0x18019A80`. **It never looks at the Modbus function, so reads and writes of any register go to the inverter.**

| Comes in as | What it does |
|---|---|
| Solarman V5, frame type 2: what pysolarmanv5 and ha-solarman send | checks the frame's length, checksum and the logger's serial number. Then sends the Modbus bytes inside to the inverter unchanged (`0x18019E0E`) |
| Solarman V5, frame type 3 | the same, once |
| Solarman V5, frame types 4 and 5 | builds reads, and writes with function `06` or `10`, from a list |
| `AT+INVDATA=length,hex` | sends these bytes to the inverter (`0x18014C5C`) |

- It waits about 1 second for the answer. **Without one it sends a type 2 request a second time**, also a write.
- What the inverter answers is passed back unchanged. It has no list of allowed registers, no count of writes and no password here.
- Type 1 is about updates and was not followed further.

Version 1.22 is a gateway for Modbus TCP instead, once `SHWORKMODE` is 1 or 2: it adds the checksum and passes the request on, says
[issue 1262](https://github.com/davidrapan/ha-solarman/issues/1262). In "transparency" mode, 1.09 passed on everything as Modbus RTU
over TCP, but then the cloud got nothing
([solax-modbus](https://homeassistant-solax-modbus.readthedocs.io/en/latest/sofar-installation/)).

## Versions
- **The MQTT line** (`LSW3_15_MQTT_270A`, 1.10 and 1.22) starts at the same address as 1.53 and stores updates at the same place. In
  1.10, the functions that hand an update to the bootloader match those of 1.53, apart from logging (**code**, from the published files; never
  tried on such a logger, and its bootloader was not seen).
- **The general line** (`LSW3_15_FFFF`): 1.0.57, 1.0.65, 1.0.78, 1.0.96 and 1.0.99 were compared with 1.53 (**code**; never tried on such a logger). All are
  valid update files, 742 to 776 KB unpacked, for the same start and update address. The pin table is the same, byte for byte, and so are the GPIO24
  flip, the functions that read and set pins, and the set of pins that are driven. The hand-over to the bootloader is the same or differs only in
  error codes and logging. None has the `AT+YUMV` check. The bootloader of our 1.53 logger installs 1.0.65 in the emulator; whether it starts is not tested.
  A bootloader and a board of such a logger were not seen. An owner on [Elektroda](https://www.elektroda.pl/rtvforum/topic3913618.html) says that 1.0.96 is
  for a logger with a COM (DB9) plug, so the name does not tell which plug it has.
- **`LSW3_32U_5406_1.0B`**, with a COM (DB9) plug: our `2026.12.29.1909` was installed on a sealed one from its web page, and runs (reported by its owner, [issue 1](https://github.com/vbartusevicius/lsw3-local/issues/1)).
  Its published file, and that of 1.07, have the same format, update address and pin table as 1.53, and use the same serial port, UART1 (**code**).
  They set 9600 baud for normal work, and 115200 only while they update the inverter itself (**code**). Our firmware tries both, and reads a Deye at 9600 on that logger (reported).
- **`AT+YUMV`** exists only in the MQTT line. If it is on, the web page of 1.10 wants the MD5 of everything after the header at byte `0x68` of the
  header, and a version at `0x64` that is not older than its own. If they are wrong, it restarts without installing. Default settings turn it
  off (**code**). Our files have no MD5, and neither has the published 1.22 file.
- **The published 1.10 file is the bare app**, not a web update file: 785,312 bytes, without the `HF-LPBX300 Image` header. Packed with
  `test_firmware.py pack` it becomes 469,280 bytes, and the bootloader of our 1.53 logger installs it in the emulator. Whether it starts is not tested.
- **1.22** can stop local access on port 8899. `SHWORKMODE=2` reportedly brings it back as Modbus TCP
  ([ha-solarman issue 1262](https://github.com/davidrapan/ha-solarman/issues/1262), one logger).
- Keep a research unit offline so it does not update itself.

Published files: [cvandesande/solarman-firmwares](https://github.com/cvandesande/solarman-firmwares).

The 1.53 file is also in [`firmware/original`](../firmware/original/README.md), for going back over the web.

## Two ways in over serial

### Chip loader: works
Sending newlines at 921600 baud on the 3-pin header during power-up gives a `Boot >` prompt. It loads a program into
RAM and runs it. The backup and the restore use this.

### Hi-Flying menu: opens over USB
Opened once through the logger's own USB plug (**measured**), with the help of running firmware. Programming through it was not tried. The rest is from
this unit's bootloader (**code**):

- At start-up it listens briefly at 230400 baud for a **space**, on the 3-pin header *and* on the lines leading to the
  USB plug.
- It only listens if `nReload` (GPIO25) is low at that moment, but **holding the button does not keep it low**: the Nuvoton pulls it low
  [only after the button is let go](hardware.md#reset-button), for 5 s after a press of 10 s or more. The module has to start within these 5 s.
  It worked with a restart that our firmware was asked for over Wi-Fi beforehand. Without help from
  the firmware it did not open in two tries, and probably [never will](hardware.md#reset-button).
- The menu offers `B` clean settings, `S` program an app by XMODEM, `G` run the app.
- Firmware can also ask the bootloader to wait for an app over USB by setting byte `0x1A` of the boot settings to
  `0xA5`. At the next start it then asks for one by XMODEM at 230400 baud, without the button and without a time limit. With this logger's own
  bootloader this works in the emulator (`tools/check.sh rescue`): a whole app of up to 800 KB, damaged packets, and a second try after an interruption. On the logger (**measured**), it
  waits and asks every 1.325 s, and one wrong byte starts the old app. A whole app of 789 KB took 43.5 s. Unplugged at 55 %, it waited again, and a second transfer worked.
  **If the PC falls silent for about 2.6 s while the logger keeps its power, the bootloader clears the marker and starts the unfinished app** (emulator).
  A sealed logger would then be lost. Losing the power is harmless: it waits again. It answers a packet only after writing it to the flash.
- Our firmware sets that byte when a new version [fails to start](architecture.md#rescue), and `tools/rescue_usb.py` sends the app.

[HFeasy](https://github.com/ljalves/hfeasy) publishes the bootloader of the sister module HF-LPB130, `boards/lpb130/tools/bootloader_lpb130.bin`, also V3.0.10 but for 1 MB of flash.
From its code (**code**; the first point, the web installation and the end address were checked with this logger's own, in the emulator):

- `0xA5` is cleared only when the transfer has ended, so after an interruption it waits again. A byte that is no XMODEM header ends the waiting: the marker is cleared and the old app starts.
- The menu's `S` sets `0x5A` or `0x5B` instead. That only makes the menu say that the app is invalid. After an interruption the menu does **not** open by itself.
- Both write each 4 KB as they arrive, up to a fixed end address, and check nothing but XMODEM's own sums. The end address fits its 1 MB flash, `0x1809F000`: too low for our app.
  This logger's own takes 800 KB, the whole room for the app.
- It never touches the chip's watchdog.
- An installation from the web clears the marker.

The module maker describes the menu in its [guide](https://img.iceasy.com/product/product/files/202004/ff808081713f8038017152941ca200d1.pdf) (4.1): hold the button, reset, press space. The same guide (4.4) has a
way over Wi-Fi: an open network called `UPGRADE-AP`, the tool HFUpdate, and `nReload` low at the start. That name is in every stock app we have and not in the bootloader, so it needs a
working stock app.

This matters because the case is sealed. With the menu, a logger could be recovered without opening it, if there is also a way to open it
when the firmware does not start. The button alone has not opened it so far; see the [plan](plan.md).

## Useful addresses in the 1.53 app

| Address | What |
|---|---|
| `0x18019480` | GPIO24 flip, from a 1-second timer |
| `0x18023CC4` | button timer, every 50 ms |
| `0x1809EE8C` | pin table |
