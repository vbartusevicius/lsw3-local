"""Builds and runs the tests of the guard in front of the logger's web pages. Needs a C and a C++ compiler."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GUARD = ROOT / "firmware" / "openbeken" / "lsw3"
CC, CXX = shutil.which("cc") or shutil.which("gcc"), shutil.which("c++") or shutil.which("g++")
STRICT = ["-O1", "-g", "-Wall", "-Wextra", "-Wconversion", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover"]

# Only what the guard uses, as OpenBeken declares it
HEADERS = {
    "src/new_common.h": """
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
int Main_IsOpenAccessPointMode();
void rtos_delay_milliseconds(int time);
""",
    "src/httpserver/new_http.h": """
#pragma once
typedef struct { char* received; int receivedLen; int receivedLenmax; int fd; } http_request_t;
int poststr(http_request_t* request, const char* text);
""",
    "src/logging/logging.h": """
#pragma once
enum { LOG_WARN = 2, LOG_FEATURE_HTTP = 1 };
void addLogAdv(int level, int feature, const char* format, int length, const char* path);
#define ADDLOG_WARN(feature, ...) addLogAdv(LOG_WARN, feature, __VA_ARGS__)
""",
    "src/quicktick.h": "#pragma once\nextern unsigned int g_timeMs;\n",
    "lwip/sockets.h": "#pragma once\n#include <stddef.h>\n#define MSG_DONTWAIT 0x40\nint recv(int socket, void* data, size_t size, int flags);\n",
}


@unittest.skipUnless(CC and CXX, "no compiler")
class GuardTest(unittest.TestCase):
    def test_guard(self):
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        for name, text in HEADERS.items():
            (folder / name).parent.mkdir(parents=True, exist_ok=True)
            (folder / name).write_text(text)
        objects = []
        for source in (GUARD / "lsw3_guard.c", GUARD / "lsw3_guard_http.c"):
            objects.append(folder / (source.stem + ".o"))
            subprocess.run([CC, "-std=gnu99", *STRICT, "-Wno-sign-conversion", "-I", folder, "-I", GUARD, "-c", source, "-o", objects[-1]], check=True)
        program = folder / "program"
        subprocess.run([CXX, "-std=gnu++14", *STRICT, "-I", folder, "-I", GUARD, ROOT / "tests" / "guard_test.cpp", *objects, "-o", program], check=True)
        result = subprocess.run([program], capture_output=True, text=True, errors="replace")
        self.assertEqual(result.returncode, 0, result.stdout[-5000:] + result.stderr[-5000:])


if __name__ == "__main__":
    unittest.main()
