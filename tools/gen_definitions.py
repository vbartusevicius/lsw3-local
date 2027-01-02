#!/usr/bin/env python3
"""Turn ha-solarman's inverter definitions (MIT) into tables for firmware/inverter. Needs PyYAML.

  python3 tools/gen_definitions.py HA_SOLARMAN_CHECKOUT

Every item with registers becomes a read-only value, including the ones Home Assistant would let you change.
"""
import collections, json, re, subprocess, sys
from pathlib import Path

import yaml

OUT = Path(__file__).resolve().parent.parent / "firmware" / "inverter" / "definitions"
# What we add to a definition, in the same format
OWN = Path(__file__).resolve().parent / "own_definitions"
# The second file only adds what the first does not have
MERGED = {"sofar_g3hyd": "sofar_g3"}
# ha-solarman reads these as hour * 100 + minute. A real inverter had 0x1700 for 23:00.
HOUR_IN_HIGH_BYTE = {"sofar_g3hyd"}
FORMATS = {5: "Ascii", 6: "HexList", 7: "Version", 8: "DateTime", 9: "Time", 10: "RawList"}
SIGNED, MAGNITUDE, BIT, READ_APART = 1, 2, 4, 8
# File and variant of inverters whose powers stay below 50 kW, but have their high words far from the low ones. In a larger one, a
# real power would look like two words that do not belong together.
SMALL_WITH_FAR_WORDS = {("deye_p3", 0)}
INPUT_SHIFT = 4  # above those: the solar input that a part of a sum belongs to
NEVER_NEGATIVE, INVERTED, MAY_BE_MISSING, PART_OF_PREVIOUS = 1, 2, 4, 8
NO_BIT = 0xFFFF
CLASSES = {"apparent_power", "battery", "current", "duration", "energy", "frequency", "power", "power_factor", "reactive_power",
           "temperature", "voltage"}


def at(value, variant):
    return (value[variant] if variant < len(value) else value[-1]) if isinstance(value, list) else value


def flat(registers, variant):
    nested = registers and isinstance(registers[0], list)
    return list(at(registers, variant) if nested else registers or [])


def with_words(item):
    """Home Assistant shows a switch as on or off, but its definition only has the numbers."""
    if item.get("platform") != "switch" or item.get("lookup") or item.get("sensors") or item.get("rule") != 1:
        return item
    value = item.get("value")
    value = value if isinstance(value, dict) else {}
    on, off, mask = value.get(True, value.get("on", 1)), value.get(False, value.get("off", 0)), {}
    if "bit" in value:
        on, off, mask = 1 << value["bit"], 0, {"mask": 1 << value["bit"]}
    return {**item, **mask, "lookup": [{"key": off, "value": "Off"}, {"key": on, "value": "On"}]}


def are_far(words):
    return len(words) == 2 and abs(words[1] - words[0]) != 1


def never_zero(item):
    return item.get("class") == "power_factor" and item.get("rule") == 1


def own_name(item, called):
    """A setting that is called like a measured value, such as the limit "PV Power", goes by its other name."""
    return item["alt"] if item.get("platform") == "number" and item.get("alt") and called[slug(item["name"])] > 1 else item["name"]


def slug(name):
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")


class Pool:
    """A table without duplicates."""

    def __init__(self):
        self.rows, self.index = [], {}

    def add(self, row):
        if row not in self.index:
            self.index[row] = len(self.rows)
            self.rows.append(row)
        return self.index[row]

    def add_run(self, rows):
        """Several rows that must stay together. Returns where they start."""
        key = ("run", tuple(rows))
        if key not in self.index:
            self.index[key] = len(self.rows)
            self.rows.extend(rows)
        return self.index[key]


class Generator:
    def __init__(self):
        self.registers, self.terms, self.choices = Pool(), Pool(), Pool()
        self.rules, self.kinds = Pool(), Pool()
        self.scales, self.units, self.classes, self.limits = Pool(), Pool(), Pool(), Pool()
        self.scales.add(1.0)
        self.units.add("")
        self.classes.add("")
        self.limits.add((None, None))
        self.definitions, self.skipped = [], []

    def term(self, source, variant, operation, signed, scale, plain=False):
        flags = (SIGNED if signed else 0) | (MAGNITUDE if source.get("magnitude") else 0) | (source.get("mppt") or 0) << INPUT_SHIFT
        mask = source.get("mask")
        divide = source.get("divide") or 1
        if (bit := source.get("bit")) is not None and not isinstance(bit, list):
            flags, mask = flags | BIT, 1 << bit
        if source.get("bitmask") is not None:
            raise ValueError("bitmask")
        registers = flat(source["registers"], variant)  # empty when this variant leaves the part out
        offset = source.get("offset") or 0
        if plain:
            scale, offset, divide = 1, 0, 1
        return (self.registers.add_run(registers), len(registers), operation, self.scales.add(float(at(scale, variant) or 1)),
                flags, 0xFFFF if mask is None else mask, int(offset), int(divide))

    def build_terms(self, item, variant, signed):
        if not item.get("sensors"):
            return [self.term(item, variant, "Add", signed, item.get("scale", 1), plain=bool(item.get("lookup")))]
        terms, scale = [], item.get("scale", 1)
        for s in item["sensors"]:
            if not s.get("registers"):
                continue
            if s.get("validation"):
                raise ValueError("leaves out parts that look wrong")
            operation = {None: "Add", "subtract": "Subtract", "multiply": "Multiply", "divide": "Divide"}[s.get("operator")]
            own = s.get("scale", scale)
            factor = s.get("multiply")
            terms.append(self.term(s, variant, operation, "signed" in s, own))
            if factor:
                terms.append(self.term(factor, variant, "Factor", "signed" in factor, factor.get("scale", own)))
        return terms

    def build_choices(self, item):
        """Texts for numbers, or for bits. Combinations of bits, such as "Weekend", only repeat the single ones."""
        bits = any(l.get("bit") is not None for l in item["lookup"])
        named = sum(1 << l["bit"] for l in item["lookup"] if isinstance(l.get("bit"), int))
        rows = []
        for l in item["lookup"]:
            bit, key = l.get("bit"), l.get("key")
            if isinstance(bit, list) or key == "default":
                continue
            if bit is not None:
                rows.append((bit, str(l["value"])))
            elif not bits:
                rows += [(k, str(l["value"])) for k in (key if isinstance(key, list) else [key])]
            elif key == 0:
                rows.append((NO_BIT, str(l["value"])))
            elif isinstance(key, int) and bin(key & ~named).count("1") == 1:  # "Enabled" and "Monday" together are called "Monday"
                rows.append(((key & ~named).bit_length() - 1, str(l["value"])))
        return self.choices.add_run(rows), len(rows), bits

    @staticmethod
    def group(item):
        """Solar inputs and battery packs an inverter may not have."""
        pack, mppt = item.get("pack"), item.get("mppt")
        return 12 + min(pack, 50) if pack else mppt if mppt else 0

    def limit(self, rule, variant):
        rule = rule or {}
        low, high = at(rule.get("min"), variant), at(rule.get("max"), variant)
        return self.limits.add((None if low is None else float(low), None if high is None else float(high)))

    @staticmethod
    def validation(item):
        """An inverter that does not measure its power factor says 0."""
        rule = item.get("validation") or {}
        return {**rule, "min": 0.001} if never_zero(item) and not rule.get("min") else rule

    def field(self, item, default, code, digits, variant):
        rule = item["rule"]
        terms = [t + (0, 0) for t in self.build_terms(item, variant, rule in (2, 4))]
        terms[0] = terms[0][:-2] + (self.limit(None if item.get("sensors") else item.get("range"), variant),
                                    self.limit(self.validation(item), variant))
        form, choices = FORMATS.get(rule, "Number"), (0, 0, False)
        if item.get("lookup") and rule in (1, 3):
            choices = self.build_choices(item)
            form = "Flags" if choices[2] else "Choice"
        if rule == 7 and "hex" in item:
            form = "VersionHex"
        if rule == 9 and "hex" in item:
            form = "TimeHex"
        numeric = form == "Number"
        unit = str(item.get("uom") or "") if numeric else ""
        kind = item.get("class") if numeric and item.get("class") in CLASSES and unit else ""
        state = item.get("state_class") if numeric else None
        if kind == "energy" and state == "measurement":
            state = None
        return {"name": item["name"].strip(), "terms": terms, "code": code, "format": form, "unit": self.units.add(unit),
                "class": self.classes.add(kind or ""),
                "state": {"measurement": "Measurement", "total_increasing": "Increasing", "total": "Total"}.get(state, "None"),
                "digits": min(item.get("digits") or digits, 6), "choices": choices[:2], "group": self.group(item),
                "flags": (NEVER_NEGATIVE if "uint" in item and rule in (1, 3) else 0) | (INVERTED if item.get("inverted") else 0)
                | (MAY_BE_MISSING if (item.get("ours") and rule not in (2, 4)) or form == "Flags" else 0)
                | (PART_OF_PREVIOUS if item.get("part_of_previous") else 0),
                "divider": (item.get("dec") or 100) if form == "Time" else 256}

    def items(self, data):
        for group in data["parameters"]:
            inherited = {k: v for k, v in group.items() if k not in ("items", "group")}
            for item in group["items"]:
                yield with_words({**inherited, **item})

    def add(self, path):
        name, data = path.stem, yaml.safe_load(path.read_text())
        items = [(i, data) for i in self.items(data)]
        if name in MERGED:
            known = {r for i, _ in items for r in used_registers(i, 0)}
            extra = yaml.safe_load((path.parent / (MERGED[name] + ".yaml")).read_text())
            items += [(i, extra) for i in self.items(extra) if not used_registers(i, 0) <= known]
        own = OWN / path.name
        ours = [({**i, "ours": True}, data) for i in self.items(yaml.safe_load(own.read_text()))] if own.exists() else []
        theirs, items = len(items), items + ours
        lists = [i.get("scale") for i, _ in items if isinstance(i.get("scale"), list)]
        lists += [i["registers"] for i, _ in items if i.get("registers") and isinstance(i["registers"][0], list)]
        count = max([len(l) for l in lists], default=1)
        fields, names, needed = [], set(), [set() for _ in range(count)]
        added = [set() for _ in range(count)]
        called = collections.Counter(slug(i["name"]) for i, _ in items)
        for n, (item, source) in enumerate(items):
            item = {**item, "name": own_name(item, called)}
            field = self.describe(name, item, source, count, needed if n < theirs else added)
            if not field:
                continue
            if not slug(field["name"]):
                field["name"] = f"Register {min(used_registers(item, 0) or {0})}"
            base, number = field["name"], 2
            while slug(field["name"]) in names:
                field["name"] = f"{base} {number}"
                number += 1
            names.add(slug(field["name"]))
            fields.append(field)
        info, default = data.get("info") or {}, data.get("default") or {}
        for variant in range(count):
            model = str(at(info.get("model"), variant) or "")
            title = " ".join(filter(None, (info.get("manufacturer"), model))) or name.replace("_", " ")
            if count > 1 and not isinstance(info.get("model"), list):
                title += f", variant {variant + 1}"
            self.definitions.append({
                "id": re.sub(r"[^a-z0-9]+", "-", name.lower()) + (f"-v{variant + 1}" if variant else ""), "name": title,
                "fields": fields, "table": name, "terms": [f["terms"][variant] for f in fields], "runs": separate_runs(needed[variant], added[variant]),
                "gap": default.get("min_span", 25), "longest": min(default.get("max_size", 125), 60), "variant": variant, "file": name})

    def describe(self, name, item, source, count, needed):
        """One value, with its terms for every variant. None when no variant has it."""
        default = source.get("default") or {}
        table = {r: q.get("code", q.get("mb_functioncode")) for q in source.get("requests") or []
                 for r in range(q["start"], q["end"] + 1)} if "requests_fine_control" not in source else {}
        if not item.get("rule") or "disabled" in item:
            return None
        field, terms = None, []
        for variant in range(count):
            registers = used_registers(item, variant)
            if not registers:
                terms.append(None)
                continue
            code = item.get("code", table.get(min(registers), default.get("code", 3)))
            code = code.get("read", default.get("code", 3)) if isinstance(code, dict) else code
            try:
                if name in HOUR_IN_HIGH_BYTE and item["rule"] == 9:
                    item = {**item, "dec": 256}
                built = self.field(item, default, code, default.get("digits", 6), variant)
            except ValueError as reason:
                self.skipped.append(f"{name}: {item['name']} ({reason})")
                return None
            terms.append([self.mark_far_words(t, name, variant) for t in built.pop("terms")])
            field = field or built
            if built != field:
                self.skipped.append(f"{name}: {item['name']} (variants differ in more than registers and scale)")
                return None
            needed[variant] |= {(code, r) for r in registers}
        return field and {**field, "terms": terms}

    def mark_far_words(self, term, name, variant):
        first, count, operation, scale, flags, *rest = term
        words = self.registers.rows[first:first + count]
        far = (name, variant) in SMALL_WITH_FAR_WORDS and are_far(words) and flags & SIGNED
        return (first, count, operation, scale, flags | (READ_APART if far else 0), *rest)

    @staticmethod
    def kind(f):
        return ("ReadInput" if f["code"] == 4 else "ReadHolding", f["format"], f["state"], max(len(t) for t in f["terms"] if t),
                f["unit"], f["class"], f["digits"], f["flags"], f["choices"][1], f["choices"][0], f["divider"])

    def write(self, commit):
        c, h = [], []
        text = lambda s: json.dumps(s, ensure_ascii=True).replace("\\u00b0", '\\302\\260').replace("\\u03a9", '\\316\\251')
        number = lambda v: "NAN" if v is None else repr(v)
        notice = [f"// Generated by tools/gen_definitions.py from ha-solarman {commit}. Do not edit.",
                  "// https://github.com/davidrapan/ha-solarman, MIT licence, see LICENSE-ha-solarman in this folder.", ""]
        c += notice + ['#include "definitions.h"', "", "#include <math.h>", "", "namespace inverter {", "", "namespace {", ""]

        def table(kind, name, rows, per_line=1):
            c.append(f"const {kind} {name}[] = {{")
            for i in range(0, len(rows), per_line):
                c.append("\t" + " ".join(r + "," for r in rows[i:i + per_line]))
            c.extend(["};", ""])
        table("uint16_t", "Registers", [str(r) for r in self.registers.rows], 20)
        table("double", "Scales", [repr(r) for r in self.scales.rows], 10)
        table("char* const", "Units", [text(r) for r in self.units.rows], 10)
        table("char* const", "Classes", [text(r) for r in self.classes.rows], 10)
        table("Limits", "AllLimits", ["{ %s, %s }" % (number(a), number(b)) for a, b in self.limits.rows], 6)
        table("Choice", "Choices", ["{ %du, %s }" % (k & 0xFFFFFFFF, text(v)) for k, v in self.choices.rows], 4)
        table("Term", "Terms", ["{ %d, %d, %d }" % (registers, count, self.rules.add(tuple(rule))) for registers, count, *rule in self.terms.rows], 8)
        if len(self.rules.rows) > 256:
            raise SystemExit("more term rules than Term::rule can count")
        table("TermRule", "TermRules", ["{ Operation::%s, %d, %d, %d, %d, %d, %d, %d }" % (o, s, f, m & 0xFFFFFFFF, off, d, low, high)
                                        for o, s, f, m, off, d, low, high in self.rules.rows], 3)
        tables = {}
        for n, d in enumerate(self.definitions):
            if d["table"] not in tables:
                tables[d["table"]] = f"Fields{len(tables)}"
                c.append(f"// {d['table']}")
                table("Field", tables[d["table"]], ["{ %s, %d, %d }" % (text(f["name"]), self.kinds.add(self.kind(f)), f["group"])
                                                    for f in d["fields"]], 4)
            table("uint16_t", f"Start{n}", [str(self.terms.add_run(t)) if t else "Definition::Missing" for t in d["terms"]], 20)
            table("RegisterRange", f"Runs{n}", ["{ FunctionCode::%s, %d, %d }" % ("ReadInput" if k == 4 else "ReadHolding", a, b)
                                                for k, a, b in d["runs"]], 4)
        table("FieldKind", "FieldKinds", ["{ FunctionCode::%s, Format::%s, StateClass::%s, %d, %d, %d, %d, %d, %d, %d, %d }" % k for k in self.kinds.rows], 2)
        table("Definition", "Definitions", ["{ %s, %s, %s, Start%d, Runs%d, %d, %d }" % (text(d["id"]), text(d["name"]), tables[d["table"]], n, n, d["gap"], d["longest"])
                                            for n, d in enumerate(self.definitions)])
        c += ["}", "", "Span<Definition> allDefinitions() { return Definitions; }",
              "const DefinitionTables& definitionTables()", "{",
              "\tstatic constexpr DefinitionTables tables = {",
              "\t\tRegisters, Scales, Units, Classes, AllLimits, Choices, Terms, TermRules, FieldKinds", "\t};",
              "\treturn tables;", "}", "", "}"]
        (OUT / "definitions.cpp").write_text("\n".join(c) + "\n")


def used_registers(item, variant):
    if not item.get("sensors"):
        return set(flat(item.get("registers"), variant))
    found = set()
    for s in item["sensors"]:
        found |= set(flat(s.get("registers"), variant))
        found |= set(flat((s.get("multiply") or {}).get("registers"), variant))
    return found


def runs(needed):
    joined = []
    for code, register in needed:
        if joined and joined[-1][0] == code and joined[-1][1] + joined[-1][2] == register and joined[-1][2] < 60:
            joined[-1][2] += 1
        else:
            joined.append([code, register, 1])
    return joined


def separate_runs(needed, added):
    """Ours stay apart, so that an inverter which refuses them still gives the others."""
    return sorted(runs(sorted(needed)) + runs(sorted(added - needed)))


def main():
    source = Path(sys.argv[1])
    generator = Generator()
    for path in sorted((source / "custom_components/solarman/inverter_definitions").glob("*.yaml")):
        if path.stem not in MERGED.values():
            generator.add(path)
    # Terms are pooled in runs while the fields are written, so do it once to fill the pool
    for d in generator.definitions:
        for t in filter(None, d["terms"]):
            generator.terms.add_run(t)
    commit = subprocess.run(["git", "-C", str(source), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    generator.write(commit or "unknown")
    (OUT / "LICENSE-ha-solarman").write_text((source / "license").read_text())
    print(len(generator.definitions), "definitions,", sum(len(d["fields"]) for d in generator.definitions), "values,",
          len(generator.terms.rows), "terms,", len(generator.choices.rows), "choices")
    for line in generator.skipped:
        print("skipped", line)


if __name__ == "__main__":
    main()
