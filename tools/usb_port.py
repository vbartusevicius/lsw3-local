"""The logger's USB plug on macOS, Linux and Windows. Only Windows needs something installed: pyserial."""
import contextlib, os, plistlib, subprocess, sys, time
from pathlib import Path

VENDOR, PRODUCT = 0x1A86, 0x55D3    # the CH343 chip in the logger
MAC, WINDOWS = sys.platform == "darwin", sys.platform == "win32"


def _in_registry(node, inside=False):
    """Port names below the logger's chip in macOS' device tree. They differ with the driver."""
    inside = inside or (node.get("idVendor"), node.get("idProduct")) == (VENDOR, PRODUCT)
    if inside and "IOCalloutDevice" in node:
        yield node["IOCalloutDevice"]
    for child in node.get("IORegistryEntryChildren", []):
        yield from _in_registry(child, inside)


def _mac_ports():
    found = subprocess.run(["ioreg", "-a", "-l", "-r", "-c", "IOUSBHostDevice"], capture_output=True, check=True).stdout
    return [name for node in (plistlib.loads(found) if found else []) for name in _in_registry(node)]


def _linux_ports(classes=Path("/sys/class/tty")):
    found = []
    for tty in classes.glob("tty[AU]*"):
        for folder in list((tty / "device").resolve().parents)[:3]:
            with contextlib.suppress(OSError, ValueError):
                if [int((folder / name).read_text(), 16) for name in ("idVendor", "idProduct")] == [VENDOR, PRODUCT]:
                    found.append(f"/dev/{tty.name}")
    return found


def _windows_ports():
    from serial.tools import list_ports
    return [port.device for port in list_ports.comports() if (port.vid, port.pid) == (VENDOR, PRODUCT)]


def find_ports():
    """Every logger that is plugged in now."""
    return sorted(set(_mac_ports() if MAC else _windows_ports() if WINDOWS else _linux_ports()))


class WindowsPort:
    """The same as lsw3.Port."""
    def __init__(self, name, rate):
        import serial
        self.port, self.buf = serial.Serial(name, rate, timeout=0.05), b""

    def write(self, data):
        self.port.write(data)

    def fill(self, timeout):
        self.port.timeout = max(0, timeout)
        self.buf += self.port.read(1)
        self.buf += self.port.read(self.port.in_waiting)


def open_port(name, rate):
    if WINDOWS:
        return WindowsPort(name, rate)
    from lsw3 import Port
    port = Port(name)
    port.baud(rate)
    return port


def problem():
    """What has to be done on this computer first, or None."""
    if WINDOWS:
        try:
            import serial  # noqa: F401
        except ImportError:
            return "Please run this first:  py -m pip install pyserial"
    elif not MAC:
        for name in Path("/proc").glob("[0-9]*/comm"):
            with contextlib.suppress(OSError):
                if name.read_text().strip() == "ModemManager":
                    return ("ModemManager is running. It talks to everything that is plugged in, and could ruin the transfer.\n"
                            "Please run this first:  sudo systemctl stop ModemManager")
    return None


@contextlib.contextmanager
def awake():
    """The computer does not fall asleep by itself."""
    if WINDOWS:
        import ctypes
        continuous, system, display = 0x80000000, 1, 2
        ctypes.windll.kernel32.SetThreadExecutionState(continuous | system | display)
        try:
            yield
        finally:
            ctypes.windll.kernel32.SetThreadExecutionState(continuous)
        return
    command = ["caffeinate", "-dims"] if MAC else ["systemd-inhibit", "--what=sleep:idle:handle-lid-switch", "sleep", "3600"]
    try:
        helper = subprocess.Popen(command, start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except FileNotFoundError:   # Linux without systemd
        helper = None
    try:
        yield
    finally:
        if helper:
            helper.terminate()
