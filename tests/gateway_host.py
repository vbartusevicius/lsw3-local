"""Builds and drives firmware/inverter/tests/gateway_host.cpp: the logger's network server with a simulated inverter."""
import shutil
import socket
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LIBRARY, DRIVER = ROOT / "firmware" / "inverter", ROOT / "firmware" / "openbeken" / "driver"
COMPILER = shutil.which("c++") or shutil.which("g++")


def build(folder, sanitizer="address,undefined"):
    program = Path(folder) / "gateway_host"
    sources = [*LIBRARY.glob("*.cpp"), *LIBRARY.glob("*/*.cpp"), DRIVER / "inverter_server.cpp"]
    sources = [s for s in sources if s.parent.name != "tests"] + [LIBRARY / "tests" / "gateway_host.cpp"]
    subprocess.run([COMPILER, "-std=gnu++14", "-O1", "-g", "-Wall", "-Wextra", "-Wconversion", "-Werror", "-Wno-format-nonliteral",
                    "-Wno-format-security", "-Wno-sign-conversion", f"-fsanitize={sanitizer}", "-fno-sanitize-recover=all", "-pthread",
                    "-I", str(DRIVER), "-I", str(ROOT / "firmware"), *map(str, sources), "-o", str(program)], check=True)
    return program


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Host:
    def __init__(self, program):
        self.modbus, self.solarman = free_port(), free_port()
        self.process = subprocess.Popen([str(program), str(self.modbus), str(self.solarman)], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        first = self.process.stdout.readline().strip()
        assert first == "ready", (first, self.process.stderr.read() if self.process.poll() is not None else "")

    def tell(self, command):
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()
        assert self.process.stdout.readline().strip() == "ok", command

    def stop(self):
        """Returns the function codes and other units the inverter saw. Fails if a sanitizer complained."""
        out, err = self.process.communicate("quit\n", timeout=30)
        assert self.process.returncode == 0, err[-3000:]
        lines = out.splitlines()
        return ({int(l.split()[1].rstrip(":")) for l in lines if l.startswith("fn ")}, [l for l in lines if l.startswith("unit ")])
