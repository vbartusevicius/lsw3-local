# What the LEDs mean

**Lit is good. Regular blinking needs a look.**

| LED | Lit | Slow blink (1 s on, 1 s off) | Fast blink | Other |
|---|---|---|---|---|
| **NET** | connected | looking for your Wi-Fi | its own setup network is open | short gap every 2 s: Wi-Fi works, MQTT does not |
| **COM** | inverter answers | no answer, normal while it is off | something answers, but it is not recognised: an unsupported model, or a bad connection | off: reading is stopped, also in safe mode |
| **READY** | working, with a tiny gap every 5 s | the inverter reports a fault (1) | the logger has a problem: safe mode, unexpected flash layout, or the main program hangs (2) | off, or lit without the gap: stuck |

Stock firmware uses NET for its server, COM for the inverter and a steady READY blink for "running".

1. Only for Sofar G3 and the Deye three-phase 48 V hybrid. For other inverters READY does not show faults; look at
   `/inverter_all`.
2. If only the main program hangs, READY starts to blink fast after about 10 seconds. The external watchdog then restarts
   the logger after 3 to 4 minutes.

An inverter chosen by hand counts as "answers" as soon as anything replies, even if the choice was wrong.

All three stay off for the first moments after power-on.

| LED | Pin | Checked by looking |
|---|---|---|
| NET | GPIO8 | lit when connected; **not yet told apart from COM** |
| COM | GPIO22 | lit when the inverter answers; **not yet told apart from NET** |
| READY | GPIO3 | yes, the short gap every 5 s was seen |

All light when the pin is low. The pins come from the stock firmware's code.
