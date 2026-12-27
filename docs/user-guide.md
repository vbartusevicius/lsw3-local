# User guide

**Before you start:** this has been done on one logger. If something goes wrong so badly that the firmware does not start,
the box has to be opened. Check on the stock status page that your firmware is called `LSW3_15_270A_...`. Others have not
been tried.

## Install
There is no download yet. Build the file as in the [bench guide](bench-guide.md#build-and-test-the-firmware).

1. Join the logger's own Wi-Fi, `AP_` and a number. Its password, if it has one, is on the sticker.
2. Open `http://10.10.100.254/iweb.html`. The usual login is `admin` / `admin`.
3. Under **Upgrade application**, choose `OpenRDA5981_LSW3_....bin` and press **Upload**. Not under "Upgrade customized
   webpage".
4. Leave it plugged in for 2 minutes. It restarts by itself.

## Set up
1. Join the new Wi-Fi network, `OpenRDA5981_` and a number, and open `http://192.168.4.1`.
2. **Config**, **Configure WiFi**: enter your 2.4 GHz network. "Scan Local Networks" lists what it can see.
3. Find its new address in your router. It is best to reserve that address.
4. **Config**, **Configure MQTT**: enter your broker.

**The web page has no password by default**, so anyone on your network can open it.

## Read the values

| Page | Shows |
|---|---|
| `http://LOGGER/` | the common values: solar, home, grid, battery, energy |
| `http://LOGGER/inverter_all` | everything else the inverter tells, and the list of supported models |
| `http://LOGGER/inverter` | the common values as JSON |

- Battery power is positive while charging. Grid power is positive while **exporting**.
- The inverter is recognised about 20 seconds after start. If it is not, choose the model on `/inverter_all`.
- In Home Assistant a new device appears by itself. It takes about 5 minutes until all values are there. The ones from
  `/inverter_all` are marked "diagnostic".
- When the inverter does not answer, for example at night, the values become unavailable. Old numbers are never repeated.
- What the lights mean: [LEDs](leds.md).

## Update
Open `http://LOGGER/ota`, choose the new file and press **START OTA**. It is back after about 40 seconds. Do not cut the
power, and do not use OpenBeken's separate Web App for this.

## Go back to stock
On the same `/ota` page, choose `firmware/original/LSW3_15_270A_1.53.bin`. The page warns that the name does not match;
that is expected. The logger's serial number and factory data stay as they are.

If you install this firmware again later, it may still know your Wi-Fi and join it straight away.
