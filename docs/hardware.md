# Hardware

Measured on one USB-plug LSW-3. In every document, **measured** means seen on this unit, **code** means read from
firmware or vendor headers, and **guess** means not tested.

## Boards

| Antenna board, module side | Antenna board, chip side |
|---|---|
| ![](../photos/antenna-board-module-side.jpg) | ![](../photos/antenna-board-chip-side.jpg) |

| Lower board, component side | Lower board, solder side |
|---|---|
| ![](../photos/lower-board-component-side.jpg) | ![](../photos/lower-board-solder-side.jpg) |

| USB board |
|---|
| <img src="../photos/usb-board.jpg" width="480"> |

The module's MAC address and QR code are painted over. The white patch on the lower board is camera flash.

| Part | What it is |
|---|---|
| U12, antenna board | Hi-Flying HF-LPT230-0 `U(2M)`: RDA5981 Wi-Fi chip, 2 MB flash (ID `85601500`) |
| U10 | Nuvoton MS51FB9AE, a small 8051 chip acting as external watchdog |
| U8 | BoyaMicro 25Q64, 8 MB flash, ID `684017`. Was empty after years with the stock firmware (**measured**). Holds our [history](architecture.md#storage) |
| USB board, marked `343P` | WCH CH343P USB-to-serial chip. USB ID `1a86:55d3` |
| U5 and U11, lower board | Not fitted. Probably RS485 and RS232 versions (**guess**) |

Board markings: `LSW_TOP_V3.0` (2019-12-04) and `LW_BOT_V2.0` (2019-12-10).

The plug is real USB. The inverter is the USB host and sees the logger as a serial adapter, so a computer can stand in
for the inverter. The host also sets the speed: see [Inverter protocol](inverter-protocol.md).

## Connectors
- **`GND` / `RX` / `TX` header, antenna board:** the module's flashing and debug serial port. 3.3 V.
- **J4** (`GND` / `DATA` / `SCK` / `RST`): the Nuvoton's programming port (**guess**, from labels and traces). It does
  not reach the Wi-Fi module.
- **J7:** pin 1 is the square pad, nearest J4 `RST`.

| J7 pin | Goes to |
|---|---|
| 1 | module 6: data from the inverter |
| 2 | module 5: data to the inverter |
| 6 | Nuvoton 5: reset button |

## COM (DB9) plug
We have not seen such a logger. Our firmware reads a Deye SUN-20K-SG05LP3 through this plug on one, at 9600 baud (**reported**, [issue 1](https://github.com/vbartusevicius/lsw3-local/issues/1)). Other projects read Deye inverters through the port it plugs into, all **reported**, not measured:

| Pin | Seen from the logger |
|---|---|
| 2 | data from the inverter |
| 3 | data to the inverter |
| 5 | ground |
| 9 | power from the inverter, often 12 V |

- Modbus RTU at RS232 levels, not 3.3 V or RS485 ([Sunsynk guide](https://kellerza.github.io/sunsynk/guide/wiring)). An ordinary USB-to-RS232
  cable fits the inverter directly ([Solar Assistant](https://solar-assistant.io/help/inverters/deye/SG05LP3/rs232)).
- 9600 baud, 8N1 ([ESP32 reader](https://github.com/eunomiasolar/ESP32-Deye-RS232-Modbus-Reader)), as in the [Deye logger's own firmware](stock-firmware.md#versions).
- A computer that plays the inverter needs pins 2 and 3 crossed, because logger and USB cable both send on pin 3.

## Wi-Fi module pins
Connections were traced with a meter, power off. GPIO numbers and uses come from **code**.
Pin 1 is by the white dot. The numbering skips the two `RX`/`TX` pads on the short side.

| Pin | GPIO | Goes to | Use |
|---|---|---|---|
| 1 | 12 | flash 5 `SI` | external flash |
| 2 | 4 | flash 6 `CLK` | external flash |
| 3 | 7 | flash 2 `SO` | external flash |
| 4 | 5 | flash 1 `CS` | external flash |
| 5 | 2 | J7 pin 2 | inverter serial, TX |
| 6 | 1 | J7 pin 1 | inverter serial, RX |
| 7 | 22 | LED2, `COM` | inverter connection |
| 8 | 23 | flash 7 `HOLD`, and through a resistor to flash 8 `VCC` | **keep high** while using the flash |
| 9 | ? | not traced | |
| 10 `EXT_RESETn` | - | Nuvoton 19 | module reset, 3.3 V when running |
| **11 `nReady`** | **24** | **Nuvoton 16** | **keep-alive signal** |
| 12 `nReload` | 25 | Nuvoton 20 | button signal, active low; 3.3 V when idle |
| 13 `nLink` | 8 | an LED, `NET` by its use in the code | Wi-Fi and MQTT |
| 14 | 3 | `READY` LED (**measured** by driving it) | running |
| 15 | - | flash 3 `WP` | 3.3 V supply |
| 16 | - | Nuvoton 7, `GND` header pin | ground |
| `RX` / `TX` | 26 / 27 | 3-pin header | flashing and debug serial |

GPIO23 is also the serial `RTS` pin in some Hi-Flying pin tables. Leave `RTS` off on this board.

## Nuvoton pins

| Pin | Goes to | Use |
|---|---|---|
| 5 (P3.0) | reset button, through J7 pin 6 | button input |
| 7 | ground | |
| 9 | 3.3 V | supply |
| 16 (P0.0) | module 11 | keep-alive input |
| 19 (P0.3) | module 10 | can reset the module |
| 20 (P0.4) | module 12 | reports the button: 3.3 V when idle, 0 V for a while after a press of about 1 s or more, nothing after a shorter one (**measured**) |

The rest are not traced.

## External flash pins

| Pin | Goes to |
|---|---|
| 1 `CS`, 2 `SO`, 5 `SI`, 6 `CLK` | module 4, 3, 1, 2 |
| 3 `WP` | module 15, 3.3 V |
| 4 | ground |
| 7 `HOLD` | module 8 |
| 8 `VCC` | through a resistor to module 8 |

## Watchdog
**Firmware must flip GPIO24 once a second, or the logger restarts after about 3 to 4 minutes.**

| Test | Result (**measured**) |
|---|---|
| No signal | restarted after 181.0, 239.5 and 239.6 s |
| Our firmware stops flipping it | restarted after 238.1, 238.5 and 238.1 s |
| Our RAM program flipping GPIO24 every second | ran 900 s with no restart and no missed replies |
| Our firmware flipping it every second | ran 7 h 26 min with no restart |

The stock firmware flips the same pin once a second. The Nuvoton is the likely source of the restart, because it
watches GPIO24 and is wired to reset. The reset pulse itself has not been captured.

## Reset button
**The Nuvoton times the press.** When the button is let go, it sends one fixed signal. Recorded in steps of 1 ms, with the case closed:

| Press | What the module gets (**measured**) | Official manual | Stock firmware (**code**) | This firmware (**code**) |
|---|---|---|---|---|
| quick | nothing | - | ignored below about 0.2 s | nothing |
| about 1 s | line low for 997 ms | Wi-Fi pairing | 0.2 to 4 s: reboots into Wi-Fi pairing | restarts |
| about 5 s | a restart of the whole module, twice in two tries. The line stays high | reboot | not in the code | not involved |
| 10 s and 20 s | line low for 4983 and 4984 ms | factory reset | over about 4 s: resets settings, reboots | all three LEDs light up for a second, then resets the settings and restarts |

- A press of 3 s was made once and left no trace that could be told apart.
- After a restart by the Nuvoton nothing is left in the module's memory, so our record says "power".
- The 5 s also delay the Nuvoton's watchdog. When it was due 2 to 3 s after the button was let go, the restart came about 5 s after it, as the line went up again (**measured** once
  to a few tenths of a second, once roughly). It seems to do one thing at a time (**guess**), so it never restarts the module while the line is low.
- This firmware takes 0.5 to 3 s of low as "restart", and 4 to 8 s as "reset the settings". Anything else does nothing. **The reset was not tried
  on a logger yet.** Up to `2026.12.29.0820` it waited for 12 s, which never come.

A press counts only after 2 s without one, and only when the line is steady: the SDK cannot give the pin a pull-up. In the first
5 minutes after a start, a restart is not done, and a reset only if a Wi-Fi network is set. So a faulty line always leaves
time for an update.
