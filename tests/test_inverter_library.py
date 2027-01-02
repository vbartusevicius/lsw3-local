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
		if(idle >= BUTTON_IDLE) CHECK(LSW3_Button_WillReset(&state) == (i >= BUTTON_RESET && i < BUTTON_STUCK));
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
		{ 29, BUTTON_DO_RESTART }, { 30, BUTTON_NOTHING }, { 39, BUTTON_NOTHING }, { 40, BUTTON_DO_RESET }, { 79, BUTTON_DO_RESET },
		{ 80, BUTTON_NOTHING }, { 100000, BUTTON_NOTHING },
		// What the Nuvoton sends after a press of 1 s, and of 10 s or more: 997 and 4984 ms, seen in steps of a tenth of a second or a bit more
		{ 8, BUTTON_DO_RESTART }, { 9, BUTTON_DO_RESTART }, { 10, BUTTON_DO_RESTART }, { 45, BUTTON_DO_RESET }, { 49, BUTTON_DO_RESET }, { 50, BUTTON_DO_RESET } };
	for(const bool edges : { false, true }) for(const auto& p : presses) CHECK(press(state, p.tenths, 30, edges) == p.action);
	// Pressed since the start, or right after it: not a press of ours
	for(const int idle : { 0, 1, 19 })
	{
		ButtonState early = {};
		CHECK(press(early, 50, idle) == BUTTON_NOTHING);
		CHECK(press(early, 50) == BUTTON_DO_RESET);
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
	for(int i = 0; i < 50; i++) LSW3_Button_Step(&bounce, BUTTON_DOWN);
	for(const ButtonLine line : { BUTTON_UP, BUTTON_DOWN, BUTTON_UP, BUTTON_UP, BUTTON_UP, BUTTON_UP }) CHECK(LSW3_Button_Step(&bounce, line) == BUTTON_NOTHING);
	return bad;
}
"""


WIFI_WAIT_TEST = """
extern "C" {
#include "lsw3_wifi_wait.h"
}
#include <cstdio>
static int bad;
#define CHECK(c) do { if(!(c)) { bad++; printf("FAIL line %d: %s\\n", __LINE__, #c); } } while(0)
int main()
{
	const int chipWatchdog = 100, externalWatchdog = 1800;	// tenths of a second
	WifiWait state = {};
	for(int i = 0; i < 1000; i++) CHECK(!LSW3_WifiWait_Step(&state, false));	// the main program feeds it itself
	// A slow router: 4 tries of 26 s and 10 scans of 1.5 s. Again and again, and never a gap that the watchdog would notice
	for(int round = 0; round < 3; round++)
	{
		int since = 0, longest = 0;
		for(int i = 0; i < 4 * 260 + 150; i++)
		{
			since = LSW3_WifiWait_Step(&state, true) ? 0 : since + 1;
			longest = since > longest ? since : longest;
		}
		CHECK(longest <= chipWatchdog / 5);
		CHECK(!LSW3_WifiWait_Step(&state, false));
	}
	// The Wi-Fi part hangs: the chip's watchdog restarts the logger, and before the external one does
	int last = 0;
	for(int i = 1; i <= 100000; i++) if(LSW3_WifiWait_Step(&state, true)) last = i;
	CHECK(last > 1190 && last * 1.08 + chipWatchdog < externalWatchdog);	// a step can take up to 108 ms
	return bad;
}
"""


# Stands in for the system: a thread that ends still uses its stack until the system has let it go
THREADS_TEST = """
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct OS_TCB { uint32_t* stack; } *P_TCB;
typedef void* osThreadId;
typedef void* beken_thread_t;
typedef void* beken_thread_arg_t;
typedef void (*beken_thread_function_t)(void*);
typedef int OSStatus;
enum { kNoErr = 0, os_maxtaskrun = 15 };
static void* os_active_TCB[os_maxtaskrun];
static uint32_t masked;
static uint32_t __get_PRIMASK(void) { return masked; }
static void __set_PRIMASK(uint32_t value) { masked = value; }
static void __disable_irq(void) { masked = 1; }
static int bad, freed, created;
static void* current;
static void (*ending)(void);
#define CHECK(c) do { if(!(c)) { bad++; printf("FAIL line %d: %s\\n", __LINE__, #c); } } while(0)
static void release(void* stack)
{
	CHECK(!masked);		// it waits for other threads
	for(int i = 0; i < os_maxtaskrun; i++)
		CHECK(!os_active_TCB[i] || ((P_TCB)os_active_TCB[i])->stack != stack);
	freed++;
	free(stack);
}
static osThreadId osThreadGetId(void) { return current; }
static int osThreadTerminate(osThreadId id)
{
	CHECK(!masked && ((P_TCB)id)->stack[0] == 0xE25A2EA5);
	if(ending) ending();
	CHECK(((P_TCB)id)->stack[0] == 0xE25A2EA5);
	for(int i = 0; i < os_maxtaskrun; i++)
		if(os_active_TCB[i] == id) os_active_TCB[i] = NULL;
	free(id);
	return 0;
}
OSStatus __real_rtos_create_thread(beken_thread_t thread, uint8_t priority, const char* name, beken_thread_function_t function,
	uint32_t stackSize, beken_thread_arg_t arg)
{
	(void)thread; (void)priority; (void)name; (void)function; (void)arg;
	int i = 0;
	while(os_active_TCB[i]) i++;
	P_TCB tcb = malloc(sizeof(*tcb));
	tcb->stack = calloc(1, stackSize);
	tcb->stack[0] = 0xE25A2EA5;
	os_active_TCB[i] = current = tcb;
	created++;
	return kNoErr;
}
#define free release
"""

THREADS_MAIN = """
#undef free
static int create(void) { return __wrap_rtos_create_thread(NULL, 0, "", NULL, 8192, NULL); }
int main(void)
{
	for(int i = 0; i < 15; i++) CHECK(create() == kNoErr);
	CHECK(create() != kNoErr && created == 15);		// refused, and nothing stops
	for(int i = 0; i < 3; i++)
	{
		current = os_active_TCB[i * 4];
		ending = LSW3_Threads_Clean;	// others clean up while it still runs
		CHECK(__wrap_rtos_delete_thread(i ? current : NULL) == kNoErr && freed == i);
	}
	CHECK(__wrap_rtos_delete_thread(&bad) != kNoErr);	// not a thread
	LSW3_Threads_Clean();
	CHECK(freed == 3 && !g_waiting);
	for(int i = 0; i < 1000; i++)
	{
		CHECK(create() == kNoErr);
		CHECK(__wrap_rtos_delete_thread(NULL) == kNoErr);
	}
	LSW3_Threads_Clean();
	CHECK(freed == 1003 && !g_waiting);
	for(int i = 0; i < 15; i++)
		if(os_active_TCB[i]) __wrap_rtos_delete_thread(os_active_TCB[i]);
	LSW3_Threads_Clean();
	return bad != 0;
}
"""


RESTART_TEST = """
extern "C" {
#include "lsw3_restart.h"
}
#include <cstdio>
#include <cstring>
#include <string>
static int bad;
#define CHECK(c) do { if(!(c)) { bad++; printf("FAIL line %d: %s\\n", __LINE__, #c); } } while(0)
static std::string line(const RestartRecord& record)
{
	char text[RESTART_LINE];
	const size_t length = LSW3_Restart_Line(&record, "2026.12.28.0200", text, sizeof(text));
	CHECK(length == strlen(text) && length && text[length - 1] == '\\n');
	return text;
}
int main()
{
	RestartRecord record;
	for(const int fill : { 0x00, 0xFF, 0xA5 })	// memory that lost its power
	{
		memset(&record, fill, sizeof(record));
		CHECK(LSW3_Restart_Cause(&record) == RESTART_POWER);
	}
	CHECK(line(record) == "power was off, new firmware, or the button held for 5 s [started 2026.12.28.0200]\\n");

	record = {};
	record.seconds = 350;
	record.freeMemory = 109520;
	LSW3_Restart_Seal(&record);
	CHECK(LSW3_Restart_Cause(&record) == RESTART_NOTHING);
	CHECK(line(record) == "no time, up 350 s, 109520 free: unexplained after 0 ms, last at 0 from 0 thread 0 [started 2026.12.28.0200]\\n");
	for(size_t i = 0; i < offsetof(RestartRecord, trace); i++)	// one byte is wrong
	{
		RestartRecord other = record;
		reinterpret_cast<unsigned char*>(&other)[i] ^= 0x10;
		CHECK(LSW3_Restart_Cause(&other) == RESTART_POWER);
	}

	const struct { uint32_t time; const char* text; } times[] = { { 1798423194, "2026-12-28 01:59:54 UTC" }, { 1709164800, "2024-02-29 00:00:00 UTC" },
		{ 951782400, "2000-02-29 00:00:00 UTC" }, { 1735689599, "2024-12-31 23:59:59 UTC" }, { 4102444800, "2100-01-01 00:00:00 UTC" } };
	record.cause = RESTART_ASKED;
	record.at = 0x18012345;
	for(const auto& t : times)
	{
		record.time = t.time;
		LSW3_Restart_Seal(&record);
		CHECK(line(record).find(t.text) == 0);
	}
	CHECK(line(record).find(": asked at 18012345 from 0 [") != std::string::npos);
	record.cause = RESTART_NETWORK;
	LSW3_Restart_Seal(&record);
	CHECK(line(record).find(": network at 18012345 from 0 [") != std::string::npos);

	// The longest there can be
	memset(&record, 0xFF, sizeof(record));
	record.cause = RESTART_STUCK;
	LSW3_Restart_Seal(&record);
	CHECK(line(record).length() < RESTART_LINE - 1 && line(record).find("ffffffff [started 2026.12.28.0200]") != std::string::npos);
	record.cause = RESTART_CRASH;
	record.trace[2] = 0;
	LSW3_Restart_Seal(&record);
	CHECK(line(record).find("trace ffffffff ffffffff [") != std::string::npos);
	char small[20];
	CHECK(LSW3_Restart_Line(&record, "x", small, sizeof(small)) == 19 && small[18] == '\\n' && !small[19]);

	// Only whole lines, the newest last
	char log[RESTART_LOG] = "";
	for(int i = 0; i < 100; i++)
	{
		const std::string added = std::to_string(i) + std::string(97, 'x') + "\\n";
		LSW3_Restart_Append(log, added.c_str());
		const std::string all(log);
		CHECK(all.length() < RESTART_LOG && all.length() >= added.length() && all.compare(all.length() - added.length(), added.length(), added) == 0);
		CHECK(i < 30 || (all.length() > RESTART_LOG - 110 && all.substr(all.find('\\n') - 97, 97) == std::string(97, 'x')));
	}
	memset(log, 'z', sizeof(log));		// a file that is not ours
	LSW3_Restart_Append(log, "new\\n");
	CHECK(std::string(log) == "new\\n");
	return bad != 0;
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
        sources = [*LIBRARY.glob("*.cpp"), *LIBRARY.glob("profiles/*/*.cpp"), *LIBRARY.glob("definitions/*.cpp"), *LIBRARY.glob("control/*.cpp"),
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
        sources = [*LIBRARY.glob("*.cpp"), *LIBRARY.glob("profiles/*/*.cpp"), *LIBRARY.glob("definitions/*.cpp"), *LIBRARY.glob("control/*.cpp"),
                   LIBRARY / "tests" / "test_control.cpp"]
        out = self.run_program(sources, "-std=gnu++14", *STRICT, env={"SHOW_JSON": "1"})
        documents = [json.loads(line[5:]) for line in out.splitlines() if line.startswith("JSON ")]
        of_a_sofar, of_a_deye, of_the_invented, of_the_one_with_states = 17, 34, 12, 8
        of_an_experiment = of_a_deye + (of_a_deye + 3) + of_a_deye  # before, while and after it is on
        self.assertEqual(sum("cmd_t" in d for d in documents), of_a_sofar + of_a_deye + of_the_invented + of_the_one_with_states + of_an_experiment)

    def test_guests(self):
        sources = [*LIBRARY.glob("*.cpp"), *LIBRARY.glob("profiles/*/*.cpp"), *LIBRARY.glob("definitions/*.cpp"), *LIBRARY.glob("control/*.cpp"),
                   LIBRARY / "tests" / "test_guests.cpp"]
        self.run_program(sources, "-std=gnu++14", *STRICT)

    def test_gateway(self):
        sources = [LIBRARY / "gateway" / "gateway.cpp", LIBRARY / "modbus_client.cpp", LIBRARY / "modbus_pdu.cpp",
                   LIBRARY / "tests" / "test_gateway.cpp"]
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

    def test_wifi_wait(self):
        shutil.copy(ROOT / "firmware/openbeken/lsw3/lsw3_wifi_wait.h", self.folder)
        source = self.folder / "wifi_wait.cpp"
        source.write_text(WIFI_WAIT_TEST + "\n" + 'extern "C" {\n' + (ROOT / "firmware/openbeken/lsw3/lsw3_wifi_wait.c").read_text() + "}\n")
        self.run_program([source], "-std=gnu++14", *STRICT, "-I", str(self.folder))

    def test_threads(self):
        code = (ROOT / "firmware/openbeken/lsw3/lsw3_threads.c").read_text()
        code = "".join(line for line in code.splitlines(True) if not line.startswith("#include"))
        source = self.folder / "threads.c"
        source.write_text(THREADS_TEST + "void LSW3_Threads_Clean(void);\n" + code + THREADS_MAIN)
        self.run_program([source], "-x", "c", "-std=gnu11", "-fsanitize=address,undefined", "-fno-sanitize-recover")

    def test_restart(self):
        shutil.copy(ROOT / "firmware/openbeken/lsw3/lsw3_restart.h", self.folder)
        source = self.folder / "restart.cpp"
        source.write_text(RESTART_TEST + "\n" + 'extern "C" {\n' + (ROOT / "firmware/openbeken/lsw3/lsw3_restart.c").read_text() + "}\n")
        self.run_program([source], "-std=gnu++14", "-I", str(self.folder))


if __name__ == "__main__":
    unittest.main()
