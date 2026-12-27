"""Builds and runs the C++ tests of firmware/inverter, and the LED rules. Needs a C++ compiler."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LIBRARY = ROOT / "firmware" / "inverter"
COMPILER = shutil.which("c++") or shutil.which("g++")
STRICT = ["-O1", "-Wall", "-Wextra", "-Wconversion", "-Werror", "-Wno-format-nonliteral", "-Wno-format-security",
          "-fsanitize=address,undefined", "-fno-sanitize-recover"]

LED_TEST = """
extern "C" {
#include "lsw3_leds.h"
}
#include <cstdio>
static int bad;
#define CHECK(c) do { if(!(c)) { bad++; printf("FAIL line %d: %s\\n", __LINE__, #c); } } while(0)
int main()
{
	LedPattern net, com, ready;
	LedInputs good = { false, true, true, true, INVERTER_LINK_ONLINE, false, false }, in = good;
	LSW3_Leds_Choose(&in, &net, &com, &ready);
	CHECK(net == LED_ON && com == LED_ON && ready == LED_HEARTBEAT);
	in.mqtt = false; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(net == LED_WINK);
	in.mqttWanted = false; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(net == LED_ON);
	in.wifi = false; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(net == LED_SLOW);
	in.ownNetwork = true; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(net == LED_FAST);
	in = good; in.link = INVERTER_LINK_SILENT; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(com == LED_SLOW);
	in.link = INVERTER_LINK_UNKNOWN; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(com == LED_FAST);
	in.link = INVERTER_LINK_OFF; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(com == LED_OFF);
	in.inverterFault = true; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(ready == LED_SLOW);
	in.deviceProblem = true; LSW3_Leds_Choose(&in, &net, &com, &ready); CHECK(ready == LED_FAST);
	int lit[6] = {};
	for(unsigned step = 0; step < 100; step++)
		for(int p = 0; p < 6; p++)
			lit[p] += LSW3_Leds_IsLit(static_cast<LedPattern>(p), step);
	CHECK(lit[LED_OFF] == 0 && lit[LED_ON] == 100 && lit[LED_FAST] == 50 && lit[LED_SLOW] == 50);
	CHECK(lit[LED_WINK] == 90 && lit[LED_HEARTBEAT] == 98);
	return bad;
}
"""


@unittest.skipUnless(COMPILER, "no C++ compiler")
class InverterLibraryTest(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.folder)

    def run_program(self, sources, *options, env=None):
        program = self.folder / "program"
        subprocess.run([COMPILER, *options, *map(str, sources), "-o", str(program)], check=True)
        result = subprocess.run([str(program)], capture_output=True, text=True, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_library(self):
        sources = [*LIBRARY.glob("*.cpp"), *LIBRARY.glob("profiles/*.cpp"), *LIBRARY.glob("definitions/*.cpp"), *LIBRARY.glob("control/*.cpp"),
                   LIBRARY / "tests" / "test_inverter.cpp"]
        out = self.run_program(sources, "-std=gnu++14", *STRICT, env={"SHOW_JSON": "1"})
        documents = [json.loads(line[5:]) for line in out.splitlines() if line.startswith("JSON ")]
        self.assertGreater(len(documents), 40)
        entities = {d["uniq_id"]: [d["uniq_id"], d["name"], d["stat_t"], d.get("unit_of_meas"), d.get("dev_cla"), d.get("stat_cla")]
                    for d in documents if isinstance(d, dict) and "uniq_id" in d}
        # What Home Assistant already knows must stay as it was
        for known in json.loads((ROOT / "tests" / "home_assistant_ids.json").read_text()):
            self.assertEqual(entities.get(known[0]), known)

    def test_control(self):
        sources = [*LIBRARY.glob("*.cpp"), *LIBRARY.glob("profiles/*.cpp"), *LIBRARY.glob("definitions/*.cpp"), *LIBRARY.glob("control/*.cpp"),
                   LIBRARY / "tests" / "test_control.cpp"]
        out = self.run_program(sources, "-std=gnu++14", *STRICT, env={"SHOW_JSON": "1"})
        documents = [json.loads(line[5:]) for line in out.splitlines() if line.startswith("JSON ")]
        self.assertEqual(sum("cmd_t" in d for d in documents), 8)

    def test_gateway(self):
        sources = [LIBRARY / "gateway" / "gateway.cpp", LIBRARY / "modbus_client.cpp", LIBRARY / "tests" / "test_gateway.cpp"]
        self.run_program(sources, "-std=gnu++14", *STRICT)

    def test_leds(self):
        for name, target in (("src/driver/drv_inverter.h", "driver/drv_inverter.h"), ("lsw3_leds.h", "lsw3/lsw3_leds.h")):
            path = self.folder / name
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(ROOT / "firmware" / "openbeken" / target, path)
        source = self.folder / "leds.cpp"
        source.write_text(LED_TEST + "\n" + 'extern "C" {\n' + (ROOT / "firmware/openbeken/lsw3/lsw3_leds.c").read_text() + "}\n")
        self.run_program([source], "-std=gnu++14", "-I", str(self.folder))


if __name__ == "__main__":
    unittest.main()
