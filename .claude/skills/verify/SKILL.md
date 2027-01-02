---
name: verify
description: Run the right checks of this repository and report the result. Use after changing code, tests, the web page, build files or tools, and before saying that something works.
argument-hint: "[tests|page|build|all]"
---
Pick by what changed (`git status --short`), or by the argument: $ARGUMENTS

| Changed | Run |
|---|---|
| `firmware/inverter/`, `tests/`, Python tools | `tools/check.sh tests` |
| `web/` (the checks run on the minified page), `web_mock.py`, `web_shots.py`, `web_probe.js` | `tools/check.sh page` |
| `lsw3_guard*` | `tools/check.sh` |
| `firmware/tester/`, `lsw3_rescue*`, `lsw3_flash*`, `tools/rescue_usb.py`, `tools/usb_port.py` | `tools/check.sh tests`, then `tools/check.sh install` and `tools/check.sh rescue` |
| `driver/`, `lsw3/`, `patches/`, `web/`, `build.sh`, `upstream.env` | the two above that apply, then `firmware/openbeken/build.sh lsw3`, then `tools/check.sh install` |
| `gen_definitions.py`, `update_definitions.sh`, the gateway | `tools/update_definitions.sh`: "0 differences", and `definitions/` unchanged unless that was the aim |
| `.github/workflows/` | `docker run --rm -v "$PWD:/r:ro" -w /r rhysd/actionlint` |
| only documents | links and commands in them; no build |

- `check.sh` already runs its parts at the same time and prints only failures. Do not start two of them together: the browsers get too slow.
- Build and `check.sh page` take minutes: run them in the background and go on.
- Full output is in `build/reports/check/`. Read the log of a failed part before running it again.
- Look at a picture in `build/reports/web/` when the page's look changed. Passing checks do not mean it looks right.
- After a build, compare the sizes with the limits in `AGENTS.md`.

A failure is a finding: do not loosen a check to make it pass. Report what ran, what passed, and what was not run. Passing here says nothing about Wi-Fi, timing or start-up on hardware.
