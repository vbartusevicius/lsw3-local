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
