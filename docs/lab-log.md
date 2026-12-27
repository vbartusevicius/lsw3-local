# Lab log

## 2026-12-26
- Opened the logger, identified the parts and reached the chip loader.
- Made the flash backup. Three saved reads are identical. Some reads needed 44 to 60 retries at 460800 baud.
- The read helper kept dying after a few minutes. `watchdog_test.py` timed it: 181.0, 239.5 and 239.6 s.
- Traced the pins. Found GPIO24 flipping once a second in the 1.53 code, then saw it on Nuvoton pin 16.
- First keep-alive test cut short when the USB dock dropped out. The second passed: 900 s, no restart.
- Found that the plug is real USB, and received the logger's first Modbus request on the Mac.
- Simulated inverter, first run (interrupted): the logger accepted the replies and read 45 blocks.
- Second run, 900 s: 12 full sweeps, the same 45 reads, no writes, no bad frames. The first request took 162 s, cause
  unknown; the board was being probed around then.
- Built unmodified HFeasy (`c41e869`) in Docker: 595,488 bytes at `0x1800C000`. Not flashed. Found its 1 MB layout
  problem and dropped it in favour of OpenBeken.
- Checked the button: quick press does nothing, 1 s restarts, two 1 s presses leave D1 blinking fast, 5 s restarts.
  Nuvoton pin 20 idles at 3.3 V.
- Tried to open the bootloader menu over USB for 15 minutes, with several button presses. It did not open.
- Worked out the update file checksums and the bootloader's install steps. Ran this unit's bootloader in an emulator.
- First OpenBeken build for the LSW-3 (1.18.331). Passes the firmware tester. Not flashed.
- Moved the port from patches in OpenBeken's C code to its own board folder. Same tests, all passing.
- Found a trap: the RDA SDK assumes 1 MB flash, so an update written above that would land on the bootloader. The port
  checks for the 2 MB layout first, and disables updates if it is not there.

## 2026-12-27
- **First flash write.** `write_flash.py selftest` wrote and checked 8 KB at `0x140000` over the 3-pin header, then erased
  it. The tool reported a mismatch after the erase: the chip still had the old bytes in its read cache. After reading
  1 MB elsewhere, the area was blank. The tool now does this itself.
- Compared with the backup, only `0x1B0000` to `0x1FFFFF` differed, an area where stock firmware keeps data.
- **First OpenBeken install on hardware**, through the stock 1.53 web page (`/iweb.html`, "Upgrade application"). It
  started from the Hi-Flying bootloader at the first attempt.
- Ran past 280 s without a restart, so the watchdog signal works. Its own Wi-Fi network and web page work.
- Joined a home network 6 s after trying, with the factory MAC address, so the factory data copy works.
- Upstream issues seen: `WiFI_GetMacAddress()` on RDA5981 copies 4 of 6 bytes (`sizeof` of a pointer), so device names
  can clash. The Wi-Fi network scan is not implemented on this chip.
- **OpenBeken updated itself over the web** (`POST /api/ota`, then a restart). A junk file was refused before any write.
  The stored file, the installed app, the bootloader and the factory data were read back and all matched. Back online
  after 36 s; the bootloader took about 20 s of that. The same build was installed again, so no version change was seen.
- **Restored the full backup** over the 3-pin header with `write_flash.py restore`: 245 of 512 sectors, about 1 MB, in one
  pass at 115200 baud. The chip's checksum of the whole flash equals the backup. The stock firmware then started by
  itself and sent its usual first inverter request.
- Stock 1.53 accepted our file a second time. The first build had no upload page: `/ota` said "not implemented". Turned on
  OpenBeken's own page and fixed the device name in the next build.
- Updated over the web from one build to a different one: the build time changed, and the app, bootloader and factory data
  matched when read back. `/ota` now shows the upload page.
- **Went back to stock over the web**: the user sent the stock 1.53 file through `/ota`. The stock firmware started within
  34 s of the restart and sent its usual inverter request twice, 63 s apart. No wires were used. Later the
  user installed OpenBeken again from there, so stock's own Wi-Fi and web page also worked after the return.
- Added a Wi-Fi scan to OpenBeken for this chip.
- The Wi-Fi scan works on hardware while joined to a network: 1.5 s, three times in a row, page complete. It showed every
  network as open, because the SDK library leaves `secure_type` empty. Changed to the privacy
  bit in the next build, installed over the web: protected networks now show as secured.
- After stock and back to OpenBeken, the old OpenBeken settings were still there and it rejoined the Wi-Fi by itself.
- Wrote the inverter library, its OpenBeken driver and the LED rules. The first build found the simulated inverter only
  after a fix: OpenBeken's serial send on RDA5981 waits for the send buffer to be **full**, so the first byte hung.
- On the test logger, with the Mac as the inverter: Sofar found about 1 s after start, all values as simulated. Switched
  off: shown as offline after 5 s. Replaced by a simulated Deye: found after 4 s.
- With 25 % of replies lost or damaged, 150 s of checks showed no wrong value and one short offline.
- With a test MQTT broker: 45 Home Assistant entities announced, all valid JSON, state every 10 s. Broker setting removed
  again afterwards.
- OpenBeken's own `uartSendHex` command no longer reaches the inverter line.
- Known gap: swapping one inverter for another without any silence in between is not noticed at once.
- LEDs as designed: all three lit, READY with a short gap every 5 s. NET and COM not told apart yet.
- Ran 7 h 26 min overnight with the simulated inverter, no restart.
- Added every value from 30 published inverter definitions as generated tables. 12 rounds of random registers per table:
  about 57,500 values compared with ha-solarman's own code, no unexplained difference. About 5,600 more had no counterpart to
  compare with: repeated names, and values a variant does not have. Dates and raw lists were not compared.
- On the test logger: Sofar with 88 details, Deye with 1,104 registers in 30 reads and 10 % bad replies. The power values
  still came every 5 s. About 122 KB memory free at the lowest point.
- For this test the logger was moved to a test broker, so no simulated values reached the real one.
- **First real inverter**: Sofar HYD three-phase, software V120005, over USB. No answer at first: over 200 reads at 9600 baud
  without a single byte back. A line test over Wi-Fi tried ten speeds; only 115200 answered, after 50 ms. The simulator
  could not show this, because the Mac had set 9600 itself.
- Now tries 115200, then 9600. Recognised 18 to 21 s after start, including a 20 s pause. 4 minutes, 40 samples, always
  online, no failed read after detection. Home power equals inverter power minus grid power within 30 W in every
  sample.
- 44 common values and 86 details. Timed charge times read as impossible values such as 58:88; not understood yet.
- One build was installed although a unit test had failed. The fault was in the test's own simulator. Installing now
  requires unit tests and firmware tester to pass.
- The owner checked: Home Assistant found the new device by itself, and the values match. Which values were compared was
  not noted.
- Built Modbus TCP and Solarman's protocol, read only. ha-solarman's own code (commit d27ed49) reads 1, 60 and 125
  registers and gets "illegal function" for writes. A simulated inverter behind the real server saw only functions 3 and 4.
- Found why the timed hours read 58:88: they are hour × 256 + minute, and ha-solarman reads hour × 100. They are 00:01 to
  23:00 for charging and 23:01 to 23:59 for discharging.
- Read from the real inverter for the control plan: battery 37 Ah, protocol 1, discharge limits 80 % and 90 %, passive
  timeout 0 (never), passive window all 0, export limit off, output limit off.
- Built battery control from sofarsolar-mqtt's logic. About 1.5 million simulated requests: writes went only to `1187`,
  count 6, and to the storage mode when asked. Nothing was written to the real inverter.
- Read the second flash chip twice over Wi-Fi, 8 MB each. Both reads are the same, and every byte is `FF`. The chip's id was not
  noted, so an empty chip and one that does not answer cannot be told apart yet.
- Asked the running logger for the id of its second flash chip, three times: `684017`, the right one. So it was really empty.
- The owner saw an empty chart. The logger had been up for 17 minutes and had 3 steps: recording works, but it was only in memory.
- Built the history on the second chip. Tested with a simulated chip and over 5,000 power cuts. One got a torn record past a
  16-bit checksum, so records now have 32 bits. Not written to a real chip.
- A review found that a larger MQTT buffer took half of the network's memory, that sending again could break its own connection,
  and that OpenBeken's seconds run slow. All fixed, and tested with slow and breaking connections.
- **First write to a real inverter.** The owner asked for charging with 2 kW, and the page then showed the battery charging with
  2 kW. So the USB port accepts writes.
- After an update the logger reported that saving works on its real second chip, and that its clock is set. It then held the
  battery saver's window 0 to 2000 W without a new write, because the inverter already had it.
- Built the button (1 s restarts, 12 s resets the settings), the export limit and the choice of the inverter's mode. Tested in
  software only.
