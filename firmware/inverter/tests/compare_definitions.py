"""Checks our generated tables against ha-solarman's own code: same registers in, same values out.

  python3 compare_definitions.py HA_SOLARMAN_CHECKOUT PRINT_VALUES_PROGRAM
"""
import asyncio, collections, random, subprocess, sys, types
from pathlib import Path

import yaml

ROOT, PROGRAM = Path(sys.argv[1]), sys.argv[2]
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
import gen_definitions as gen


class Anything(types.ModuleType):
    """Stands in for Home Assistant, which the parser imports but does not need here."""
    def __getattr__(self, name):
        if name.startswith("__"):
            raise AttributeError(name)
        return type(name, (Exception,), {})


for name in ("aiofiles", "aiohttp", "voluptuous", "homeassistant", "homeassistant.util", "homeassistant.helpers",
             "homeassistant.helpers.device_registry", "homeassistant.const"):
    sys.modules[name] = Anything(name)
sys.modules["homeassistant.util"].slugify = lambda text, separator="_": gen.slug(text)
package = types.ModuleType("solarman")
package.__path__ = [str(ROOT / "custom_components" / "solarman")]
sys.modules["solarman"] = package
from solarman import common, parser

UNKNOWN = "<unknown>"
FORMATS = ["Number", "Choice", "Flags", "Ascii", "Version", "VersionHex", "Time", "TimeHex", "DateTime", "HexList", "RawList"]


async def read_yaml(path):
    return yaml.safe_load(Path(path).read_text())


parser.yaml_open = read_yaml
parser.enforce_parameters = common.enforce_parameters = lambda *_: True


def theirs(name, variant, registers):
    instance = parser.ParameterParser()
    folder = str(ROOT / "custom_components/solarman/inverter_definitions") + "/"
    asyncio.run(instance.init(folder, name + ".yaml", {"mod": variant, "mppt": 99, "l": 3, "pack": 99}))
    instance.do_validate = lambda key, value, rule: not (
        (rule.get("min") is not None and value < rule["min"]) or (rule.get("max") is not None and value > rule["max"]))
    found, called = {}, collections.Counter(gen.slug(i["name"]) for i in instance._items)
    for item in instance._items:
        if not item.get("rule") or not item.get("registers"):
            continue
        instance._items, instance._result = [item], {}
        instance.process({k: [v] for k, v in registers.items()})
        state = instance._result.get(item["key"], (None,))[0]
        name = item["name"].strip()
        name = gen.own_name(item, called)
        found[name] = None if name in found else (item, None if state == "" else state)
    return {k: v for k, v in found.items() if v}


def flags(item, raw):
    """They show the first entry when several flags are set. We list every flag that is set."""
    names = {}
    for l in item["lookup"]:
        if isinstance(l.get("bit"), int):
            names.setdefault(l["bit"], gen_safe(l["value"]))
    for l in item["lookup"]:  # a day is only named together with "Enabled"
        other = [b for b in range(32) if isinstance(l.get("key"), int) and l["key"] >> b & 1 and b not in names]
        if names and len(other) == 1:
            names[other[0]] = gen_safe(l["value"])
    nothing = [gen_safe(l["value"]) for l in item["lookup"] if l.get("key") == 0]
    raw &= item.get("mask", raw)
    return ", ".join(names.get(b, f"bit {b}") for b in range(raw.bit_length()) if raw >> b & 1) or (nothing + ["None"])[0]


def switch(item, raw):
    """As in their switch.py"""
    value = item.get("value")
    value = value if isinstance(value, dict) else {}
    return "Off" if (raw >> value["bit"] & 1 if "bit" in value else raw) == value.get(False, value.get("off", 0)) else "On"


def joined_otherwise(item, ours, their, registers):
    """Powers whose sign changed between the reads of their two words: we take the low one, which is 65,536 away."""
    parts, moved = item.get("sensors") or [{**item, "signed": None}], []
    for part in parts:
        words = part.get("registers") or []
        if "signed" not in part or not gen.are_far(words):
            continue
        low, high = (registers.get((3, r), 0) for r in words)
        value = (high - (high >> 15 << 16)) * 65536 + low
        if high in (0, 0xFFFF) and abs(value) > 50000:
            scale = part.get("scale", item.get("scale", 1))
            away = (-65536 if value > 0 else 65536) * (scale[0] if isinstance(scale, list) else scale)
            moved.append(-away if part.get("operator") == "subtract" else away)
    if not moved or UNKNOWN in (ours, their) or their is None:
        return False
    if "uint" in item and float(their) == 0:    # theirs was below zero, nobody knows how far
        return True
    expected = float(their) + sum(moved)
    return abs(float(ours) - (max(0, expected) if "uint" in item else expected)) < 1e-6


def same(form, ours, their, item, raw, hour_in_high_byte, small_registers):
    if form == "Number" and small_registers and joined_otherwise(item, ours, their, small_registers):
        return True
    if gen.never_zero(item) and raw == 0:
        return ours == UNKNOWN
    if form == "Ascii":
        their = "".join(c for c in their or "" if " " < c < "\x7f" and c not in '"\\') or None
    if ours == UNKNOWN and any("default" in (item.get(k) or {}) for k in ("range", "validation")):
        return True  # they fill in a default, we say nothing
    if form != "Flags" and (ours == UNKNOWN or their is None):
        return ours == UNKNOWN and their is None
    if form == "Time" and hour_in_high_byte:
        return ours == f"{raw >> 8:02}:{raw & 255:02}"
    if form in ("Time", "TimeHex") and len(item["registers"]) == 1:
        return ours == their
    if form == "Flags" and ours == UNKNOWN:
        return raw == (1 << 16 * len(item["registers"])) - 1
    if form == "Flags":
        return flags(item, raw).startswith(ours) if len(ours) > 150 else ours == flags(item, raw)
    if form == "Number":
        return abs(float(ours) - float(their)) <= 1e-9 * max(1, abs(float(their))) + 10 ** -min(item.get("digits") or 6, 6)
    if form == "Choice" and item.get("platform") == "switch" and "lookup" not in item:
        return ours == switch(item, raw) or ours.startswith("0x")
    if form == "Choice":
        return ours == gen_safe(their) or ours.startswith("0x")
    if form == "Ascii":
        return ours == their
    if form in ("Version", "VersionHex"):
        return ours.replace(".", "").replace("-", "") == "".join(c for c in their if c.isalnum()) or "remove" in item
    return True


def gen_safe(text):
    return "".join("_" if c in '"\\' or c < " " else c for c in str(text))


def main():
    random.seed(1)
    generator, files = gen.Generator(), []
    for path in sorted((ROOT / "custom_components/solarman/inverter_definitions").glob("*.yaml")):
        if path.stem not in gen.MERGED.values():
            generator.add(path)
    counts, missing, wrong = collections.Counter(), collections.Counter(), []
    for definition in generator.definitions:
        for round_number in range(12):
            fill = (lambda: random.choice((0, 1, 2, random.randrange(300), random.randrange(65536), 0xFFFF)))
            registers = {(code, r): fill() for code, start, n in definition["runs"] for r in range(start, start + n)}
            lines = [f"{definition['id']} {len(registers)}"] + [f"{c} {r} {v}" for (c, r), v in registers.items()]
            out = subprocess.run([PROGRAM], input="\n".join(lines), capture_output=True, text=True, check=True).stdout
            their = theirs(definition["file"], definition["variant"], registers)
            for line in out.splitlines()[1:]:
                name, form, ours = line.split("\t")
                form = FORMATS[int(form)]
                if name not in their:
                    counts["not compared"] += 1
                    missing[definition["id"]] += 1
                    continue
                item, value = their[name]
                counts[form] += 1
                raw = sum(registers.get((common.get_code(item, "read", 3), r), 0) << 16 * i for i, r in enumerate(item["registers"]))
                if not same(form, ours, value, item, raw, definition["file"] in gen.HOUR_IN_HIGH_BYTE,
                            registers if (definition["file"], definition["variant"]) in gen.SMALL_WITH_FAR_WORDS else None):
                    wrong.append(f"{definition['id']}: {name} [{form}] ours {ours!r}, theirs {value!r}")
    print(dict(counts))
    print("not compared, by definition:", dict(missing))
    print(len(wrong), "differences")
    for line in wrong[:40]:
        print(" ", line)
    sys.exit(bool(wrong))


main()
