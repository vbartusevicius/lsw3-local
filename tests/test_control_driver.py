"""Builds and runs the driver of the inverter with a pretended OpenBeken. Needs a C++ compiler."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LIBRARY = ROOT / "firmware" / "inverter"
DRIVER = ROOT / "firmware" / "openbeken" / "driver"
COMPILER = shutil.which("c++") or shutil.which("g++")
OPTIONS = ["-std=gnu++14", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-format-nonliteral", "-Wno-format-security",
           "-fsanitize=address,undefined", "-fno-sanitize-recover", "-DENABLE_DRIVER_INVERTER=1", '-DUSER_SW_VER="1.2.3"']

# Only what the driver uses, as OpenBeken declares it
HEADERS = {
    "new_common.h": """
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
typedef unsigned char byte;
#define os_malloc malloc
#define os_free free
#ifdef __cplusplus
extern "C" {
#endif
int Main_HasMQTTConnected();
int Main_HasWiFiConnected();
extern int g_secondsElapsed;
typedef void* beken_thread_t;
typedef void* beken_thread_arg_t;
typedef void (*beken_thread_function_t)(beken_thread_arg_t);
#define BEKEN_APPLICATION_PRIORITY 7
#define kNoErr 0
void rtos_delay_milliseconds(unsigned time);
int rtos_create_thread(beken_thread_t thread, int priority, const char* name, beken_thread_function_t function, int stack, beken_thread_arg_t arg);
#ifdef __cplusplus
}
#endif
""",
    "new_pins.h": "#pragma once\n#define CGF_MQTT_CLIENT_ID_SIZE 64\n#define OBK_FLAG_USE_SECONDARY_UART 26\n",
    "new_cfg.h": """
#pragma once
const char* CFG_GetMQTTClientId();
const char* CFG_GetMQTTHost();
const char* CFG_GetDeviceName();
const char* CFG_GetShortDeviceName();
void CFG_SetFlag(int flag, bool value);
""",
    "quicktick.h": "#pragma once\nextern unsigned int g_timeMs;\n",
    "logging/logging.h": """
#pragma once
#define ADDLOG_INFO(feature, ...) ((void)0)
#define ADDLOG_ERROR(feature, ...) ((void)0)
""",
    "cmnds/cmd_public.h": """
#pragma once
typedef enum { CMD_RES_OK, CMD_RES_UNKNOWN_COMMAND, CMD_RES_NOT_ENOUGH_ARGUMENTS, CMD_RES_EMPTY_STRING, CMD_RES_BAD_ARGUMENT } commandResult_t;
typedef commandResult_t (*commandHandler_t)(const void* context, const char* cmd, const char* args, int flags);
extern "C" {
void* CMD_RegisterCommand(const char* name, commandHandler_t handler, void* context);
byte* LFS_ReadFile(const char* name);
int LFS_WriteFile(const char* name, const byte* data, int length, bool append);
}
""",
    "hal/hal_ota.h": '#pragma once\nextern "C" int OTA_GetProgress();\n',
    "hal/hal_wifi.h": "#pragma once\nconst char* HAL_GetMyIPString();\nint HAL_GetWifiStrength();\n",
    "mqtt/new_mqtt.h": """
#pragma once
enum { OBK_PUBLISH_OK, OBK_PUBLISH_MUTEX_FAIL, OBK_PUBLISH_WAS_DISCONNECTED, OBK_PUBLISH_WAS_NOT_REQUIRED, OBK_PUBLISH_MEM_FAIL };
#define OBK_PUBLISH_FLAG_RETAIN 2
typedef struct { const unsigned char* received; int receivedLen; char topic[128]; } obk_mqtt_request_t;
typedef int (*mqtt_callback_fn)(obk_mqtt_request_t* request);
extern "C" int MQTT_RegisterCallback(const char* base, const char* topic, int id, mqtt_callback_fn callback);
extern "C" int MQTT_GetConnectEvents(void);
extern "C" int MQTT_GetPublishErrorCounter(void);
struct mqtt_request_t { mqtt_request_t* next; };
#define MQTT_OUTPUT_RINGBUF_SIZE 2048
typedef struct { struct tcp_pcb* conn; mqtt_request_t* pend_req_queue; struct { unsigned short put, get; } output; } mqtt_client_t;
extern "C" int MQTT_Publish(const char* topic, const char* channel, const char* text, int flags);
""",
    "httpserver/new_http.h": """
#pragma once
#define MAX_HEADERS 16
typedef struct { char* url; int numheaders; char* headers[MAX_HEADERS]; char* bodystart; int responseCode; } http_request_t;
typedef enum { HTTP_ANY = -1, HTTP_GET = 0, HTTP_PUT = 1, HTTP_POST = 2, HTTP_OPTIONS = 3 } METHODS;
typedef int (*http_callback_fn)(http_request_t* request);
extern "C" {
extern const char httpMimeTypeJson[], httpMimeTypeHTML[], httpMimeTypeText[];
int HTTP_RegisterCallback(const char* url, int method, http_callback_fn callback, int auth);
extern const char htmlFooterReturnToMainPage[];
void http_html_start(http_request_t* request, const char* name);
void http_html_end(http_request_t* request);
void http_setup(http_request_t* request, const char* type);
void http_setup_gz(http_request_t* request, const char* type);
int poststr(http_request_t* request, const char* text);
int postany(http_request_t* request, const char* data, int length);
int hprintf255(http_request_t* request, const char* format, ...);
int http_getArg(const char* url, const char* name, char* value, int size);
int my_strnicmp(const char* a, const char* b, int length);
}
""",
    "driver/drv_ntp.h": "#pragma once\nextern \"C\" unsigned int NTP_GetSyncCount();\n",
    "../lwip/tcp.h": "#pragma once\nstruct tcp_pcb { unsigned short snd_buf; };\n#define tcp_sndbuf(pcb) ((pcb)->snd_buf)\n",
    "../lwip/tcpip.h": "#pragma once\nextern \"C\" { void LOCK_TCPIP_CORE(); void UNLOCK_TCPIP_CORE(); }\n",
    "driver/drv_uart.h": """
#pragma once
void UART_InitReceiveRingBuffer(int size);
int UART_GetDataSize();
byte UART_GetByte(int index);
void UART_ConsumeBytes(int count);
void UART_SendByte(byte data);
int UART_InitUART(int baud, int parity, bool flowControl);
""",
    "driver/solar_page.h": "static const unsigned char SolarPage[] = { 0 };\n",
}


@unittest.skipUnless(COMPILER, "no C++ compiler")
class ControlDriverTest(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.folder)
        source = self.folder / "src"
        for name, text in HEADERS.items():
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_text(text)
        for path in DRIVER.glob("*inverter*"):
            shutil.copy(path, source / "driver")
        shutil.copytree(LIBRARY, source / "driver" / "inverter")
        self.library = source / "driver" / "inverter"

    def build(self, test, *driver):
        self.program = self.folder / "program"
        sources = [*(self.folder / "src" / "driver" / name for name in driver), self.library / "tests" / test,
                   *(p for folder in ("", "profiles/*/", "definitions/", "control/", "gateway/", "storage/") for p in self.library.glob(folder + "*.cpp"))]
        subprocess.run([COMPILER, *OPTIONS, "-I", str(self.folder), "-I", str(self.library / "tests"), *map(str, sources), "-o", str(self.program)],
                       check=True)

    def run_program(self, *arguments):
        result = subprocess.run([str(self.program), *arguments], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_control(self):
        self.build("test_control_driver.cpp", "drv_inverter_control.cpp", "drv_inverter_file.cpp", "drv_inverter_messages.cpp",
                   "drv_inverter_web.cpp")
        saved = [line[5:] for line in self.run_program().splitlines() if line.startswith("FILE ")][0]
        self.assertTrue(saved.startswith("1 1 standby "), saved)
        # The next start reads it. The pretended inverter holds another window then, so this writes once.
        self.assertEqual(self.run_program(saved), "on=1 writes=1 saves=0 subscriptions=1\n")
        off = "on=0 writes=0 saves=0 subscriptions=0\n"
        self.assertEqual(self.run_program("none"), off)
        self.assertEqual(self.run_program(saved.replace("standby", "charge")), off)
        self.assertEqual(self.run_program(saved[:-3]), off)

    def test_model(self):
        self.build("test_model_driver.cpp", "drv_inverter.cpp", "drv_inverter_control.cpp", "drv_inverter_file.cpp", "drv_inverter_web.cpp",
                   "drv_inverter_storage.cpp", "drv_inverter_messages.cpp", "drv_inverter_net.cpp", "inverter_server.cpp")
        self.assertIn("missed values arrived", self.run_program("storage"))
        recorded = [json.loads(line[9:]) for line in self.run_program("messages").splitlines() if line.startswith("MESSAGES ")]
        self.assertTrue(all(recorded) and len(recorded) == 2)
        self.run_program("nochip")
        self.run_program("restarted")
        files = dict(line[5:].split(" ", 1) for line in self.run_program().splitlines() if line.startswith("FILE "))
        self.assertEqual(sorted(files), ["/inverter.cfg", "/network.cfg", "/reading.cfg"])
        name, fixed = "/inverter.cfg", files["/inverter.cfg"]
        # The network setting is found again. A damaged one means that others may only read.
        allowed = files["/network.cfg"]
        for line, access in ((allowed, "write"), (allowed[:-1], "read"), (allowed.replace("write", "write 1.2.3.4"), "read"), ("x" * 1000, "read")):
            self.assertIn(f"access: {access}\n", self.run_program("sofar", "/network.cfg", line))
        pace = files["/reading.cfg"]
        for line, seconds in ((pace, 2), (pace[:-1], 5), (pace.replace("1 2", "1 1"), 5), ("x" * 1000, 5)):
            self.assertIn(f"interval: {seconds}\n", self.run_program("sofar", "/reading.cfg", line))
        self.assertEqual((name, fixed[:11]), ("/inverter.cfg", "1 sofar-g3 "))

        def states(*arguments):
            return [line for line in self.run_program(*arguments).splitlines() if line.startswith(("start", "again"))]

        def both(state):
            return [f"start: {state}", f"again: {state}"]

        online, silent = 3, 1
        self.assertEqual(states("sofar", name, fixed), both(f"model=sofar-g3 link={online} recognised=1 windows=0 saves=0"))
        # The same choice in a startup command writes nothing, and without a file it is written once
        self.assertEqual(states("startup", name, fixed), both(f"model=sofar-g3 link={online} recognised=1 windows=0 saves=0"))
        self.assertEqual(states("startup"), both(f"model=sofar-g3 link={online} recognised=1 windows=0 saves=1"))
        # Fixed stays fixed, whatever is at the other end
        self.assertEqual(states("silent", name, fixed), both(f"model=sofar-g3 link={silent} recognised=0 windows=0 saves=0"))
        deye = states("deye", name, fixed)
        self.assertEqual(deye[0], f"start: model=sofar-g3 link={online} recognised=0 windows=0 saves=0")
        self.assertIn("recognised=0 windows=0", deye[1])
        automatic = both(f"model=auto link={online} recognised=1 windows=0 saves=0")
        self.assertEqual(states("sofar"), automatic)
        for damaged in (fixed[:-1], fixed.replace("g3", "g4"), "sofar-g3", "x" * 1000):
            self.assertEqual(states("sofar", name, damaged), automatic)


if __name__ == "__main__":
    unittest.main()
