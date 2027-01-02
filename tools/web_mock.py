#!/usr/bin/env python3
"""Mock logger serving solar.html and the /solar/*.json endpoints.

Stdlib only. The scenes are in SCENES; open one with /?scene=<name>. unreachable
returns 503 for the JSON endpoints but still serves the page.

Physics: every scene satisfies
  inverter_power = pv - battery - loss
  load = inverter_power - grid
  (battery > 0 = charging; grid > 0 = exporting)
Asserted for live values AND every history point.

  python3 tools/web_mock.py [--port 8080] [--scene day]
"""
import argparse
import json
import math
import random
import re
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_PAGE = ROOT / "firmware" / "openbeken" / "web" / "solar.html"
PAGE = DEFAULT_PAGE

SCENES = ["day", "night", "charging", "charging-grid", "discharging",
          "export", "no-battery", "single-phase", "fault", "silent",
          "unknown", "table-only", "fresh", "first-hour", "hot", "unreachable",
          "control-off", "control-active-saver", "control-charge",
          "control-not-passive", "control-stopped", "control-refuse",
          "control-topup", "control-loop", "control-limited", "control-other-mode",
          "control-timing", "control-time-of-use", "control-peak-shaving", "control-taken-over", "all-sources", "deye", "deye-experiment", "deye-saver", "deye-saver-changed"]
# The first has no battery. The others have one: battery saver is offered, turned on, and has to ask something
DEYES = ("deye", "deye-experiment", "deye-saver", "deye-saver-changed")
BATTERY_MODES = ("monitor", "auto", "battery_saver", "charge", "standby")

STATE = {"scene": "day", "start": time.time(), "chosen": None, "access": "read", "pace": 5, "taken_over": False}

# What other programs may do (firmware/inverter/guest_access.h), and what they last wrote
OUTSIDE = {"writes": 214, "writes_hour": 20, "age_s": 300, "function": 16, "start": 0x1187, "count": 6, "from": "192.168.111.222",
           "result": "confirmed"}


def is_access(words):
    mode, _, address = words.partition(" ")
    if words in ("off", "read", "write", "0", "1"):
        return True
    parts = address.split(".")
    return mode == "write" and len(parts) == 4 and address != "0.0.0.0" and all(p.isdigit() and str(int(p)) == p and int(p) < 256 for p in parts)

# --- Battery control state and validation (ports firmware/inverter/control) ---
# Ranges from control_commands.cpp / control_settings.h
MOST_WATTS = 20000
LEAST_AUTO_LIMIT = 100
HIGHEST_FLOOR = 95
LEAST_TOP_UP = 5  # charge_target >= charge_floor + 5

CONTROL_DEFAULTS = {
    "enabled": False,
    "mode": "monitor",  # monitor|auto|battery_saver|charge|standby
    "charge_power": 0,
    "auto_limit": 16384,
    "saver_max_power": 20000,
    "charge_floor": 60,
    "charge_target": 85,
    "top_up_power": 2000,
}

# What a scene changes: "state" are the settings, the rest goes into the answer
TEXT_ASKS = ("Some settings were changed while the logger did not control the inverter."
             " Keep those and bring back only the rest (forget_before yes), or bring back all from before battery saver (mode monitor)?")
TEXT_OFF = "Off. A battery window written before stays in force"
TEXT_MONITORING = "Monitoring only. Nothing is written. A battery window written before stays in force"
SAVER = {"enabled": True, "mode": "battery_saver"}
CONTROL_SCENES = {
    "deye-experiment": {"state": {"enabled": True}},
    "deye-saver-changed": {"state": SAVER},
    "control-off": {"state": {"enabled": False}},
    "control-active-saver": {"state": SAVER, "condition": "active", "text": "Active",
                             "strategy": "window", "lowest": 0, "highest": 20000, "writes": 1},
    "control-charge": {"state": {"enabled": True, "mode": "charge", "charge_power": 3000},
                       "condition": "active", "text": "Active", "lowest": 3000, "highest": 3000, "writes": 12},
    "control-not-passive": {"state": {"enabled": True, "mode": "auto"}, "condition": "not_passive",
                            "text": "The inverter is not in passive mode, so nothing is written",
                            "inverter": {"storage_mode": "self_use"}},
    "control-stopped": {"state": SAVER, "condition": "stopped", "text": "Stopped. The last battery window stays in force",
                        "reason": "refused", "writes": 3, "lowest": 0, "highest": 20000},
    "control-topup": {"state": SAVER, "condition": "active", "text": "Active", "strategy": "topup",
                      "lowest": 2000, "highest": 20000, "writes": 2},
    "control-loop": {"state": SAVER, "condition": "active", "text": "Active", "strategy": "loop", "lowest": 600, "highest": 600,
                     "writes": 31, "passive_timeout_s": 3600, "timeout_action": "previous"},
    "control-limited": {"state": SAVER, "condition": "active", "text": "Active", "lowest": 0, "highest": 20000, "writes": 2,
                        "inverter": {"export_limit_on": True, "export_limit": 5000}, "export_request": "done"},
    "control-other-mode": {"state": SAVER, "condition": "not_passive", "text": "The inverter is not in passive mode, so nothing is written",
                           "inverter": {"storage_mode": None}, "export_request": "refused"},
    "control-timing": {"state": SAVER, "condition": "not_passive", "text": "The inverter is not in passive mode, so nothing is written",
                       "inverter": {"storage_mode": "timing", "timing": "0 on 22:00-06:00 3000 on 18:00-21:30 2500"},
                       "rules": {"timing": ["1 on 12:00-14:00 2000 on 07:00-09:00 1500", "2 off 00:00-00:00 0 off 00:00-00:00 0",
                                            "3 off 00:00-00:00 0 off 00:00-00:00 0"]}},
    "control-time-of-use": {"state": SAVER, "condition": "not_passive", "text": "The inverter is not in passive mode, so nothing is written",
                            "inverter": {"storage_mode": "time_of_use", "time_of_use": "2 on 22:30-05:15 80 3500 01-01 12-31 12345"},
                            "rules": {"time_of_use": ["0 on 13:00-15:00 100 3000 01-01 12-31 67", "1 on 02:00-05:00 60 2500 01-01 01-01 1234567",
                                                      *(f"{n} off 00:00-00:00 0 0 00-00 00-00 0" for n in range(3, 8))]}},
    "control-peak-shaving": {"state": SAVER, "condition": "not_passive", "text": "The inverter is not in passive mode, so nothing is written",
                             "inverter": {"storage_mode": "peak_shaving", "peak_shaving": "5000 3000"}},
    "control-taken-over": {"state": {"enabled": True, "mode": "monitor"}},
    "control-refuse": {"state": {"enabled": True, "mode": "monitor"}, "refuse_all": True},
}

# What the inverter holds, after the scene's own
INVERTER_MODES = ("self_use", "time_of_use", "timing", "passive", "peak_shaving", "export_first")
INVERTER_DEFAULTS = {"storage_mode": "passive", "export_limit_on": False, "export_limit": 0,
                     "peak_shaving": "0 0", "timing": "0 on 00:01-23:00 1000 on 23:01-23:59 1000",
                     "time_of_use": "0 off 00:00-02:00 90 4000 10-01 02-28 1234567"}
# What schedule.h describes. The limits of the numbers are the firmware's business.
TIME, DAY = r"([01]\d|2[0-3]):[0-5]\d", r"(0[1-9]|1[0-2])-(0[1-9]|[12]\d|3[01])"
PART = rf"(on|off) {TIME}-{TIME} \d{{1,5}}"
SCHEDULES = {"peak_shaving": r"[1-9]\d{2,4} [1-9]\d{2,4}", "timing": rf"[0-3] {PART} {PART}",
             "time_of_use": rf"[0-7] (on|off) {TIME}-{TIME} ([3-9]\d|100) [1-9]\d{{2,4}} {DAY} {DAY} 1?2?3?4?5?6?7?(?<! )"}
EMPTY_RULES = {"timing": "{} off 00:00-00:00 0 off 00:00-00:00 0", "time_of_use": "{} off 00:00-00:00 0 0 00-00 00-00 0"}
INVERTER_STATE = {}
HIDDEN_RULES = {}

CONTROL_STATE = dict(CONTROL_DEFAULTS)
CONTROL_STATE["writes"] = 0


def inverter_state(scene):
    return {**INVERTER_DEFAULTS, **CONTROL_SCENES.get(scene, {}).get("inverter", {}), **INVERTER_STATE}


def control_is_valid(s):
    """Port of ControlSettings::isValid() from control_settings.cpp."""
    mode_ok = s["mode"] in ("monitor", "auto", "battery_saver", "charge", "standby")
    if not mode_ok:
        return False
    if not (-MOST_WATTS <= s["charge_power"] <= MOST_WATTS):
        return False
    if not (LEAST_AUTO_LIMIT <= s["auto_limit"] <= MOST_WATTS):
        return False
    if not (0 <= s["saver_max_power"] <= MOST_WATTS):
        return False
    if not (0 <= s["charge_floor"] <= HIGHEST_FLOOR):
        return False
    if not (s["charge_target"] >= s["charge_floor"] + LEAST_TOP_UP and s["charge_target"] <= 100):
        return False
    if not (0 <= s["top_up_power"] <= s["saver_max_power"]):
        return False
    return True


def open_scene(scene):
    """Starts it from the beginning: what was changed in another one must not be left over."""
    STATE.update(scene=scene, chosen=None, pace=5, access="write 192.168.111.222" if scene == "control-taken-over" else "read",
                 taken_over=scene == "control-taken-over")
    CONTROL_STATE.clear()
    INVERTER_STATE.clear()
    HIDDEN_RULES.clear()
    DEYE_STATE.clear()
    MESSAGES.update(state="off", notable=[], reads=[])
    for kind, lines in CONTROL_SCENES.get(scene, {}).get("rules", {}).items():
        HIDDEN_RULES.update({(kind, line[0]): line for line in lines})
    CONTROL_STATE.update(CONTROL_DEFAULTS, writes=0, asks=scene == "deye-saver-changed", experimental=scene in DEYES[2:])
    CONTROL_STATE.update(CONTROL_SCENES.get(scene, {}).get("state", {}))


def apply_control_command(key, value):
    """Port of applyCommand() from control_commands.cpp. Returns True on success."""
    scene = STATE["scene"]
    if scene in CONTROL_SCENES and CONTROL_SCENES[scene].get("refuse_all"):
        return False
    if scene in DEYES and key in DEYE_SETTINGS:
        return change_deye(key, value)
    changed = dict(CONTROL_STATE)
    if key == "control":
        if value == "on":
            changed["enabled"] = True
        elif value == "off":
            changed["enabled"] = False
        else:
            return False
    elif key == "experimental":
        if value not in ("on", "off") or scene not in DEYES[1:] or (value == "on" and not changed["enabled"]):
            return False
        changed.update(experimental=value == "on", mode="monitor")
    elif key == "battery_mode":
        if value not in offered(scene).get("modes", []):
            return False
        changed.update(mode=value, asks=changed["asks"] and value != "monitor")
    elif key == "forget_before":
        if value != "yes" or not changed["asks"]:
            return False
        changed["asks"] = False
    elif key == "storage_mode":
        if value not in INVERTER_MODES or (value == "peak_shaving" and inverter_state(scene)["peak_shaving"] == "0 0"):
            return False
        INVERTER_STATE.update(storage_mode=value)
        return True
    elif key in SCHEDULES:
        now = inverter_state(scene)[key]
        if not re.fullmatch(SCHEDULES[key], value) or (key in EMPTY_RULES and value[0] != now[0]):
            return False
        one_at_a_time(INVERTER_STATE.get("schedule_request"))
        INVERTER_STATE.update({key: value, "schedule_request": ["waiting", "done"]})
        return True
    elif key in ("timing_slot", "time_of_use_slot"):
        kind = key[:-5]
        if not re.fullmatch("[0-3]" if kind == "timing" else "[0-7]", value):
            return False
        one_at_a_time(INVERTER_STATE.get("schedule_request"))
        HIDDEN_RULES[kind, inverter_state(scene)[kind][0]] = inverter_state(scene)[kind]
        INVERTER_STATE.update({kind: HIDDEN_RULES.get((kind, value), EMPTY_RULES[kind].format(value)), "schedule_request": ["waiting", "done"]})
        return True
    elif key == "export_limit":
        if not value.isdigit() or int(value) > MOST_WATTS or int(value) % 100:
            return False
        INVERTER_STATE.update(export_limit_on=True, export_limit=int(value))
        return True
    elif key == "export_limit_on":
        if value not in ("on", "off") or (value == "on" and not inverter_state(scene)["export_limit"]):
            return False
        INVERTER_STATE.update(export_limit_on=value == "on")
        return True
    else:
        # Number settings
        ranges = {
            "charge_power": (-MOST_WATTS, MOST_WATTS, 100),
            "auto_limit": (LEAST_AUTO_LIMIT, MOST_WATTS, 100),
            "saver_max_power": (0, MOST_WATTS, 100),
            "charge_floor": (0, HIGHEST_FLOOR, 1),
            "charge_target": (LEAST_TOP_UP, 100, 1),
            "top_up_power": (0, MOST_WATTS, 100),
        }
        if key not in ranges:
            return False
        lo, hi, step = ranges[key]
        try:
            v = int(value)
        except (ValueError, TypeError):
            return False
        if v < lo or v > hi:
            return False
        changed[key] = v
    if not control_is_valid(changed):
        return False
    CONTROL_STATE.update(changed)
    STATE["taken_over"] = False
    CONTROL_STATE["writes"] = CONTROL_STATE.get("writes", 0) + 1
    return True


OFF_ON, NO_YES, SOURCES = ["Off", "On"], ["No", "Yes"], ["Solar", "Grid", "Generator", "Grid, generator"]
WORK_MODES = ["Export first", "Zero export to load", "Zero export to CT"]
ABOUT = {"inverter_mode": ["Sells what the house does not need. With time of use, it can sell from the battery, too.",
                           "Supplies only what is wired to the backup output. The rest of the house buys from the grid.",
                           "Supplies the whole house. Needs the current sensor (CT) at the grid connection."],
         **{f"slot{n}_source": ["Use the battery", "Charge from the grid", "Charge from the generator", "Charge from both"] for n in range(1, 7)}}
# Key: name, present value, and the choices, or the range and unit (firmware/inverter/profiles/deye/sections.cpp)
DEYE_SETTINGS = {
    "inverter_mode": ("Work mode", "Zero export to load", WORK_MODES),
    "sell_solar": ("Sells spare solar power", "No", NO_YES),
    "sell_power": ("Most power sold", "9000", (0, 65535, "W")),
    "slots": ("Time of use", "On", OFF_ON),
    "slots_days": ("Days of time of use", "12345", "days"),
    **{f"slot{n + 1}_{key}": value for n in range(6) for key, value in {
        "time": (f"Start of slot {n + 1}", f"{n * 4:02}:00", "time"),
        "charge": (f"Battery in slot {n + 1}", "20" if n else "80", (0, 100, "%")),
        "power": (f"Power in slot {n + 1}", "12000" if n else "5000", (0, 32000, "W")),
        "source": (f"Slot {n + 1} charges from", "Solar" if n else "Grid", SOURCES)}.items()},
    "grid_shaving": ("Peak shaving from the grid", "On", OFF_ON),
    "grid_shaving_power": ("Grid limit (peak shaving)", "5000", (0, 16000, "W")),
    "gen_shaving": ("Peak shaving from the generator", "Off", OFF_ON),
    "gen_shaving_power": ("Generator limit (peak shaving)", "3000", (0, 16000, "W")),
}
DEYE_STATE = {}  # what was changed, and "request" with what became of it


def one_at_a_time(request):
    if request and request[0] == "waiting":
        raise AssertionError("the page sent a change before the one before it was done")


def told(request):
    """What became of a change: each look at it brings the next word, and the last one stays."""
    return request.pop(0) if len(request) > 1 else request[0]


def change_deye(key, value):
    kind = DEYE_SETTINGS[key][2]
    fits = (value in kind if isinstance(kind, list) else re.fullmatch(r"([01]\d|2[0-3]):[0-5][05]", value) if kind == "time"
            else re.fullmatch("(?=.)1?2?3?4?5?6?7?", value) if kind == "days" else value.isdigit() and kind[0] <= int(value) <= kind[1])
    if not fits or not CONTROL_STATE["enabled"]:
        return False
    one_at_a_time(DEYE_STATE.get("request"))
    refused = key == "slot6_power"  # to try what the page does then
    DEYE_STATE.update({"request": ["waiting", "refused" if refused else "done"], "setting": key}, **({} if refused else {key: value}))
    return True


def deye_plan(value):
    """What battery saver changes: writePlan() in state_saver.cpp, with the states of profiles/deye/battery.cpp."""
    if STATE["scene"] == "deye":
        return {"saver": []}
    had = CONTROL_STATE["mode"] == "battery_saver"
    target = f"{CONTROL_STATE['charge_target']} %"
    rows = [(f"Slot {n} charges from", value(f"slot{n}_source"), "Solar", "Grid") for n in range(1, 7)]
    rows += [(f"Battery in slot {n}", f"{value(f'slot{n}_charge')} %", "100 %", target) for n in range(1, 7)]
    rows += [("Time of use", value("slots"), "On", "On"), ("Days of time of use", "Mon Tue Wed Thu Fri", "Every day", "Every day")]
    return {"saver": [{"name": name, "now": hold if had else now, **({"had": now} if had else {}), "hold": hold, "topup": topup} for name, now, hold, topup in rows],
            "advice": "Grid charging must be allowed in the battery menu on the inverter\u2019s display, too. How fast it charges is set there as well. Time of use needs at least one day before you start."}


def deye_json():
    def value(key):
        return DEYE_STATE.get(key, DEYE_SETTINGS[key][1])

    def cell(key, text="{}"):
        return [text.format(value(key)), key]

    def minutes(text):
        return int(text[:2]) * 60 + int(text[3:])

    mode = value("inverter_mode") + (", time of use" if value("slots") == "On" else "")
    slots = [[[f"{value(f'slot{n}_time')} to {value(f'slot{n % 6 + 1}_time')}", f"slot{n}_time"], cell(f"slot{n}_charge", "{} %"),
              cell(f"slot{n}_power", "{} W"), cell(f"slot{n}_source"),
              {"from": minutes(value(f"slot{n}_time")), "to": minutes(value(f"slot{n % 6 + 1}_time")), "level": int(value(f"slot{n}_charge")),
               "charges": value(f"slot{n}_source") != "Solar"}] for n in range(1, 7)]
    days = " ".join("Mon Tue Wed Thu Fri Sat Sun".split()[int(day) - 1] for day in value("slots_days"))
    settings = []
    for key, (name, _, kind) in DEYE_SETTINGS.items() if CONTROL_STATE["enabled"] else ():
        more = {"kind": "choice", "options": kind} if isinstance(kind, list) else {"kind": kind} if isinstance(kind, str) else \
            {"kind": "number", "lowest": kind[0], "highest": kind[1], "unit": kind[2]}
        settings.append({"key": key, "name": name, "value": value(key), **more, **({"about": ABOUT[key]} if key in ABOUT else {})})
    return {"settings": settings, **deye_plan(value), "sections": [
        {"drawer": "Inverter mode", "title": "Mode", "state": mode, "rows": [["Mode", [mode, "inverter_mode"]]]},
        {"drawer": "Inverter mode", "title": "Time of use", "state": value("slots"), "head": [[days, "slots_days"], "Battery", "Power", "Charges from"],
         "rows": [["Time of use", cell("slots"), "", ""]] + slots},
        {"drawer": "Inverter mode", "title": "Peak shaving", "state": "On", "rows": [
            ["From the grid", cell("grid_shaving"), cell("grid_shaving_power", "Up to {} W")],
            ["From the generator", cell("gen_shaving"), cell("gen_shaving_power", "Up to {} W")]]},
        {"drawer": "Export limit", "title": "Selling", "state": "Nothing is sold", "rows": [
            ["Sells spare solar power", cell("sell_solar")], ["Most power sold", cell("sell_power", "{} W")]]},
        # One that the page has never heard of
        {"drawer": "Wind turbine", "title": "Brake", "state": "Released", "rows": [["Brake", "Released"]]}]}


def sections_json(scene):
    """Return the /solar/sections.json payload: how the inverter is set."""
    if scene in ("unknown", "table-only"):
        return {"sections": [], "settings": []}
    if scene in DEYES:
        return deye_json()
    shown = inverter_state(scene)
    rules = {kind: [shown[kind] if shown[kind][0] == str(n) else HIDDEN_RULES.get((kind, str(n))) for n in range(count)]
             for kind, count in (("timing", 4), ("time_of_use", 8))}
    return {"settings": [], "rules": rules, "sections": [
        {"drawer": "Inverter mode", "title": "Mode", "state": "Passive", "rows": [["Mode", "Passive"]]},
        {"drawer": "Inverter mode", "title": "Peak shaving", "state": "Set", "rows": [["Most from the grid", "5000 W"], ["Most to the grid", "5000 W"]]},
        {"drawer": "Export limit", "title": "Selling", "state": "No limit", "rows": [["Most power sold", "No limit"]]}]}


def offered(scene):
    """What the inverter's profile offers (addOffered() in control_commands.cpp)."""
    if scene in DEYES:
        if scene == "deye":
            return {}
        if not CONTROL_STATE["experimental"]:
            return {"experimental": "off"}
        return {"experimental": "on", "modes": ["monitor", "battery_saver"], "fields": ["charge_floor", "charge_target"]}
    return {"modes": list(BATTERY_MODES), "fields": [key for key in CONTROL_DEFAULTS if key not in ("enabled", "mode")], "storage_modes": list(INVERTER_MODES)}


def control_json(scene):
    """Return the /solar/control.json payload for the scene."""
    state = dict(CONTROL_STATE)
    sc = dict(CONTROL_SCENES.get(scene, {}))
    sc.pop("state", None)
    sc.pop("refuse_all", None)
    sc.pop("inverter", None)
    sc.pop("rules", None)
    writes = sc.pop("writes", 0)
    out = {key: state[key] for key in CONTROL_DEFAULTS}
    if scene in DEYES:
        request = DEYE_STATE.get("request", [])
        setting = {"setting": DEYE_STATE["setting"], "setting_request": told(request)} if request else {}
        if scene == "deye":
            return {**out, "condition": "not_supported", "text": "This inverter cannot be controlled", "writes_hour": 0, "writes": 0, **setting}
        if state["enabled"] and state["asks"]:
            return {**out, **offered(scene), "condition": "stopped", "reason": "changed_meanwhile", "text": TEXT_ASKS, "writes_hour": 0, "writes": 0}
        saves = state["enabled"] and state["mode"] == "battery_saver"
        return {**out, **offered(scene), "condition": "active" if saves else "monitoring" if state["enabled"] else "off",
                "text": "Active" if saves else "Monitoring only. Nothing is written" if state["enabled"] else "Off", **({"strategy": "hold"} if saves else {}),
                "writes_hour": 0, "writes": 0, **setting}
    out.update(offered(scene), condition="monitoring" if state["enabled"] else "off", text=TEXT_MONITORING if state["enabled"] else TEXT_OFF,
               writes_hour=writes, writes=writes, **{k: told(v) if k == "schedule_request" else v for k, v in inverter_state(scene).items() if v is not None})
    if state["enabled"]:
        out["passive_timeout_s"] = 0
        out.update(sc)
        out.update({"taken_over": True} if STATE["taken_over"] else {})
    return out


# As /solar/models.json of a logger
MODELS = [
    ["sofar-g3", "Sofar G3 / HYD", True],
    ["sofar-hyd-es", "Sofar HYD-ES (untested)", True],
    ["deye-string", "Deye string inverter (untested)", True],
    ["deye-1p-hybrid", "Deye single-phase hybrid (untested)", True],
    ["deye-micro", "Deye microinverter (untested)", True],
    ["deye-3p-lv", "Deye three-phase hybrid, 48 V battery", True],
    ["deye-3p-hv", "Deye three-phase hybrid, high-voltage battery (untested)", True],
    ["afore-2mppt", "afore 2mppt", False],
    ["afore-bntxxxktl-2mppt", "afore BNTxxxKTL-2mppt", False],
    ["afore-hybrid", "afore hybrid", False],
    ["anenji-hybrid", "ANENJI Hybrid", False],
    ["astro-energy-micro", "Astro-Energy TM-L series", False],
    ["chint-cps-scetl", "CHINT CPS-SCETL", False],
    ["deye-hybrid-v2", "Deye SG0*LP1, variant 2", False],
    ["deye-p3-v3", "Deye SG0*HP3", False],
    ["hinen-hybrid", "Hinen H5000", False],
    ["invt-xd-tl", "invt xd-tl", False],
    ["kstar-hybrid", "KSTAR Hybrid Inverter", False],
    ["maxge-string", "maxge string", False],
    ["megarevo-r-3h", "megarevo r-3h", False],
    ["pylontech-force", "Pylontech Force H1", False],
    ["pylontech-force-v2", "Pylontech Force H2", False],
    ["pylontech-force-v3", "Pylontech Force H3", False],
    ["renon-ifl", "renon ifl", False],
    ["sofar-hybrid", "sofar hybrid, variant 1", False],
    ["sofar-string", "sofar string", False],
    ["solarman-dtsd422-d3", "solarman dtsd422-d3", False],
    ["solis-1p-5g", "solis 1p-5g", False],
    ["solis-3p-4g", "solis 3p-4g", False],
    ["solis-3p-5g", "solis 3p-5g", False],
    ["solis-hybrid", "solis hybrid", False],
    ["solis-s6-gr1p", "solis s6-gr1p", False],
    ["srne-asf", "SRNE ASF", False],
    ["swatten-sih-th", "swatten sih-th", False],
    ["tsun-tsol-ms", "tsun tsol-ms", False],
]


def now_s():
    return time.time() - STATE["start"]


def clamp(x, lo, hi):
    return max(lo, min(hi, x))


def fmt_val(x, ndigits):
    if x is None:
        return None
    return round(x, ndigits)


# --- Scene definitions: (pv, load, grid, battery, soc, loss) ---
# Physics: inverter_power = pv - battery - loss; load = inverter_power - grid
# battery > 0 = charging; grid > 0 = exporting

def scene_values(scene):
    """Return dict of live values, or None for unknown/table-only (no values)."""
    if scene in ("unknown", "table-only"):
        return None  # No values at all

    has_battery = scene not in ("no-battery",)
    has_3phase = scene not in ("single-phase",)

    if scene == "day":
        pv, load, bat, soc = 470, 870, 0, 80
    elif scene == "night" or scene in DEYES:
        pv, load, bat, soc = 0, 320, 0, 80
    elif scene == "charging":
        pv, load, bat, soc = 4200, 800, 3200, 65
    elif scene == "charging-grid":
        pv, load, bat, soc = 1000, 800, 2000, 40
    elif scene == "discharging":
        pv, load, bat, soc = 0, 1200, -1200, 55
    elif scene == "export":
        pv, load, bat, soc = 5000, 800, 2000, 90
    elif scene == "no-battery":
        pv, load, bat, soc = 2000, 1500, 0, 0
    elif scene == "single-phase":
        pv, load, bat, soc = 2000, 1500, 0, 80
    elif scene == "fault":
        pv, load, bat, soc = 0, 0, 0, 80
    elif scene == "silent":
        pv, load, bat, soc = 0, 0, 0, 80
    elif scene in ("fresh", "first-hour"):
        pv, load, bat, soc = 470, 870, 0, 80
    elif scene == "hot":
        pv, load, bat, soc = 3000, 1200, 1500, 70
    elif scene == "all-sources":  # the house takes more than sun and battery give together
        pv, load, bat, soc = 600, 3600, -1500, 55
    elif scene == "control-topup":
        pv, load, bat, soc = 300, 500, 2000, 62
    else:
        pv, load, bat, soc = 470, 870, 0, 80

    loss = 140 if pv > 0 else 0  # inverter loss only when producing
    # inverter_power = pv - battery - loss
    inv_p = pv - bat - loss
    # grid = inverter_power - load
    grid = inv_p - load

    v = {}
    v["pv_power"] = pv
    v["load_power"] = load
    v["grid_power"] = grid
    v["inverter_power"] = inv_p
    v["inverter_loss"] = loss

    if has_battery:
        v["battery_power"] = bat
        v["battery_soc"] = soc
        v["battery_voltage"] = 399.3
        v["battery_current"] = round(bat / 399.3, 2) if abs(bat) > 30 else 0.01
        v["battery_temperature"] = 58 if scene == "hot" else 28
        v["battery_soh"] = 70 if scene == "hot" else 98
        v["battery_cycles"] = 440
        v["battery_capacity"] = 14.5
        v["battery_reserve"] = 20
        v["battery_minutes"] = 95 if bat > 30 else (120 if bat < -30 else None)
        v["backup_minutes"] = 700
    else:
        v["battery_power"] = None
        v["battery_soc"] = None

    # Today's energy (kWh) — consistent with live power
    if scene == "day":
        v["solar_today"] = 0.83; v["solar_total"] = 79918.5
        v["load_today"] = 12.83; v["load_total"] = 410200.0
        v["import_today"] = 13.38; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 0.05; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0
    elif scene == "night":
        v["solar_today"] = 0.0; v["solar_total"] = 79918.5
        v["load_today"] = 12.83; v["load_total"] = 410200.0
        v["import_today"] = 13.38; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 0.0; v["charge_total"] = 88000.0
            v["discharge_today"] = 2.1; v["discharge_total"] = 79000.0
    elif scene == "charging":
        v["solar_today"] = 18.5; v["solar_total"] = 79918.5
        v["load_today"] = 8.2; v["load_total"] = 410200.0
        v["import_today"] = 2.0; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 10.3; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0
    elif scene == "charging-grid":
        v["solar_today"] = 5.2; v["solar_total"] = 79918.5
        v["load_today"] = 6.0; v["load_total"] = 410200.0
        v["import_today"] = 8.0; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 6.5; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0
    elif scene == "export":
        v["solar_today"] = 22.0; v["solar_total"] = 79918.5
        v["load_today"] = 6.0; v["load_total"] = 410200.0
        v["import_today"] = 0.0; v["import_total"] = 150200.0
        v["export_today"] = 12.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 4.0; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0
    elif scene == "discharging":
        v["solar_today"] = 0.0; v["solar_total"] = 79918.5
        v["load_today"] = 14.5; v["load_total"] = 410200.0
        v["import_today"] = 0.0; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 0.0; v["charge_total"] = 88000.0
            v["discharge_today"] = 8.2; v["discharge_total"] = 79000.0
    elif scene in ("no-battery", "single-phase"):
        v["solar_today"] = 12.5; v["solar_total"] = 79918.5
        v["load_today"] = 15.0; v["load_total"] = 410200.0
        v["import_today"] = 3.0; v["import_total"] = 150200.0
        v["export_today"] = 0.5; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 0.0; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0
    elif scene == "fault":
        v["solar_today"] = 0.0; v["solar_total"] = 79918.5
        v["load_today"] = 0.0; v["load_total"] = 410200.0
        v["import_today"] = 0.0; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 0.0; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0
    elif scene == "silent":
        v["solar_today"] = 0.0; v["solar_total"] = 79918.5
        v["load_today"] = 0.0; v["load_total"] = 410200.0
        v["import_today"] = 0.0; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 0.0; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0
    elif scene in ("fresh", "first-hour"):
        v["solar_today"] = 0.83; v["solar_total"] = 79918.5
        v["load_today"] = 12.83; v["load_total"] = 410200.0
        v["import_today"] = 13.38; v["import_total"] = 150200.0
        v["export_today"] = 0.0; v["export_total"] = 2200.0
        if has_battery:
            v["charge_today"] = 0.05; v["charge_total"] = 88000.0
            v["discharge_today"] = 0.0; v["discharge_total"] = 79000.0

    elif scene == "all-sources":
        v["solar_today"] = 6.0; v["load_today"] = 14.0; v["import_today"] = 5.0; v["export_today"] = 0.0
        v["charge_today"] = 0.5; v["discharge_today"] = 4.0

    # Self-sufficiency / self-consumption
    if v.get("load_today", 0) and v.get("import_today") is not None:
        if v["load_today"] > 0.1:
            v["self_sufficiency"] = clamp(
                round((v["load_today"] - v["import_today"]) / v["load_today"] * 100), 0, 100)
        else:
            v["self_sufficiency"] = None
    if v.get("solar_today", 0) and v.get("export_today") is not None:
        if v["solar_today"] > 0.1:
            v["self_consumption"] = clamp(
                round((v["solar_today"] - v["export_today"]) / v["solar_today"] * 100), 0, 100)
        else:
            v["self_consumption"] = None

    # PV strings
    if pv > 0:
        v["pv1_voltage"] = 512.7; v["pv1_current"] = 0.49; v["pv1_power"] = 250
        v["pv2_voltage"] = 510.2; v["pv2_current"] = 0.43; v["pv2_power"] = 220
    else:
        v["pv1_voltage"] = 0.0; v["pv1_current"] = 0.0; v["pv1_power"] = 0
        v["pv2_voltage"] = 0.0; v["pv2_current"] = 0.0; v["pv2_power"] = 0

    v["grid_frequency"] = 49.97
    if has_3phase:
        v["l1_voltage"] = 237.5; v["l1_current"] = 2.06; v["l1_power"] = -460
        v["l2_voltage"] = 238.1; v["l2_current"] = 1.98; v["l2_power"] = -450
        v["l3_voltage"] = 236.9; v["l3_current"] = 2.11; v["l3_power"] = -470
        v["phase_imbalance"] = 20
    else:
        v["l1_voltage"] = 237.5; v["l1_current"] = 6.3; v["l1_power"] = grid
        v["phase_imbalance"] = None

    v["inverter_temperature"] = 80 if scene == "hot" else 49
    v["heatsink_temperature"] = 70 if scene == "hot" else 42
    v["pv_insulation"] = 436
    return v


def assert_physics(v):
    """Assert inverter_power = pv - battery - loss and load = inverter_power - grid."""
    pv = v.get("pv_power", 0) or 0
    bat = v.get("battery_power") or 0
    loss = v.get("inverter_loss", 0) or 0
    inv = v.get("inverter_power", 0) or 0
    load = v.get("load_power", 0) or 0
    grid = v.get("grid_power", 0) or 0
    assert abs(inv - (pv - bat - loss)) < 2, \
        f"inv={inv} != pv={pv}-bat={bat}-loss={loss}={pv-bat-loss}"
    assert abs(load - (inv - grid)) < 2, \
        f"load={load} != inv={inv}-grid={grid}={inv-grid}"


# --- 24-hour history curves ---

def history_curves(scene):
    """Return dict of pv/load/grid/battery/soc arrays, 288 points, oldest first.
    Physics asserted for each point. 'now' at the right edge = live values."""
    has_battery = scene not in ("no-battery",)
    has_3phase = scene not in ("single-phase",)
    loss = 140

    # Get live values for the right edge
    live = scene_values(scene)
    if live is None:
        return {"pv": [None]*288, "load": [None]*288, "grid": [None]*288,
                "battery": [None]*288, "soc": [None]*288}

    live_pv = live.get("pv_power", 0) or 0
    live_load = live.get("load_power", 0) or 0
    live_bat = live.get("battery_power") or 0
    live_soc = live.get("battery_soc") or 0
    live_grid = live.get("grid_power", 0) or 0

    pv, load, grid, battery, soc = [], [], [], [], []
    rng = random.Random(42)  # fixed seed for reproducibility

    for i in range(288):
        step_age = (287 - i) * 300 + 120
        now = time.localtime()
        hour = (now.tm_hour + now.tm_min / 60 - step_age / 3600) % 24

        # Solar bell curve 07:30-16:30 with cloud noise
        if 7.5 <= hour <= 16.5:
            frac = (hour - 7.5) / 9.0
            sun = math.sin(frac * math.pi)
            cloud = 1.0 + rng.uniform(-0.15, 0.15)
            pv_w = max(0, round(sun * 4500 * cloud))
        else:
            pv_w = 0

        # Home: base load + morning/evening peaks + noise
        base = 500
        morning = 400 * math.exp(-((hour - 8) ** 2) / 2)
        evening = 600 * math.exp(-((hour - 19) ** 2) / 2)
        load_w = round(base + morning + evening + rng.uniform(-50, 50))
        load_w = max(100, load_w)

        # Battery: charge by surplus until full, discharge to reserve
        if has_battery:
            if pv_w > load_w + 100:  # surplus
                bat_w = min(3000, pv_w - load_w - loss)
                bat_w = round(bat_w * 0.8)
            elif pv_w < load_w - 100:  # deficit
                bat_w = -min(3000, load_w - pv_w)
                bat_w = round(bat_w * 0.7)
            else:
                bat_w = 0
            # SOC as integral of battery power (simplified)
            soc_v = 50 + 30 * math.sin((hour - 13) / 24 * 2 * math.pi)
            soc_v = clamp(soc_v, 15, 95)
        else:
            bat_w = None
            soc_v = None

        # Physics: inv = pv - bat - loss; grid = inv - load
        bat_for_calc = bat_w if bat_w else 0
        pt_loss = 140 if pv_w > 0 else 0
        inv_p = pv_w - bat_for_calc - pt_loss
        grid_w = inv_p - load_w

        pv.append(pv_w)
        load.append(load_w)
        grid.append(grid_w)
        battery.append(bat_w)
        soc.append(round(soc_v) if soc_v is not None else None)

    # Override the last point with live values so "now" matches
    pv[-1] = live_pv
    load[-1] = live_load
    grid[-1] = live_grid
    battery[-1] = live_bat
    soc[-1] = round(live_soc) if live_soc else None

    # Assert physics for every non-null point
    for i in range(288):
        p = pv[i] if pv[i] else 0
        b = battery[i] if battery[i] else 0
        l = load[i] if load[i] else 0
        g = grid[i] if grid[i] else 0
        # Loss only when producing
        pt_loss = 140 if p > 0 else 0
        inv = p - b - pt_loss
        assert abs(l - (inv - g)) < 5, \
            f"history[{i}]: load={l} != inv={inv}-grid={g}={inv-g}"

    return {"pv": pv, "load": load, "grid": grid, "battery": battery, "soc": soc}


def solar_json(scene):
    inv = {
        "link": "online",
        "model": "Sofar G3 / HYD",
        "serial": "SP1ES23X000123",
        "software": "V120005",
        "state": "On grid",
        "mode": "Passive",
        "fault": False,
        "faults": [],
        "silent_s": 0,
        "battery_rated_cycles": 8000,
    }
    if scene == "silent":
        inv["link"] = "silent"
        inv["silent_s"] = 720
        inv["state"] = ""
        inv["mode"] = ""
    elif scene == "fault":
        inv["fault"] = True
        inv["faults"] = ["ID002 Grid undervoltage"]
        inv["state"] = "Fault"
    elif scene == "unknown":
        inv["link"] = "unknown"
        inv["model"] = ""
        inv["serial"] = ""
        inv["software"] = ""
        inv["state"] = ""
        inv["mode"] = ""
    elif scene == "table-only":
        inv["model"] = "Solis 3p-4g"
        inv["serial"] = ""
        inv["software"] = ""
        inv["state"] = ""
        inv["mode"] = ""

    elif scene in DEYES:
        inv["model"] = "Deye three-phase hybrid, 48 V battery"
        inv["mode"] = sections_json(scene)["sections"][0]["state"]
        inv["faults"] = ["W31 Battery lost"] if scene == "deye" else []
        for key in ("software", "battery_rated_cycles"):
            del inv[key]

    values = scene_values(scene)
    if values is not None:
        assert_physics(values)

    if scene in DEYES:
        values.update(battery_charge_limit=0, battery_discharge_limit=100)

    logger = {
        "name": "LSW-3",
        "version": "2026.12.27.1940",
        "uptime_s": int(now_s()) + 1003,
        "rssi": -61,
        "mqtt": "connected",
        "storage": {"fault": "failed", "fresh": "no_chip"}.get(scene, "working"),
        "behind": scene == "night",
        "restart": "crash" if scene == "fault" else "power",
        **({} if scene in ("silent", "fresh") else {"time": int(time.time())}),
        "clients": 1,
        "client_reads": 120,
        "answers": 1007,
        "failed": 7,
        "baud": 115200,
        "power_interval": STATE["pace"],
        "free_memory": 122000,
        "access": STATE["access"],
        **({"outside": OUTSIDE} if scene == "control-taken-over" else {}),
    }
    inv = {k: v for k, v in inv.items() if v != ""}  # the firmware leaves out what it does not know
    return {"inverter": inv, "values": {} if scene == "silent" else values or {}, "logger": logger}


def history_json(scene):
    curves = history_curves(scene)
    points = {"fresh": 2, "first-hour": 10}.get(scene)  # the logger has just started
    if points:
        curves = {key: values[-points:] for key, values in curves.items()}
    return {"step_s": 300, "newest_age_s": 120,
            "pv": curves["pv"], "load": curves["load"],
            "grid": curves["grid"], "battery": curves["battery"],
            "soc": curves["soc"]}


DETAILS_ITEMS = [
    ["PV1 voltage", "512.7", "V"],
    ["PV1 current", "0.49", "A"],
    ["PV1 power", "250", "W"],
    ["PV2 voltage", "510.2", "V"],
    ["PV2 current", "0.43", "A"],
    ["PV2 power", "220", "W"],
    ["Grid frequency", "49.97", "Hz"],
    ["Battery voltage", "399.3", "V"],
    ["Battery current", "0.01", "A"],
    ["Battery temperature", "28", "\u00b0C"],
    ["Battery SOH", "98", "%"],
    ["Battery cycles", "440", ""],
    ["Inverter temperature", "49", "\u00b0C"],
    ["Heatsink temperature", "42", "\u00b0C"],
    ["PV insulation", "436", "k\u03a9"],
    ["Reactive power L1", "120", "var"],
    ["Reactive power L2", "115", "var"],
    ["Reactive power L3", "125", "var"],
    ["Power factor", "0.99", ""],
    ["DC bus voltage", "380", "V"],
    ["Internal communication", "OK", ""],
    ["BMS communication", "OK", ""],
    ["Fan speed", "0", "rpm"],
    ["Relay state", "Closed", ""],
    ["Ground fault current", "0.00", "mA"],
]


def details_json(from_n):
    page_size = 10
    items = DETAILS_ITEMS[from_n:from_n + page_size]
    next_n = from_n + page_size if from_n + page_size < len(DETAILS_ITEMS) else None
    return {"items": items, "next": next_n}


def models_json(scene):
    chosen = STATE.get("chosen")
    if scene == "unknown":
        return {"current": None, "chosen": chosen, "items": MODELS}
    if chosen:
        # Find the model name for the chosen id
        name = next((m[1] for m in MODELS if m[0] == chosen), "Unknown")
        return {"current": chosen, "chosen": chosen, "items": MODELS}
    return {"current": "sofar-g3", "chosen": None, "items": MODELS}


# --- The recorded messages (firmware/inverter/storage/message_text.h) ---
MESSAGES = {"state": "off", "notable": [], "reads": []}


def message(age_s, by, result, **more):
    now = time.time()
    return {"b": 7, "u": round(now - STATE["start"] + 90000 - age_s, 3), "t": round(now - age_s, 3), "by": by, "is": result, **more}


def record_messages():
    window = {"function": 3, "at": 0x0484, "n": 44, "sent": "01030484002C050E", "got": "010358" + "0012" * 44 + "A1B2"}
    notable = [message(90000, "logger", "started", text="Recording started, firmware 2027.01.02.0849"),
               message(89999, "logger", "found", text="Sofar G3 / HYD, 115200 baud"),
               message(300, "web-page", "refused", do="write", function=16, at=0x1120, n=1, name="Time of use: rule shown", value="3", error=3, ms=51,
                       sent="011011200001020003E030", got="0190030C01"),
               message(200, "logger", "no_answer", do="read", function=3, at=0x0445, n=8, ms=1000, sent="01030445000854E9", got=""),
               message(199, "logger", "no_answer", do="read", function=3, at=0x0445, n=8, times=12, until=round(time.time() - 150, 3),
                       sent="01030445000854E9", got=""),
               message(198, "logger", "lost", text=""),
               message(20, "192.168.111.222", "ok", do="write", function=16, at=0x1187, n=6, name="Battery window", ms=48,
                       sent="01101187000" + "60C00000000FFFFFB2E000004D2AC6B", got="0110118700067510")]
    notable[0].pop("t"), notable[1].pop("t")
    reads = [message(100 - i, "logger", "ok", do="read", ms=35, **window) for i in range(0, 90, 2)]
    reads.append(message(5, "192.168.111.222", "ok", do="read", function=3, at=0x1110, n=1, name="Inverter mode", value="3 (passive)", ms=35,
                         sent="01031110000180F3", got="0103020003F845"))
    MESSAGES.update(state="recording", notable=notable, reads=reads)


def messages_json(ring, start):
    items = MESSAGES["reads" if ring == "reads" else "notable"]
    first = int(start.split(".")[0]) if start[:1].isdigit() else 0
    end = min(len(items), first + 20)
    return {"state": MESSAGES["state"], "empty": not MESSAGES["notable"], "items": items[first:end], "next": f"{end}.12.0", "more": end < len(items)}


def order_messages(what):
    if what not in ("record", "stop", "delete") or (what == "stop") != (MESSAGES["state"] == "recording"):
        return False
    if what == "record":
        record_messages()
    elif what == "stop":
        MESSAGES["state"] = "off"
    else:
        MESSAGES.update(state="off", notable=[], reads=[])
    return True


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        from urllib.parse import urlparse, parse_qs
        parsed = urlparse(self.path)
        path = parsed.path
        qs = parse_qs(parsed.query)

        if "scene" in qs and qs["scene"][0] in SCENES:
            open_scene(qs["scene"][0])
        scene = STATE["scene"]

        if path == "/" or path == "/solar.html":
            self.serve_page()
        elif path == "/solar.json":
            if scene == "unreachable":
                self.send_error(503); return
            self.send_json(solar_json(scene))
        elif path == "/solar/history.json":
            if scene == "unreachable":
                self.send_error(503); return
            self.send_json(history_json(scene))
        elif path == "/solar/details.json":
            if scene == "unreachable":
                self.send_error(503); return
            from_n = int(qs.get("from", ["0"])[0])
            self.send_json(details_json(from_n))
        elif path == "/solar/models.json":
            if scene == "unreachable":
                self.send_error(503); return
            self.send_json(models_json(scene))
        elif path == "/solar/sections.json":
            if scene == "unreachable":
                self.send_error(503); return
            self.send_json(sections_json(scene))
        elif path == "/solar/control.json":
            if scene == "unreachable":
                self.send_error(503); return
            self.send_json(control_json(scene))
        elif path == "/solar/messages.json":
            self.send_json(messages_json(qs.get("ring", [""])[0], qs.get("from", [""])[0]))
        elif path in ("/index", "/cfg", "/ota"):
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            self.wfile.write(b"<h1>OpenBeken page</h1>")
        else:
            self.send_error(404)

    def do_POST(self):
        from urllib.parse import urlparse, parse_qs
        parsed = urlparse(self.path)
        path = parsed.path
        if path == "/solar/model":
            interval = parse_qs(parsed.query).get("interval", [""])[0]
            if interval in ("1", "2", "5", "10") and self.headers.get("X-Requested-With") == "solar":
                STATE["pace"] = int(interval)
                self.send_json({"ok": True}); return
            use_id = parse_qs(parsed.query).get("use", [""])[0]
            known = use_id == "auto" or any(m[0] == use_id for m in MODELS)
            if not known or self.headers.get("X-Requested-With") != "solar":  # as the firmware does
                self.send_error(400); return
            STATE["chosen"] = None if use_id == "auto" else use_id
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"ok": True, "use": use_id}).encode())
        elif path == "/solar/network":
            access = parse_qs(parsed.query).get("access", [""])[0]
            ok = is_access(access) and self.headers.get("X-Requested-With") == "solar"
            if ok:
                STATE["access"] = {"0": "off", "1": "read"}.get(access, access)
            self.send_response(200 if ok else 400)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"ok": ok}).encode())
        elif path == "/solar/messages":
            ok = self.headers.get("X-Requested-With") == "solar" and order_messages(parse_qs(parsed.query).get("do", [""])[0])
            self.send_response(200 if ok else 400)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"ok": ok}).encode())
        elif path == "/solar/control":
            if self.headers.get("X-Requested-With") != "solar":
                self.send_response(400)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                self.wfile.write(json.dumps({"ok": False}).encode())
                return
            qs = parse_qs(parsed.query)
            key = qs.get("key", [""])[0]
            value = qs.get("value", [""])[0]
            ok = apply_control_command(key, value)
            self.send_response(200 if ok else 400)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"ok": ok}).encode())
        else:
            self.send_error(404)

    def serve_page(self):
        try:
            html = PAGE.read_bytes()
        except FileNotFoundError:
            self.send_error(404, "solar.html not found"); return
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(html)))
        self.end_headers()
        self.wfile.write(html)

    def send_json(self, obj):
        body = json.dumps(obj).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    global PAGE
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--scene", default="day", choices=SCENES)
    ap.add_argument("--page", default=None,
                    help="Path to solar.html to serve (default: firmware/openbeken/web/solar.html)")
    args = ap.parse_args()
    if args.page:
        PAGE = Path(args.page).resolve()
    STATE["scene"] = args.scene
    STATE["start"] = time.time()
    srv = ThreadingHTTPServer(("0.0.0.0", args.port), Handler)
    print(f"web_mock on http://localhost:{args.port} scene={args.scene} page={PAGE}")
    print(f"scenes: {', '.join(SCENES)}")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
