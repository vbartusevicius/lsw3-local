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
struct Seen { int net, com, ready, longest; };
// Lit tenths of a second, after a while to settle. The main program makes a round a second unless it hangs, and the
// inverter gives `burst` answers every 5 seconds, one each tenth.
static Seen watch(LedInputs in, int steps, bool hangs = false, unsigned burst = 1)
{
	LedState state = {};
	Seen seen = {};
	int run = 0;
	for(int i = 1; i <= 300 + steps; i++)
	{
		if(i % 10 == 0 && !(hangs && i > 300)) in.rounds++;
		if(i % 50 < static_cast<int>(burst) && in.link == INVERTER_LINK_ONLINE) in.answers++;
		const LedLights now = LSW3_Leds_Step(&state, &in);
		if(i <= 300) continue;
		seen.net += now.net; seen.com += now.com; seen.ready += now.ready;
		run = now.net || now.com || now.ready ? run + 1 : 0;
		if(run > seen.longest) seen.longest = run;
	}
	return seen;
}
int main()
{
	const LedInputs good = { false, true, true, true, INVERTER_LINK_ONLINE, false, false, false, 0, 0 };
	LedInputs in = good;
	Seen s = watch(good, 300);
	CHECK(s.net == 10 && s.com == 6 && s.ready == 10 && s.longest <= 2);	// nearly dark, never steady
	s = watch(good, 300, false, 4); CHECK(s.com == 18);	// a burst flickers: four answers, three flashes
	s = watch(good, 300, false, 50); CHECK(s.com == 150);
	in.mqtt = false; s = watch(in, 300); CHECK(s.net == 20);
	in.mqttWanted = false; s = watch(in, 300); CHECK(s.net == 10);
	in.wifi = false; s = watch(in, 300); CHECK(s.net == 150);
	in.ownNetwork = true; s = watch(in, 300); CHECK(s.net == 150);
	in = good; in.link = INVERTER_LINK_SILENT; s = watch(in, 300); CHECK(s.com == 0 && s.ready == 10);
	in.link = INVERTER_LINK_OFF; s = watch(in, 300); CHECK(s.com == 0);
	in.link = INVERTER_LINK_UNKNOWN; s = watch(in, 300); CHECK(s.com == 150);
	in = good; in.inverterFault = true; s = watch(in, 300); CHECK(s.ready == 150);
	in = good; in.deviceProblem = true; s = watch(in, 300); CHECK(s.ready == 150);
	in = good; in.willReset = true; s = watch(in, 300); CHECK(s.net == 300 && s.com == 300 && s.ready == 300);
	// The main program hangs: no healthy flash any more, and after 10 seconds READY blinks fast
	s = watch(good, 90, true); CHECK(s.net <= 1 && s.ready <= 1);
	s = watch(good, 300, true); CHECK(s.net <= 1 && s.ready >= 95);
	// Counters that start over do no harm
	LedState state = {};
	in = good; in.rounds = in.answers = 0xFFFFFFFFu;
	LSW3_Leds_Step(&state, &in); LSW3_Leds_Step(&state, &in);
	in.rounds = in.answers = 0;
	CHECK(LSW3_Leds_Step(&state, &in).com && !LSW3_Leds_Step(&state, &in).com);
	return bad;
}
"""


BUTTON_TEST = """
extern "C" {
#include "lsw3_button.h"
}
#include <cstdio>
#include <initializer_list>
static int bad;
#define CHECK(c) do { if(!(c)) { bad++; printf("FAIL line %d: %s\\n", __LINE__, #c); } } while(0)
// What a press of that many tenths of a second does. Nothing may happen before it is let go, and never twice.
static ButtonAction press(ButtonState& state, int tenths, int idle = 30, bool edges = false)
{
	for(int i = 0; i < idle; i++) CHECK(LSW3_Button_Step(&state, BUTTON_UP) == BUTTON_NOTHING);
	if(edges) CHECK(LSW3_Button_Step(&state, BUTTON_UNCLEAR) == BUTTON_NOTHING);
	for(int i = 1; i <= tenths; i++)
	{
		CHECK(LSW3_Button_Step(&state, BUTTON_DOWN) == BUTTON_NOTHING);
		if(idle >= BUTTON_IDLE) CHECK(LSW3_Button_WillReset(&state) == (i >= 120 && i < 600));
	}
	if(edges) CHECK(LSW3_Button_Step(&state, BUTTON_UNCLEAR) == BUTTON_NOTHING);
	for(int i = 1; i < BUTTON_LET_GO; i++) CHECK(LSW3_Button_Step(&state, BUTTON_UP) == BUTTON_NOTHING);
	const ButtonAction action = LSW3_Button_Step(&state, BUTTON_UP);
	for(int i = 0; i < 100; i++) CHECK(LSW3_Button_Step(&state, BUTTON_UP) == BUTTON_NOTHING);
	return action;
}
int main()
{
	ButtonState state = {};
	const struct { int tenths; ButtonAction action; } presses[] = { { 1, BUTTON_NOTHING }, { 4, BUTTON_NOTHING }, { 5, BUTTON_DO_RESTART },
		{ 10, BUTTON_DO_RESTART }, { 49, BUTTON_DO_RESTART }, { 50, BUTTON_NOTHING }, { 119, BUTTON_NOTHING }, { 120, BUTTON_DO_RESET },
		{ 300, BUTTON_DO_RESET }, { 599, BUTTON_DO_RESET }, { 600, BUTTON_NOTHING }, { 100000, BUTTON_NOTHING }, { 10, BUTTON_DO_RESTART } };
	for(const bool edges : { false, true }) for(const auto& p : presses) CHECK(press(state, p.tenths, 30, edges) == p.action);
	// Pressed since the start, or right after it: not a press of ours
	for(const int idle : { 0, 1, 19 })
	{
		ButtonState early = {};
		CHECK(press(early, 150, idle) == BUTTON_NOTHING);
		CHECK(press(early, 150) == BUTTON_DO_RESET);
	}
	// A line that flickers does nothing
	ButtonState noisy = {};
	for(int i = 0; i < 5000; i++) CHECK(LSW3_Button_Step(&noisy, i % 7 < 4 ? BUTTON_DOWN : BUTTON_UP) == BUTTON_NOTHING);
	unsigned int random = 1;	// also with long stretches in which it is low, as long as it is unclear now and then
	for(int i = 0; i < 500000; i++)
	{
		random = random * 1103515245 + 12345;
		CHECK(LSW3_Button_Step(&noisy, i % 9 == 0 ? BUTTON_UNCLEAR : (i / 9 + (random >> 28)) % 40 < 36 ? BUTTON_DOWN : BUTTON_UP) == BUTTON_NOTHING);
	}
	// It bounces when let go: better nothing than something nobody wanted
	ButtonState bounce = {};
	for(int i = 0; i < 30; i++) LSW3_Button_Step(&bounce, BUTTON_UP);
	for(int i = 0; i < 130; i++) LSW3_Button_Step(&bounce, BUTTON_DOWN);
	for(const ButtonLine line : { BUTTON_UP, BUTTON_DOWN, BUTTON_UP, BUTTON_UP, BUTTON_UP, BUTTON_UP }) CHECK(LSW3_Button_Step(&bounce, line) == BUTTON_NOTHING);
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
        self.assertEqual(sum("cmd_t" in d for d in documents), 10)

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

    def test_button(self):
        shutil.copy(ROOT / "firmware/openbeken/lsw3/lsw3_button.h", self.folder)
        source = self.folder / "button.cpp"
        source.write_text(BUTTON_TEST + "\n" + 'extern "C" {\n' + (ROOT / "firmware/openbeken/lsw3/lsw3_button.c").read_text() + "}\n")
        self.run_program([source], "-std=gnu++14", *STRICT, "-I", str(self.folder))


if __name__ == "__main__":
    unittest.main()
