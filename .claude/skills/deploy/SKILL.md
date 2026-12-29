---
name: deploy
description: Install a tested build on the test logger over the web, with every gate before it.
argument-hint: "[logger address] [file]"
disable-model-invocation: true
---
Logger and file: $ARGUMENTS (without a file: the newest in `build/out/lsw3/`)

The owner started this, which covers **one** update of **this** logger with **this** file. Anything else that writes needs its own go-ahead.

1. **Which logger?** If no address was given, ask. Read `http://LOGGER/solar.json`: note version, model, whether the inverter answers. If it is a sealed logger that has never run our firmware, stop and say what `docs/plan.md` still leaves open.
2. **All gates on exactly this file:** `tools/check.sh`, then `tools/check.sh install FILE`. Write down its SHA-256. Any failure ends this.
3. If the change touches what `safety-reviewer` covers and it has not been reviewed, review it now.
4. **Battery control on, or may other apps write** (`logger.access` in `/solar.json`)? Say so: both go on after the restart. Let the owner decide to turn them off first.
5. Show address, file, SHA-256, old and new version, and ask once more. Then:
   ```sh
   curl --fail --data-binary @FILE http://LOGGER/api/ota
   curl --fail -X POST http://LOGGER/api/reboot
   ```
   If the first fails, do not send the second.
6. Wait up to 2 minutes. Then check: the new version in `/solar.json`, the inverter answers within 30 seconds, values look right, `/solar`, `/inverter_all` and `/ota` open. Check again after 5 minutes: the external watchdog acts after 3 to 4.
7. Add what was measured to `docs/lab-log.md`, without addresses, serial numbers or Wi-Fi names. Say what was not checked.

If it does not come back: no second try. Go through "The web page does not open any more" in `README.md` with the owner.
