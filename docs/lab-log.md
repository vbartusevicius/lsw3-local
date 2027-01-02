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

## 2026-12-28
- **The real logger restarts by itself.** New starts at about 01:12, 01:17:54, 01:19:49 and 01:44, all with build `2026.12.27.2249`. The owner
  did not restart it. Before the starts that were watched it did not answer for about 10 s, the time of the watchdog. Memory was not
  short: 109,500 bytes free.
- Many page requests at once are not enough to cause it: 1, 3 and 6 at a time, about 4,300 answers, no failure, no restart.
- Found two faults in OpenBeken's RDA5981 port by reading: a thread gives its stack back while it still runs on it, and too many threads
  stop everything. Every web request starts and ends a thread. Both are fixed here, and neither is proven to be the cause.
- Built a record of why the logger restarted, and installed it over the web, `2026.12.28.0511`: back within 30 s, inverter online.
  After a restart that was asked for, it said so, with the right uptime. So this part of the memory survives a restart. What it says
  after a crash was not tried on hardware.
- `2026.12.28.0511` restarted by itself after 1939 s and again after 187 s, with 120 KB free. The record says "unexplained": no crash, no
  halt, nobody asked. So the two thread faults were not the cause.
- Installed `2026.12.28.0601` over the web, which also notes where the program was, every millisecond. Back after about 27 s, inverter
  online, pages answer.
- It restarted by itself after 179 s. The clock of the system stopped 1006 ms after the last round of the main program, while the main thread
  copied a packet for the Wi-Fi library. The page was away for 15 s, longer than the 8 s of an asked restart. So the program stood
  still with its clock stopped; it was no reset from outside. Suspect: the closed Wi-Fi library waits for its hardware without a limit, with the clock held back.
- Installed `2026.12.28.0616`, which also looks at the program while the clock stands still. Back after about 30 s, inverter online, pages
  answer.
- `2026.12.28.0616` froze after 2045 s, again about 1 s after the last round, while the network thread sent a packet. The Wi-Fi library was not
  holding back the clock, so waiting in there is not the cause. The new alarm did not come through. It named a radio register as the
  place where interrupts were off, but that can be left over from the start: the record was at fault.
- Installed `2026.12.28.0641`, with the inverter's limits and schedules. **Wrote peak shaving limits of 5000 W and 5000 W, once, with the owner's
  go-ahead.** Done within 15 s. Of 46 settings read before and after, only `0x1131` and `0x1133` changed. Still passive, no fault.
- `2026.12.28.0641` froze after 3570 s, 1007 ms after the last round, in the network thread again.
- Installed `2026.12.28.0707`, whose alarm also comes through inside the Wi-Fi library's interrupt handler, from 2 minutes after the start.
- `2026.12.28.0707` restarted after 3451 s, 1006 ms after the last round. **The alarm does not work on this chip**: its own test at the start failed,
  so its silence before meant nothing. No interrupts were off in the SDK's sections, and none came from Wi-Fi since the last tick.
- All four restarts with this record (179, 2045, 3570 and 3451 s) came 1006 or 1007 ms after the last round. That is when the next
  round feeds the chip's watchdog and flips GPIO24. New suspect: one of these two resets the logger. Took out the alarm and the
  Wi-Fi hook, and built numbering the steps there.
- Installed `2026.12.28.0948` with the numbered steps. Back within a minute, inverter online, pages answer.
- `2026.12.28.0948` restarted after 3530 s with step 0, 1006 ms after the last round, while the main thread sent a packet. **So neither
  feeding the chip's watchdog nor flipping GPIO24 does it.** Again 15 s without an answer.
- New suspect: the Wi-Fi library switches off the clock of the Wi-Fi hardware to save power (`sta_doze`, read from its code), and
  touching it then would stop the processor. Sent `PowerSave 0` over `/api/cmnd` about 5 minutes after that start: accepted. It lasts until the next
  restart. Pings took the same time before and after, about 8 ms, so power saving may never have been on.
- With `PowerSave 0` it restarted after 995 s, 1006 ms after the last round. **So Wi-Fi power saving is not the cause.**
- Installed `2026.12.28.1123`, which also notes the last calls of the operating system, and crashed it on purpose with a write to
  `0xFFFFFFF0`. **The record said "unexplained", not "crash".** So all earlier "no crash" conclusions here are worth nothing: every one
  of these restarts may have been a crash. Either the fault goes to a handler of the SDK, or the chip stands still on such an address.
- `2026.12.28.1123` restarted by itself after 3105 s, 1006 ms after the last round, in `tcp_output`. The system's last calls look ordinary.
- Installed `2026.12.28.1200`, where all five fault handlers lead to ours. Measured on it: `SHCSR` is `0x70000` and the memory protection is
  on (`CTRL` 5, 8 regions), though neither our app nor the SDK does that. So whatever runs before the app switches on the memory, bus and usage
  faults. **Until now those crashes ended in the SDK's own handler, which stands still until the watchdog comes: 15 s without an
  answer and no trace.**
- Crashed it on purpose twice, with an illegal instruction and a bad address. Both were recorded as "crash" at the right place, and the
  logger was back after 4 to 5 s.
- **Found why it restarts.** `2026.12.28.1200` crashed by itself after 2634 s: a write to address 0 in lwIP's `tcp_output`, called by the
  main thread while it published to MQTT. OpenBeken's `new_mqtt.c` takes lwIP's lock around its calls, but includes the header that
  defines it only for Beken and ESP chips. In our binary `MQTT_PublishTopicToClient` does not use the lock at all. So the main thread and
  the network thread changed the list of packets at the same time.
- `2026.12.28.1200` then ran 4278 s, until it was updated. So one quiet hour proves nothing.
- Installed `2026.12.28.1445`, where OpenBeken's MQTT takes lwIP's lock, about 16:57 local time. Back within a minute, inverter online, MQTT
  connected, pages answer.
- Read the inverter's own limits and schedules: peak shaving 0 and 0; timing rule 1 charges 00:01-23:00 and discharges 23:01-23:59 with
  1000 W; time-of-use rule 1 is off. Nothing was written.
- Built changing them, in software only.

## 2026-12-29
- `2026.12.28.1445` has run for 54844 s, more than 15 hours, without a restart. Inverter online, MQTT connected, 107 KB free as
  after the start. In the evening the page did not answer seven times within 15 minutes, for 5 to 17 s each, while the logger kept
  running. Why is not known: the Mac that asked was busy too.
- In that time one program read the real inverter over the network server 63452 times. Which program and which port was not noted.
- Battery saver was on all night, with the window strategy: 0 writes since the start, because the inverter already had the window.
- Built "Network access" (off, read only, read and write) and `2026.12.29.0714`. pymodbus, pysolarmanv5 and ha-solarman's own code (`d27ed49`)
  wrote through our server to a **simulated** inverter. All tests, the page checks and the installation in the emulator passed.
  No real inverter was written to.
- **Installed `2026.12.29.0714` over the web** on the logger at the real inverter, with other programs on "read only". The version before had run
  60110 s without a restart of its own. Online again 57 s after the restart command. Watched until 437 s after the start, past the watchdog's limit:
  inverter online, MQTT connected, 107 KB free, no new failed reads, history and settings kept, 0 writes. Reads over ports 502 and 8899 worked.
- The owner found "Network access" and "Changes by the logger" unclear, and the buttons too far from their text. They are now "Other apps (Modbus)" and
  "Inverter control", each a card with its purpose, state and button together.
- **Installed `2026.12.29.0757` over the web** on the same logger, after all tests, the page checks and the installation in the emulator. The
  inverter was read again 56 s after the restart command. At 635 s, past the watchdog's limit: inverter online, MQTT connected, 107 KB free, battery
  saver active, 0 writes. "Other apps" stood on "Can read and change settings" from the first minutes on; no app had written anything.
- Measured on the Nuvoton's pin 20: 0 V after a press of about 1 s; a shorter press leaves it at 3.3 V.
- Held the button for 20 s, with `2026.12.29.0757`: pin 20 went to 0 V when the button was let go, and the logger restarted. Our record says "button", after
  7523 s, so our firmware did it, and the line was low for 0.5 to 5 s. The settings stayed: **the reset after 12 s cannot be reached this way.**
- Found by checking the documents against the code: resetting with the button kept what other apps may do. Fixed, not on a logger yet.
- **Recorded the button's line** in steps of 1 ms, with a test build (`2026.12.29.1027-button`, not kept) on the closed logger at the real inverter:
  997 ms low after a press of 1 s, 4983 and 4984 ms low after 10 s and 20 s, a restart by the Nuvoton after 5 s, when the button was let go. Repeated the
  5 s once: the same. So the Nuvoton times the press and sends fixed signals, and our reset could never be reached. Changed to these signals in
  software; not on a logger yet.
- The first upload after that, begun about 15 s after a start, broke off after 134 KB. The second one worked.
- Installed `2026.12.29.0958`. **Its first start hung after 4 s** while connecting to Wi-Fi, in `osSemaphoreWait` under `rda59xx_sta_connect`, and the
  chip's watchdog restarted it after 10 s. The second start worked: inverter online, MQTT connected, 107 KB free, settings kept.
- Read why it hung: one connection may take about 2 minutes (4 tries, each up to 6 s to join and 20 s for an address), OpenBeken's main program waits for it
  without a limit, and the watchdog allows 10 s. It came right after several hard restarts by the button, which may have made the router slow: not proven.
  Now the watchdog is fed while the Wi-Fi part works, for at most 140 s. Tested in software only.
- **Installed `2026.12.29.1130`**, with the button's measured signals and the longer wait for Wi-Fi. The inverter was read again 58 s after the restart
  command; settings kept, 0 writes. The router was not switched off yet, and the settings reset was not tried.
- `tests/test_wifi_reconnect.py` runs the board code against a simulated router: slow, without addresses, gone for a day, or hanging the SDK. Without
  the fix the slow router restarts the logger, as seen; with it, only the hang does. The radio and the SDK itself are not in it.
- The owner's second logger, sealed, shows `LSW3_15_MQTT_270A_1.10`. Compared the published 1.10 and 1.22 files with 1.53: see
  [stock firmware](stock-firmware.md#versions). Nothing was installed.
- Compared five published `LSW3_15_FFFF` files with 1.53, because owners of a Sofar ME3000SP report them: no difference that would stop our
  firmware. See [stock firmware](stock-firmware.md#versions). Nothing was installed.
- Four more serial speeds are tried when an inverter does not answer: 19200, 38400, 57600 and 4800. Tested with a simulated inverter only.
- **Installed the release `2026.12.29.1305` over the web** on the opened logger, after its installation in the emulator. Online again 58 s after the restart command,
  at 115200 baud. At 424 s, past the watchdog's limit: inverter online, MQTT connected, 107 KB free, no failed read after the first 26 s, settings kept,
  0 writes. The four new speeds were not needed, so they are still untried on hardware.
- Lost Wi-Fi, with `1305` on USB power, off the inverter: unscrewed the antenna. The USB plug moved too, so the logger lost power and started again.
  Seconds later it was out of reach for 276 s, then came back by itself. Three more drops of 5 to 21 s followed. No restart in all that time, MQTT came
  back, 107 KB free, and then 3 minutes without a drop. Signal -48 dBm before and about -73 dBm at the end; whether the antenna was fully on again is not
  known. Not tried: a loss after running for long, and a router that is off or slow to answer.
- The weak signal was a mesh point further away. 22 minutes after the start the logger moved to a nearer one without a restart, and was at -43 dBm again.
  It did not answer for a few seconds meanwhile. So the antenna is fine.
- **The bootloader's menu opened over USB**, at the first try: button held for more than 10 s, a restart asked for over Wi-Fi with a delay of 5 s, button let go
  2 s before it, spaces sent at 230400 baud all the time. It is `HF-LPBX30-2MB Bootloader V3.0.10` with `B`, `S` and `G`, and answers `?` to a space. `G` started our
  firmware again. Nothing was programmed.
- A second try, to time the Nuvoton's watchdog from the menu, did not open it: the logger restarted about 1 s after the call to let go, probably before the
  button's line was low. No harm, settings kept. The restart now comes later.
- Third try, with the restart 2 s later: the menu opened again, but was gone after about 10 s and our firmware started. That fits the chip's own watchdog, which our firmware
  sets to 10 s: it seems to keep running through a restart by software, and the menu does not feed it (not proven). **So never program through a menu that was opened this way.** The Nuvoton's
  watchdog could not be timed like this.
- **Installed a test build**, `2026.12.29.1635-dead` (not kept): `1305`, but it stops flipping GPIO24 when asked, and its button does nothing. All tests and the installation in
  the emulator passed. Upload and start over the web worked at once.
- **Timed the Nuvoton's watchdog three times**, with the test build playing dead: last answer 238.1, 238.5 and 238.1 s after the last flip of GPIO24, back on Wi-Fi 12 s later. The record says "power"
  each time, so nothing is left in the module's memory. Two of the first three tests of 2026-12-26 fit (239.5 and 239.6 s); why one took 181.0 s is not known.
- **Button and watchdog without help from the firmware: the menu did not open**, in one try. The test build played dead, the call to let go of the button came 236.1 s later, 2.6 s before
  the expected restart. The logger was restarted about 5 s later than usual, by its uptime. So it looks as if the Nuvoton does nothing else while it holds the line low for 5 s, and
  restarts the module only afterwards (**guess**). Then this way can never work.
- Repeated it, now asking over Wi-Fi all the time: call to let go at 236.1 s, last answer at 241.2 s, about 3 s later than without the button, and the menu did not open. That is when
  the line goes up again. So the button and the Nuvoton's watchdog together do not open the menu.
- Researched the bootloader online and read the code of a published sister version. Found no report of anyone who rescued an LSW-3 over its plug. New plan: the marker `0xA5`, see
  [stock firmware](stock-firmware.md#hi-flying-menu-opens-over-usb). Nothing tried on the logger.
- Installed `2026.12.29.1305` again, in place of the test build. Settings kept.
- **The marker works in the emulator**, with this logger's own bootloader: it waits for an app over USB, takes the whole app of `1305` and up to 800 KB, asks again for damaged packets, waits
  again after an interruption, and starts the old app after one wrong byte. Losing power while it erases the boot settings loses what was in them, but the app starts. New check: `tools/check.sh rescue`.
- **Built the rescue over USB**: the firmware counts failed starts and sets the marker, `tools/rescue_usb.py` sends the app. Both work with this logger's bootloader in the emulator.
  A safety review found ways in which the program would have stopped halfway, such as closing its window; each now has a test. Nothing of it was on the logger.
- **Installed `2026.12.29.1806` on the opened logger**, over the web from `1305`, on a computer's USB plug and not on an inverter. Back after less than 40 s, settings kept. Read from its flash: the first start
  was counted and the marker was not set.
- After 6 minutes: no unexpected restart, and the version was recorded as good.
- **The marker works on the logger.** Installed `2026.12.29.1834`, the same code with a new version number, and restarted it over Wi-Fi about 15 s after each start. Starts 1 to 6 were counted, the 7th
  set the marker. After one more restart it was dark and asked for an app over USB at 230400 baud, without the button. It asks every 1.325 s, not every second as assumed, so the
  limits in `tools/rescue_usb.py` were changed. 9 s after its first question the bootloader started again, once: that fits the chip's own watchdog, which our firmware had started (**guess**).
- Plugged in again, `rescue_usb.py --start-installed` started the installed firmware: web page back 16 s later, marker cleared, settings kept. **No app was sent over USB yet.**
- **Rescued the logger over its USB plug, without opening anything.** Installed `2026.12.29.1806` over the web, restarted it early until it waited again, plugged it in
  again, and `rescue_usb.py` sent the app of `1834`: 809080 bytes in 43.5 s, no trouble reported. It ran afterwards with its settings kept, and the app read back from its flash was equal to
  the file. The failed starts were restarts asked for over Wi-Fi, not a broken build. An interrupted transfer was not tried.
- Made `rescue_usb.py` work on Linux and Windows too. Only tested without a logger; on the Mac, the new version found the logger.
- **An interrupted rescue works on the logger.** With the published `2026.12.29.1909` waiting, the new `rescue_usb.py` sent `1834` from the Mac. Unplugged at 55 %, the logger waited again when it was plugged in, and
  took the whole app in 43.8 s. It ran afterwards with its settings kept.
- **Back on the real inverter** with `1834`. Recognised within a minute, values add up, no fault. After 6 minutes: no restart, 461 answers and 7 failures, all 7 in the first minute; free memory steady,
  another program reading through the network, battery saver on with 0 writes. This starts the long run in the [plan](plan.md).

## 2027-01-01
- **Almost 69 hours without a restart** on the real inverter with `2026.12.29.1834`: 248106 s, 303211 answers, 9 failures, 107646 bytes of memory free near the end. Ended
  by an update, not by a fault.
- First report from another owner: after installing on a sealed `LSW3_32U_5406_1.0B`, its setup network did not start until the power was cut
  ([issue 1](https://github.com/vbartusevicius/lsw3-local/issues/1)). Cause not known.
- `2027.01.01.1558` was published with a restart for that, then withdrawn the same day: a safety review found that the restart could use up the starts that
  lead to the rescue marker. On a logger with a DB9 plug nobody knows the way back from there. It is not known that anyone installed it.
- **Installed `2027.01.01.1643` on the opened logger**, over the web from `1834`, on the real inverter: the restart now comes only on the first start of a version, and there are more Deye values.
  Web page back within 40 s, inverter recognised within 25 s of the start, totals as before the update. After 6 minutes: no restart,
  425 answers and 7 failures, all 7 in the first 25 s. This logger's own network was not needed, and it is not a Deye: both
  changes are only tested in simulation.
- **First real Deye, and first inverter through a DB9 plug**, reported in the same issue: a SUN-20K-SG05LP3-EU-SM2 on the sealed `LSW3_32U_5406_1.0B` logger. Model and 9600 baud were found, the full
  page appears. Battery switched off, values not compared with the display. The setup network did not fail again. Two faults on the page: "undefined" after the serial number, and settings of a
  Deye, which cannot be controlled. Both reproduced with a simulated Deye and fixed.
- **Installed `2027.01.01.2019` on the opened logger**, over the web from `1643`, on the real inverter. Recognised within 40 s, values as before, battery saver went on without a
  write. After 7 minutes: no restart, 501 answers and 7 failures, 105050 bytes of memory free.
- **"Read all rules" on the real Sofar**, pressed twice by the owner in passive mode: 8 writes. All timing rules came, and each had its own content, so the content
  changes together with the number. Of time of use, the third rule was refused the first time and shown the second time; then the fifth was refused. With which
  error was not recorded. Mode, limits and battery window stayed as they were. Since then a refused choice is asked for again, and the error number is shown.
- **Installed `2027.01.01.2056` on the opened logger**, over the web from `2019`, on the real inverter. After 7 minutes: no restart, 527 answers and 7 failures, 105560 bytes of
  memory free, battery saver on, nothing written, totals as before.
- **"Read all rules" again on the real Sofar**, in passive mode: 9 writes. All timing rules came. The fourth rule of time of use was refused three times within 9 s, with Modbus error 3 (value
  not allowed), although the same rule was shown some hours before. Why is not known.
- **The entities in a real Home Assistant**, run on a computer with a broker and a simulated Sofar and Deye: it took all 546 without an error, 40 of them hidden as intended. Found there and fixed: one
  warning in its log per value and message while an inverter is silent, and names that were cut to the same text. Commands from Home Assistant were not tried there.
- **Installed `2027.01.01.2141` on the opened logger**, over the web from `2056`, on the real inverter. Inverter back 20 s after the start, values as before. After 5 minutes: no restart, 372 answers and
  7 failures, all 7 in the first 20 s, 105441 bytes of memory free, battery saver on, nothing written. Not looked at: what Home Assistant at home made of it.

## 2027-01-02
- **Installed `2027.01.02.0957` on the opened logger**, over the web from `2027.01.01.2141`, on the real inverter. Inverter back 22 s after the start, chart and settings as before, battery
  saver on. After 7 minutes: no restart, 529 answers and 7 failures, all 7 in the first 32 s, nothing written.
- **The message recorder on the real inverter**, for 6.5 minutes: 949 messages, half of them reads of another program. Answers took 25 to 75 ms. It needed 3.7 KB of memory (100847 bytes free instead
  of 104607), which came back after Stop. The whole log was read in 2 s, without a failed read of the inverter. At this rate the reads go back a little over an hour,
  because the other program reads as much as the logger. Not tried: a write, a refusal, a restart while it records, a full log, the buttons of the page on this logger.
- **Installed `2027.01.02.1043` on the opened logger**, over the web from `0957`, on the real inverter. Inverter back 18 s after the start, settings and chart as before, battery saver on. After
  6 minutes: no restart, 428 answers and 7 failures, 104897 bytes of memory free, nothing written. The page shows all modes and fields of a Sofar, now from its profile. The
  owner tried the scrolling message list there: it works.
- **Installed `2027.01.02.1524` on the opened logger**, over the web from `1043`, on the real inverter. Inverter back 22 s after the start, settings as before, battery saver on. After
  5 minutes: no restart, 386 answers and 7 failures, all 7 in the first 22 s, 104932 bytes of memory free, nothing written. A Sofar has no Experimental section, so battery saver without a window is
  still only tried in simulation.
- **Installed `2027.01.02.1624` on the opened logger**, over the web from `1524`, on the real inverter: the minified page and the smaller library. Inverter back 17 s after the start, settings
  the same. After 6 minutes: no restart, 419 answers and 7 failures, all 7 in the first 17 s, 105460 bytes of memory free, nothing written. The page was opened in a browser there, without an error. The fixes for a Deye in
  this version are only tested in simulation. Not tried: a reading interval of 1 s with the page that now follows it.
- **Installed `2027.01.02.1749` on the opened logger**, over the web from `1624`, on the real inverter. Inverter back 19 s after the start, settings the same. After 6 minutes: no restart, 398 answers and
  7 failures, all 7 in the first 19 s, 105460 bytes of memory free, nothing written. The model list has 35 entries instead of 40. Not tried: the reset with the button.
