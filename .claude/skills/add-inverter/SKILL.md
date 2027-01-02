---
name: add-inverter
description: Add support for another inverter family, or detection, common values or writable settings for one that is only listed. Use when an inverter is not recognised, shows only details, or a new model is requested.
argument-hint: "[family or model]"
---
Inverter: $ARGUMENTS

1. **Research first.** Send `inverter-researcher` for registers, fingerprint and traps, unless the owner gave a manufacturer document.
2. **Is it in the tables?** Search `firmware/inverter/definitions/definitions.cpp`. If not, it belongs in ha-solarman first; then move the pinned version with `tools/update_definitions.sh`. Never edit the tables by hand.
3. **Test before code.** Add a simulated inverter to `firmware/inverter/tests/test_inverter.cpp`: recognised, not mistaken for any other family, a refused block, a silent line, negative powers.
4. **One `Profile` class** in its own folder, listed in `profiles.cpp`. Models: `profiles/sofar_hyd_es/` for detection only, `profiles/deye/` for common values. If anything outside the profile has to change, stop: the design is wrong there.
   - Exactly one fingerprint may match. A serial number alone is not enough.
   - Battery power is positive while charging, grid power while exporting. A value that was not read stays unknown.
   - Keys in `metric.cpp` and `tests/home_assistant_ids.json` never change.
5. **Writing** is a separate decision of the owner. One register, some bits of one, or a number over two: a line in the profile's `Setting` table, from a source for register and range; see "Add a section or a setting" in `docs/architecture.md`. Several values that only make sense together need a write class in the profile's folder like `SofarG3Write`, accepted by `Profile::takes`, and a test that no other address can be written. Battery control comes with a `BatteryPort`; `tests/invented_brand.h` has the smallest one, and one with `BatteryStates`, for a battery that only follows settings. A profile with a `BatteryPort` must also override `steersBattery`, or a takeover by another program goes unnoticed.
6. Put "untested" in its name until someone has seen it work with a real inverter.
7. Run `verify`, watch the app size, and update the tables in `docs/architecture.md` and "Does it fit my logger?" in `README.md`.
