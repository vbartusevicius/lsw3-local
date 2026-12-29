"""Shared helpers for the LSW-3 logger tools (macOS, `Port` also on Linux; standard library only)."""
import fcntl, glob, gzip, hashlib, os, re, select, struct, sys, termios, time, urllib.request, zlib
from pathlib import Path

IOSSIOSPEED = 0x80085402
BAUD, CHIP_INFO, CRC32, FLASH_ID, READ = 0x07, 0x20, 0x8F, 0x90, 0x92
READ_ONLY = {BAUD, CHIP_INFO, CRC32, FLASH_ID, READ}
RDA5981_ID = 0x7272742E
FAST = 921600
BLOCK = 0x10000

STUB_PATH = Path(__file__).resolve().parent / "rda5981_ram_stub.bin"
STUB_URL = ("https://raw.githubusercontent.com/openshwprojects/BK7231GUIFlashTool/"
            "e73f0d02ec8c507c05b66a4525dda022b3bdaf9f/BK7231Flasher/Floaders/RDA5981_Stub.bin")
STUB_SHA256 = "3eaf5156329206654cd9797ab1c67b69b1ef2255272b448f239a30a5ba8f06d8"


class Port:
    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        fcntl.ioctl(self.fd, termios.TIOCEXCL)
        a = termios.tcgetattr(self.fd)
        a[0] = a[1] = a[3] = 0
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        a[4] = a[5] = termios.B9600
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        self.buf = b""

    def close(self):
        os.close(self.fd)

    def baud(self, rate):
        if sys.platform == "linux":
            a = termios.tcgetattr(self.fd)
            a[4] = a[5] = getattr(termios, f"B{rate}")
            termios.tcsetattr(self.fd, termios.TCSANOW, a)
            return
        fcntl.ioctl(self.fd, IOSSIOSPEED, struct.pack("Q", rate))

    def flush(self):
        termios.tcflush(self.fd, termios.TCIFLUSH)
        self.buf = b""

    def write(self, data):
        while data:
            select.select([], [self.fd], [], 1)
            try:
                data = data[os.write(self.fd, data[:512]):]
            except BlockingIOError:
                pass

    def fill(self, timeout):
        if select.select([self.fd], [], [], max(0, timeout))[0]:
            try:
                data = os.read(self.fd, 65536)
            except BlockingIOError:
                return
            if not data:
                raise OSError("the port is gone")
            self.buf += data

    def read(self, n, timeout):
        end = time.time() + timeout
        while len(self.buf) < n:
            if time.time() > end:
                raise TimeoutError(f"wanted {n} bytes, got {len(self.buf)}: {self.buf[:60]!r}")
            self.fill(end - time.time())
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def until(self, pattern, timeout):
        end = time.time() + timeout
        while not (m := re.search(pattern, self.buf)):
            if time.time() > end:
                raise TimeoutError(f"no {pattern!r} in {self.buf[-200:]!r}")
            self.fill(end - time.time())
        self.buf = self.buf[m.end():]
        return m


def command(port, kind, payload=b"", timeout=2, new_baud=None, allowed=READ_ONLY):
    if kind not in allowed:
        raise PermissionError(f"command {kind:#x} is not allowed here")
    frame = bytes([0xA5, kind]) + struct.pack("<H", len(payload)) + payload
    port.flush()
    port.write(frame + bytes([sum(frame) & 0xFF]))
    if new_baud:
        termios.tcdrain(port.fd)
        time.sleep(0.003)
        port.baud(new_baud)
    port.until(rb"\x5a", timeout)
    head = port.read(3, timeout)
    size = struct.unpack("<H", head[1:])[0]
    body = port.read(size + 2, timeout)
    if head[0] != kind or (0x5A + sum(head) + sum(body[:-1])) & 0xFF != body[-1]:
        raise IOError(f"bad reply to {kind:#x}: {(head + body)[:40].hex()}")
    if body[-2]:
        raise IOError(f"command {kind:#x} failed with status {body[-2]:#x}")
    return body[:-2]


def start_stub(port, stub, wait):
    port.baud(FAST)
    port.flush()
    print("Waiting for the logger to be powered on...", flush=True)
    end = time.time() + wait
    while b"Boot >" not in port.buf:
        if time.time() > end:
            raise TimeoutError("bootloader never answered")
        port.write(b"\r\n")
        port.fill(0.03)
        port.buf = port.buf[-4096:]
    print("Bootloader found, loading the read helper into RAM", flush=True)
    time.sleep(0.05)
    port.flush()
    port.write(b"loadb 00100000 %X\r" % len(stub))
    port.until(rb"Download", 2)
    time.sleep(0.02)
    port.write(stub)
    port.until(rb"Done", 5)
    port.write(b"checksum 1 00100000 %d\r" % len(stub))
    crc = int(port.until(rb"CRC32[^\r\n]*?0x([0-9a-fA-F]{8})", 2)[1], 16)
    if crc != zlib.crc32(stub) ^ 0xFFFFFFFF:
        raise IOError("helper was corrupted on the way to RAM")
    port.write(b"\rgo 2 100001\r")
    termios.tcdrain(port.fd)
    time.sleep(0.05)
    port.baud(115200)


def crc16(data):
    value = 0xFFFF
    for byte in data:
        value ^= byte
        for _ in range(8):
            value = (value >> 1) ^ (0xA001 if value & 1 else 0)
    return value.to_bytes(2, "little")


def logger_port(explicit=None):
    """The logger's own USB plug. CH343 port names end in its long serial number, CH341 adapters in a short one."""
    if explicit is not None:
        return explicit
    matches = [p for p in glob.glob("/dev/cu.wchusbserial*")
               if re.fullmatch(r"/dev/cu\.wchusbserial\d{9,}", p)]
    if not matches:
        raise SystemExit("no logger USB port found (expected /dev/cu.wchusbserial<9+ digits>)")
    if len(matches) > 1:
        raise SystemExit(f"multiple logger USB ports found: {' '.join(sorted(matches))}")
    return matches[0]


def load_stub():
    cached = STUB_PATH.exists()
    data = STUB_PATH.read_bytes() if cached else gzip.decompress(urllib.request.urlopen(STUB_URL, timeout=30).read())
    digest = hashlib.sha256(data).hexdigest()
    if digest != STUB_SHA256:
        raise IOError(f"stub hash mismatch: got {digest}, expected {STUB_SHA256}")
    if not cached:
        STUB_PATH.write_bytes(data)
    return data
