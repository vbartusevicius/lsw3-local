# Inverter protocol

The logger speaks standard **Modbus RTU** over its USB plug: 9600 baud, 8N1, inverter address 1 (**measured**).
Its first request is always the same:

`01 03 04 00 00 32 C5 2F`: read 50 registers from `0x0400`

- With no answer, it repeated this after about a minute.
- With valid answers, it swept through 45 blocks about once a minute, with a few extra reads of the first block.
- **It only used function 3, read.** There were no writes in a 15-minute run without Wi-Fi. A cloud command could still
  cause one.

This comes from a simulated inverter returning invented values. A real inverter may lead it to ask for other things.

## Sample exchange
The logger asks for the battery block, 60 registers from `0x0600`:

```
01 03 06 00 00 3C 45 53
```

The simulator answers with 125 bytes. The values are **invented**; the request is one the logger really sends.

```
01 03 78 00 00 00 00 00 00 00 00 14 00 00 C8 00
64 00 16 00 37 00 63 00 0C 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 EC 96
```

The reply is address, function, byte count (`78` = 120), the registers with the high byte first, then a CRC-16 with the
low byte first. Byte positions count from 0.

| Register | Byte | Raw | Meaning | Value | Unit |
|---|---|---|---|---|---|
| `0604` | 11 | `1400` | Battery voltage | 512.0 V | 0.1 V |
| `0605` | 13 | `00C8` | Battery current | 2.00 A | 0.01 A, signed |
| `0607` | 17 | `0016` | Battery temperature | 22 °C | 1 °C, signed |
| `0608` | 19 | `0037` | Battery charge | 55 % | 1 % |
| `0609` | 21 | `0063` | Battery health | 99 % | 1 % |
| `060A` | 23 | `000C` | Battery cycles | 12 | 1 |

Names and scaling come from `sofar_g3hyd.yaml`, linked below.

## Blocks it reads
Start address in hex, then the number of registers. 679 registers in total.

| | | | | |
|---|---|---|---|---|
| `0040` +5 | `0400` +50 | `0432` +7 | `0439` +2 | `0440` +29 |
| `0470` +7 | `0480` +46 | `04AE` +2 | `04B0` +10 | `04BA` +3 |
| `0500` +34 | `0522` +6 | `0580` +52 | `05C0` +5 | `0600` +60 |
| `0640` +32 | `0667` +3 | `0680` +28 | `06C0` +17 | `06D1` +18 |
| `0700` +52 | `08C8` +5 | `0901` +1 | `0916` +1 | `0940` +1 |
| `0961` +2 | `0A03` +1 | `0A04` +2 | `1023` +2 | `1034` +1 |
| `1040` +7 | `104F` +1 | `1050` +1 | `1051` +1 | `1060` +1 |
| `1061` +1 | `1110` +1 | `1144` +3 | `2000` +6 | `203D` +3 |
| `7000` +2 | `9000` +23 | `9040` +59 | `9080` +56 | `A044` +30 |

## Compared with Home Assistant
The addresses match the Sofar G3 register map. Of the 177 registers used by `sofar_g3hyd.yaml` in
[ha-solarman](https://github.com/davidrapan/ha-solarman) v26.01.31, the stock firmware reads 151. It does not read:

`0460`-`0465`, `104D`-`104E`, `1052`, `1111`-`111A`, `111F`, `1187`-`118C`

`1187`-`118C` set the battery's charge and discharge limits when the inverter is in Passive mode. Writing them changes what
the real system does. See [Battery control](battery-control.md).
