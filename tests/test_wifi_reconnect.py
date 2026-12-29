"""The board code against a simulated router. Needs a C compiler, no hardware."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

TESTS = Path(__file__).resolve().parent
OPENBEKEN = TESTS.parent / "firmware" / "openbeken"
COMPILER = os.environ.get("CC", "cc")


class WifiReconnectTest(unittest.TestCase):
    def test_slow_router_does_not_restart_the_logger(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "src" / "driver").mkdir(parents=True)
            shutil.copy(OPENBEKEN / "driver" / "drv_inverter.h", folder / "src" / "driver")
            board = (OPENBEKEN / "lsw3" / "lsw3_board.c").read_text()
            (folder / "board.c").write_text("".join(line for line in board.splitlines(True) if not line.startswith("#include")))
            parts = [OPENBEKEN / "lsw3" / f"lsw3_{part}.c" for part in ("button", "leds", "wifi_wait")]
            subprocess.run([COMPILER, "-std=gnu11", "-O1", "-Wall", "-Werror", "-Wno-unused-function", "-Wno-unused-variable", '-DBOARD="board.c"', "-I", name,
                            "-I", str(OPENBEKEN / "lsw3"), str(TESTS / "wifi_reconnect.c"), *map(str, parts),
                            "-o", str(folder / "program")], check=True)
            result = subprocess.run([str(folder / "program")], capture_output=True, text=True, timeout=300)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
