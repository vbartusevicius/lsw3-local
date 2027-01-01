"""Builds the firmware's own lsw3_flash.c for this computer and runs it on simulated flash."""
import ctypes, shutil, subprocess, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
BOARD = HERE.parent / "openbeken/lsw3"


class Updater:
    def __init__(self):
        compiler = shutil.which("cc") or shutil.which("gcc")
        if not compiler:
            raise RuntimeError("no C compiler found")
        with tempfile.TemporaryDirectory() as folder:
            library = str(Path(folder) / "lsw3.so")
            subprocess.run([compiler, "-std=gnu99", "-Wall", "-Wextra", "-Werror", "-Wno-pointer-sign", "-shared", "-fPIC",
                            f"-I{HERE / 'sim'}", str(BOARD / "lsw3_flash.c"), str(BOARD / "lsw3_rescue.c"), str(HERE / "sim/sim_flash.c"),
                            "-o", library], check=True)
            self.lib = ctypes.CDLL(library)

    def start(self, flash, fail_at=0, cut_at=0):
        """`flash` is a bytearray, changed in place. Returns what LSW3_Flash_Init returns."""
        self.memory = (ctypes.c_ubyte * len(flash)).from_buffer(flash)
        self.lib.sim_reset(self.memory, len(flash), fail_at, cut_at)
        return self.lib.LSW3_Flash_Init()

    def begin(self, version="2026.01.01.0000"):
        """What the firmware does first at every start, after start()."""
        return self.lib.LSW3_Rescue_Begin(version.encode())

    def is_first_start(self):
        return bool(self.lib.LSW3_Rescue_IsFirstStart() & 0xFF)

    def proven(self):
        return self.lib.LSW3_Rescue_Proven()

    def value(self, name):
        return ctypes.c_int.in_dll(self.lib, name).value

    def upload(self, data, chunk=1024, total=None):
        result = self.lib.LSW3_OTA_Begin(len(data) if total is None else total)
        for start in range(0, len(data), chunk):
            if result:
                return result
            part = data[start:start + chunk]
            result = self.lib.LSW3_OTA_Write(part, len(part))
        return result or self.lib.LSW3_OTA_Finish()
