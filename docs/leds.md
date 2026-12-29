# What the LEDs mean

**Dark with short flashes is good. Even blinking needs a look. A light that stays on is stuck.**

Each healthy flash comes from work that was really done, so a logger that hangs stops flashing.

| LED | Short flashes | Slow blink (1 s on, 1 s off) | Fast blink | Dark |
|---|---|---|---|---|
| **NET** | one every 3 s: connected. **Two:** Wi-Fi works, MQTT does not | looking for your Wi-Fi | its own setup network is open | the main program hangs |
| **COM** | one for each answer of the inverter, so a flicker every 5 to 10 s | - | something answers, but it is not recognised: an unsupported model, or a bad connection | no answer. Normal while the inverter is off, for example at night |
| **READY** | one every 3 s: the main program is running | the inverter reports a fault (1) | the logger has a problem: safe mode, unexpected flash layout, or the main program hangs (2) | no power, or stuck |

So a healthy logger flashes NET and READY together every 3 seconds, and COM in its own rhythm. At night only COM goes quiet.

1. Only for Sofar G3 and the Deye three-phase 48 V hybrid. For other inverters READY does not show faults; look at
   `/inverter_all`.
2. NET and READY stop flashing at once. After 10 seconds READY blinks fast, and the external watchdog restarts the logger after
   3 to 4 minutes.

COM flickers more in the first minutes, while everything is read once. Reads by other programs do not show.
An inverter chosen by hand makes it flash as soon as anything replies, even if the choice was wrong.

**All three lit for a second after a long press of the button:** the [settings are being reset](user-guide.md#the-button).

While the logger waits for a slow router, READY flashes as if the main program were running, for up to 140 seconds.

All three stay dark for the first moments after power-on.

| LED | Pin | Checked by looking |
|---|---|---|
| NET | GPIO8 | lights; **not yet told apart from COM** |
| COM | GPIO22 | lights; **not yet told apart from NET** |
| READY | GPIO3 | yes |

The pins were checked with an earlier pattern. **The flashes above were tested in software only, not yet seen on a logger.** With
them the two are easy to tell apart: NET flashes together with READY.

All light when the pin is low. The pins come from the stock firmware's code. Stock firmware uses NET for its server, COM for the
inverter and a steady READY blink for "running".
