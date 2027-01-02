# User guide

[Install](../README.md#install), [update](../README.md#update) and
[going back to the original firmware](../README.md#go-back-to-the-original-firmware) are in the README.

## Set up
1. Join the new Wi-Fi network, `OpenRDA5981_` and a number, and open `http://192.168.4.1`.
2. **Config**, **Configure WiFi**: enter your 2.4 GHz network. "Scan Local Networks" lists what it can see.
3. Find its new address in your router. It is best to reserve that address.
4. **Config**, **Configure MQTT**: enter your broker.

**The web page has no password by default**, so anyone on your network can open it.

## The button
| Hold it for about | What happens when you let go |
|---|---|
| 1 second | the logger restarts. Not in the first 5 minutes after a start |
| 5 seconds | the logger restarts, always |
| 10 seconds or more | **the settings are reset**, and the logger restarts with its own setup Wi-Fi. All three lights come on just before |

- The reset clears Wi-Fi, MQTT, the web password, the chosen inverter, battery control and what other apps may do, and stops a recording of messages. The history stays, and so do the
  inverter's settings from before [battery saver](#experimental), so that they can still be brought back.
- **The inverter keeps its last battery limits and its export limit.** Undo them first if you no longer want them.
- The reset is in versions after `2026.12.29.0820`, and was **not yet tried on a logger**. The two restarts were.

## Rescue over USB
For a logger that went **dark after an update**: no lights, no Wi-Fi network. You send it a working firmware through its USB plug. The box stays closed.

**You need**
- a computer with a USB port, and [Python](https://www.python.org/downloads/) 3.9 or newer
- a firmware file: a [release](https://github.com/vbartusevicius/lsw3-local/releases) that worked for you, or the [original firmware](../firmware/original/)
- this project: on [GitHub](https://github.com/vbartusevicius/lsw3-local), **Code**, **Download ZIP**, then unpack it
- a logger that went dark with our firmware on it, from a release newer than `2026.12.29.1305`. The stock firmware and older releases do not have this rescue

**1. Let the logger give up.** Leave it plugged in for 40 minutes. After 7 failed starts it waits for a computer.

**2. Prepare the computer, once**

| | |
|---|---|
| Mac | nothing to do |
| Linux | `sudo systemctl stop ModemManager`, if you have it. The program tells you |
| Windows | `py -m pip install pyserial` |

**3. Start the program.** Open a terminal in the unpacked folder. Put your file's name in place of `FILE.bin`:

| | |
|---|---|
| Mac, Linux | `python3 tools/rescue_usb.py FILE.bin` |
| Windows | `py tools\rescue_usb.py FILE.bin` |

**4. Plug the logger into the computer** when the program asks for it. It finds the port by itself. Sending takes about a minute, and
you see the progress in %. If it stands still for up to 3 minutes, the program is still working: keep waiting.

**5. Wait for "Done"**, and 2 minutes more. Then the logger is back in your Wi-Fi, with its old settings.

> [!WARNING]
> While it sends, do not close the window and keep the computer on. If the computer stops but the logger still has power, the box has to be opened.
> If you must stop, **unplug the logger**. Then start again from step 3.

**If something is not right**

| The program says | What to do |
|---|---|
| "No logger was plugged in" | Try another USB port, without a hub. On Windows, install the [driver of the USB chip](https://www.wch-ic.com/downloads/CH343SER_EXE.html) |
| "No, it does not ask for any" | The logger is not waiting yet. Do step 1 again. If it still says so, [open the box](bench-guide.md#serial-header-needs-the-board-exposed) |
| "cannot be opened" on Linux | Put `sudo` in front of the command |
| "The connection to the logger is lost" | Unplug the logger at once, and start again from step 3 |

**Tried so far:** twice, from a Mac, on one opened logger, once after unplugging it halfway. Linux and Windows were only tested without a logger.

**To avoid all this:** after an update, leave the logger powered until its web page has been there for 2 minutes. Losing power 6 or 7 times before that looks like a firmware that does not start.

## Read the values

| Page | Shows |
|---|---|
| `http://LOGGER/` | the overview: what happens now, the battery, today, the last 24 hours |
| `http://LOGGER/index` | OpenBeken's own page, with the common values and the settings |
| `http://LOGGER/inverter_all` | everything else the inverter tells, and the list of supported models |
| `http://LOGGER/inverter` | the common values as JSON; more for programs in [Interfaces](interfaces.md) |

- Battery power is positive while charging. Grid power is positive while **exporting**. That is the same for every inverter; the details keep the inverter's own signs, and a Deye
  counts both the other way round.
- The inverter is recognised about 20 seconds after start, or up to 2 minutes if it uses an unusual serial speed: the logger tries six by itself.
  If it is not, choose the model on `/inverter_all`, or on the overview
  page under **Logger**, **Inverter model**, **Change**. The choice is kept after a restart, also when nothing answers. **Recognise it automatically** goes back.
- Someone who put `inverterProfile NAME` in the startup command can remove it. While it is there, it goes before the choice
  on the page at every start.
- In Home Assistant a new device appears by itself. It takes about 6 minutes until all values are there. The ones from
  `/inverter_all` are marked "diagnostic".
- When the inverter does not answer, for example at night, the values become unavailable. Old numbers are never repeated.
- What the lights mean: [LEDs](leds.md).
- Energy dashboard, cards and automations: [Home Assistant](home-assistant.md).

## Reading interval
Under **Logger**: how often solar, grid, home and battery power are read, every 1, 2, **5** or 10 seconds. Totals and details keep their own pace.

- With 1 or 2 seconds, MQTT gets the common values as often, instead of every 10 seconds. Home Assistant then stores many more.
- It can take longer than chosen on a slow connection to the inverter. At 9600 baud, a simulated Deye managed about one reading a second. **Not tried on a real
  inverter**, and nobody knows yet how often one renews its own values.

## History
The logger saves everything it reads on its own memory chip, so the chart survives restarts and updates.

| Saved | How often | Kept, on a Sofar G3 |
|---|---|---|
| the lines of the chart | every 5 minutes | about 90 days. The page shows the last 24 hours |
| all values | every 5 minutes; every minute while MQTT is away | about 32 days, or 6 days of a broker that is away |

Then the oldest is overwritten. Inverters with more values are kept for a shorter time: a Deye three-phase about 4 days.

- **When MQTT comes back, what it missed is sent with the time it was measured**, on [topics of its
  own](interfaces.md#what-mqtt-missed), a few messages a second. Home Assistant does not put these into its history by
  itself: see [there](home-assistant.md#after-an-outage).
- **It needs the time.** The logger asks a time server on the internet. Without internet, give it one at home, for example
  your router: `ntp_setServer 192.168.1.1` in OpenBeken's console. It takes an address, not a name.
  Until the time is known, the chart starts empty after a restart.
- The logger section of the page says whether saving works, and whether the clock is set.
- `inverterStorage clear` in the console erases it all, also the [recorded messages](#recording-the-messages-with-the-inverter). Do this before you give the logger away. It takes a few minutes.

## Recording the messages with the inverter
For finding out why a setting is refused or a value is missing. On the page under **Logger**, **Messages with the inverter**:

- **Record** writes down every question to the inverter and its answer: when, who asked, which register, and the raw bytes. It sends nothing itself.
- It goes on after a restart, until you press **Stop**. The log stays until you press **Delete log**, or record again.
- Writes, refusals and missing answers are kept for about 30 days, the many normal reads for about 2 hours. Inverters with more values, and other apps that read through the logger, fill it sooner.
- The page shows the last 50, the newest first. While you have scrolled down, the list stays as it is; back at its top, new ones appear. **Only writes and problems** hides the normal reads. Long answers are shortened there.
- **Download log** saves everything as a table (CSV). Commas separate the columns: if Excel puts all in one column, open it with **Data**, **From Text/CSV**.
- **Before you share the file:** it contains the inverter's serial number and the addresses of other apps in your network. That is up to you.
- "web-page" is somebody on the logger's page. Home Assistant is "mqtt", or an address if it reads over Modbus.

Tried on a real Sofar for 6 minutes, with reads only. Not seen there yet: a write, a refusal, a restart while it records, and a full log.

## Other websites are kept out
Any website you visit could otherwise send commands to a device in your home. The logger answers a browser only when the
request comes from its own pages, or when it opens a page that changes nothing. This covers all pages, also OpenBeken's.

| Works | Blocked, with a short message |
|---|---|
| all pages and buttons of the logger, bookmarks, "Visit" in Home Assistant | links and scripts of other websites that would change or read something |
| `curl`, Home Assistant and other programs, as before | the logger's pages inside another page, such as a Home Assistant dashboard |
| the logger's IP address, a plain name such as `logger`, and names ending in `.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain` | any other name, also `logger.fritz.box`: use the address |

- An address with values after a `?`, typed in or from a bookmark, is blocked too. Open the logger's page first.
- OpenBeken's Web App works when it is started with the button on `/index`. Its code comes from the internet and can then do
  everything the page can. Tools on other websites, such as OpenBeken's device list, cannot reach the logger any more.
- A reverse proxy with a public name has to pass `Host` and `Origin` of the logger, such as `192.168.1.2` and
  `http://192.168.1.2`. The logger then cannot tell websites apart, so the proxy has to keep them out.
- The rules are looser while the logger shows its own open setup network.
- **This is no password.** Everybody in your network can still control the logger. For that, set a password in Config,
  Configure WiFi & Web.

## Read from another tool (Modbus TCP and Solarman V5)
The logger also serves the inverter's registers over the network. Two ports, both on by default:

| Port | Protocol | Tools that use it |
|---|---|---|
| 502 | Modbus TCP | pymodbus, Home Assistant's Sofar integration, any Modbus TCP client |
| 8899 | Solarman V5 | ha-solarman, pysolarmanv5 |

- For **ha-solarman**: set the host to the logger's address, port 8899, transport `tcp`, and leave the serial empty (or 0).
  The logger fills in its own serial in the answer.
- For **Home Assistant's Sofar** integration: set the host and port 502.
- For **pymodbus**: connect to port 502 and read holding or input registers, unit 1.
- Up to 125 registers in one request, and 3 programs at the same time.
- **These ports have no password**, also when the web page has one.
- The logger keeps reading by itself in between.

What these programs may do is on the overview page, under **Logger**, **Other apps (Modbus)**. Press **Change**, choose, and press **Apply**.
It is kept over a restart:

| Choice | Meaning |
|---|---|
| Blocked | the ports are closed |
| **Can only read**, the default | they can read. A write gets an error and never reaches the inverter |
| Can read and change settings | they can also change **every** setting of the inverter, of any make, as with the original firmware. The logger must have recognised it, or you have chosen its model |

- **Letting them change settings is powerful.** The logger checks nothing: a wrong value can change the grid protection or switch the inverter off. Allow it only for
  a program you trust, and enter its IP address so that no other one writes by mistake.
- The page shows the last change by another app. It warns at 20 in an hour, because many writes can wear out the inverter's memory.
- **While Inverter control is on**, a write by such a program to the battery's limits or the inverter's mode puts the logger's own **Battery mode** to
  **Watch only**. Choose a mode to take it back. For Sofar G3 only.
- **While it is off**, the logger keeps your last battery mode. **Turn on** goes on with it, also over what the other program has set.
- **Inverter control**, beside it, is about this page and Home Assistant over MQTT. Turning it off does not stop other apps.
- Writing was tried with a simulated inverter only.

## Settings of the inverter
For Sofar G3, below the chart on the overview page: **Battery mode**, **Inverter mode** and **Export limit**. Closed, each
shows what is set now. **The logger only reads until you turn on Inverter control**, in one of them or under **Logger**. Only
part of this was tried on a real inverter: see [what was tried](../README.md#what-was-tried-and-what-was-not).

- **Turning it on** goes on with the battery mode you used last, so it can send at once. So does a restart of the logger while
  it is on.
- **Battery mode** is what the logger makes the battery do. With **Watch only**, nothing is sent. A new mode is sent when you
  press **Apply**.
- **Inverter mode** lets the inverter follow its own rules, such as time of use. The battery mode pauses until the inverter is
  back in passive mode. Choose a card, then **Change the mode**. Below the cards, **Timing** shows all its rules
  on one day, **Time of use** on a week, and **Peak shaving** its limits. Press a rule to change it, then **Save in the inverter**.
  The inverter tells only one rule at a time: **Read all rules** asks for the others, and the logger remembers them until it restarts.
  Time of use can only charge; to discharge at fixed times, use Timing. Peak shaving needs its limits first:
  [details](battery-control.md#limits-and-schedules).
- **Export limit** is the most that is sold to the grid. The inverter keeps it, also without the logger. Compare the first
  one with the inverter's screen: [why](battery-control.md#export-limit).
- **Turn off**, under **Logger**, **Inverter control**, locks all three again. It sends nothing: the inverter keeps its mode and its
  last limits. The page hides these settings while the inverter does not answer. `inverterControl control off` in OpenBeken's console works then, too.

**A Deye three-phase 48 V hybrid** shows **Inverter mode** with its work mode, time of use and peak shaving, and **Export limit**. With Inverter control on, choose a card, a
switch, a slot of the day or an underlined value, then **Save in the inverter**. It is done when the page shows the new value, a few seconds later. **Nobody has tried this on a real Deye yet:** compare the
first change with the inverter's screen.

The battery's own section names the mode that decides over it, and leads to that setting. It turns red when the logger stopped.

| Shown | Meaning |
|---|---|
| Saver strategy: Inverter by itself | the inverter keeps to the limits. Set once, no more writes |
| Saver strategy: Logger adjusts | the inverter ignores the limits, so the logger changes the power as the sun changes: more writes |
| Saver strategy: Topping up | charge fell to "Top up from"; it charges up to "Up to", also from the grid |
| Passive timeout | how long the inverter keeps limits that are not repeated. None = for good |
| Changes by this logger, under Logger | orders sent since the logger started. Yours have no limit, but each wears the inverter's memory (EEPROM) a little. What the logger sends by itself stops at 20 in an hour, or 200 in a day |

When the battery saver is set to top up, a bracket above the battery bar shows the two levels.

### Experimental
On a Deye three-phase hybrid with a 48 V battery, the page has a section **Experimental** with a battery saver that **nobody has tried on a real inverter yet**. It is off until you turn it on. The
section lists what it does, which settings it changes and their present values, the risks, and what to try. **Write the settings down first:** if the logger breaks,
[the inverter keeps what it was told last](battery-control.md#battery-saver-without-a-window). "It works" and "It does not work" open a GitHub issue with the model and versions filled in; you see it before you send it.
