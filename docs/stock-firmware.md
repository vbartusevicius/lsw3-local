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

`firmware/tester/test_firmware.py` packs and checks these files. This logger's bootloader accepts them **in an
emulator**. Whether the stock web page accepts one is **not tested**.

## How an update is installed
From this unit's bootloader (**code**, and run in an emulator):

1. The running firmware stores the file at `0x18100000`. In the boot settings it writes that address at offset 20 and
   `0x0A0A55A0` at offset 12, then updates the checksum at offset 4, which covers offsets 8 to 127.
2. After a restart, the bootloader checks the file **before** erasing the app. A damaged file is ignored.
3. It unpacks the app to `0x1800C000`, checks it, and writes `0x0505AA50` at offset 12.
4. If power is lost while installing, it starts again on the next boot.

Limits: 512 KB for the file, 800 KB for the app, and an LZMA dictionary of at most 64 KB.

A file with correct outer checksum but a wrong inner one would be tried forever, so check files with the tester.

## Versions
- **1.53** has no `AT+YUMV` setting, which 1.10 and 1.22 of the MQTT line use for an MD5 and version check.
- **1.22** can stop local access on port 8899. `SHWORKMODE=2` reportedly brings it back as Modbus TCP
  ([ha-solarman issue 1262](https://github.com/davidrapan/ha-solarman/issues/1262), one logger).
- Keep a research unit offline so it does not update itself.

Published files: [cvandesande/solarman-firmwares](https://github.com/cvandesande/solarman-firmwares).

To keep the stock app at hand for going back:
```sh
curl -L -o firmware/original/LSW3_15_270A_1.53.bin \
  https://github.com/cvandesande/solarman-firmwares/raw/main/LSW3_15_270A_1.53.bin
shasum -a 256 firmware/original/LSW3_15_270A_1.53.bin
# db9301430f20cb3343caf0a0c8a391b4536db1866d1113a7f681da48eb8d8cd2
```
It is Solarman's firmware, so it is not included here. `backups/` is ignored by Git.

## Two ways in over serial

### Chip loader: works
Sending newlines at 921600 baud on the 3-pin header during power-up gives a `Boot >` prompt. It loads a program into
RAM and runs it. The backup and the keep-alive test use this.

### Hi-Flying menu: not opened yet
From this unit's bootloader (**code**, never seen working):

- At start-up it listens briefly at 230400 baud for a **space**, on the 3-pin header *and* on the lines leading to the
  USB plug.
- It only listens if `nReload` (GPIO25) is low at that moment, so the button probably has to be held.
- The menu offers `B` clean settings, `S` program an app by XMODEM, `G` run the app.
- Firmware can also ask the bootloader to wait for an app over USB by setting byte `0x1A` of the boot settings to
  `0xA5`. That needs working firmware, so it is no rescue for one that fails to start.

This matters because the case is sealed. If the menu opens over USB, a logger could be recovered without opening it.
Button presses from quick to 15 s have not opened it so far; see the [plan](plan.md).

## Useful addresses in the 1.53 app

| Address | What |
|---|---|
| `0x18019480` | GPIO24 flip, from a 1-second timer |
| `0x18023CC4` | button timer, every 50 ms |
| `0x1809EE8C` | pin table |
