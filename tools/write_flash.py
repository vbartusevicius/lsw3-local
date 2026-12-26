#!/usr/bin/env python3
"""Write to the LSW-3's flash over the 3-pin serial header (macOS, standard library only).

  selftest           write, check and erase two unused sectors. Touches nothing the logger needs.
  compare DUMP       show which sectors differ from a backup. Writes nothing.
  restore DUMP       make the flash equal to a backup, changing only sectors that differ.

restore keeps the bootloader area (below 0x4000) out unless --bootloader is given. selftest and restore ask for
confirmation. If the logger restarts part-way, the tool waits for it and carries on from what still differs.
"""
import argparse, binascii, struct, sys, termios, time, zlib
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lsw3 import CHIP_INFO, CRC32, FLASH_ID, READ_ONLY, RDA5981_ID, Port, command, load_stub, start_stub

WRITE = 0x91
ALLOWED = READ_ONLY | {WRITE}
SIZE, SECTOR, BLOCK, CHUNK = 0x200000, 0x1000, 0x10000, 0x4000
BOOTLOADER_END = 0x4000
SELFTEST = 0x140000
SAFE_SECONDS = 150


class Lost(Exception):
    """The helper stopped answering, usually because the logger restarted."""


class Logger:
    def __init__(self, port, stub, wait=900):
        self.port, self.stub, self.wait, self.started = port, stub, wait, None

    def connect(self):
        """Always from a fresh restart, so the time until the watchdog acts is known."""
        start_stub(self.port, self.stub, self.wait)
        self.started = time.time()
        flash_id = self.ask(FLASH_ID)
        if struct.unpack("<I", self.ask(CHIP_INFO)[:4])[0] != RDA5981_ID or flash_id[2] not in (0x15, 0x35):
            raise SystemExit("this is not an RDA5981 with 2 MB flash, nothing was written")

    def ask(self, kind, payload=b"", timeout=2):
        for attempt in range(3):
            try:
                return command(self.port, kind, payload, timeout)
            except (TimeoutError, IOError):
                time.sleep(0.1)
        raise Lost("the helper stopped answering")

    def crc(self, address, size):
        return struct.unpack("<I", self.ask(CRC32, struct.pack("<II", address, size), 10))[0]

    def running_out_of_time(self):
        return time.time() - self.started > SAFE_SECONDS

    def write(self, address, data):
        if address % SECTOR or len(data) % SECTOR or not data or address < 0 or address + len(data) > SIZE:
            raise ValueError(f"refusing to write {len(data)} bytes at {address:#x}")
        port = self.port
        try:
            command(port, WRITE, struct.pack("<II", address, len(data)), 2, allowed=ALLOWED)
            port.until(rb"C", 15)
            for number, start in enumerate(range(0, len(data), 1024), 1):
                body = data[start:start + 1024]
                packet = bytes([2, number & 0xFF, ~number & 0xFF]) + body + struct.pack(">H", binascii.crc_hqx(body, 0))
                self.send(packet)
            self.send(b"\x04")
        except (TimeoutError, IOError) as error:
            raise Lost(f"writing at {address:#x} stopped: {error}") from None
        if self.crc(address, len(data)) != zlib.crc32(data):
            # The chip reads flash through a cache that an erase does not refresh. Reading the other half replaces it.
            self.crc(0 if address >= SIZE // 2 else SIZE // 2, SIZE // 2)
            if self.crc(address, len(data)) != zlib.crc32(data):
                raise IOError(f"flash at {address:#x} does not match after writing")

    def send(self, packet):
        for attempt in range(10):
            self.port.flush()
            self.port.write(packet)
            answer = self.port.until(rb"[\x06\x15\x18]", 3)[0]
            if answer == b"\x06":
                return
            if answer == b"\x18":
                raise IOError("the helper cancelled")
        raise IOError("too many damaged packets")


def differences(logger, image):
    """Sector addresses where the chip differs from the image."""
    found = []
    for block in range(0, SIZE, BLOCK):
        if logger.crc(block, BLOCK) != zlib.crc32(image[block:block + BLOCK]):
            found += [s for s in range(block, block + BLOCK, SECTOR) if logger.crc(s, SECTOR) != zlib.crc32(image[s:s + SECTOR])]
    return found


def runs(sectors):
    """Join neighbouring sectors into (start, end) ranges of at most CHUNK bytes."""
    joined = []
    for sector in sectors:
        if joined and joined[-1][1] == sector and sector - joined[-1][0] < CHUNK:
            joined[-1][1] = sector + SECTOR
        else:
            joined.append([sector, sector + SECTOR])
    return joined


def write_order(sectors):
    """Boot settings last, so an interrupted restore never leaves an update request without its app."""
    return sorted(sectors, key=lambda s: (s == 0x4000, s))


def load_dump(path):
    image = Path(path).read_bytes()
    if len(image) != SIZE or image[0x4000:0x4004] != b"TBFH" or b"HF-LPBX30-2MB Bootloader" not in image[0x1000:0x4000]:
        raise SystemExit("this is not a full 2 MB LSW-3 backup")
    return image


def confirm(question, word):
    print(question)
    if input(f"Type {word} to continue: ").strip() != word:
        raise SystemExit("Stopped. Nothing was written.")


def describe(sectors):
    print(f"{len(sectors)} of {SIZE // SECTOR} sectors differ")
    joined = []
    for sector in sectors:
        if joined and joined[-1][1] == sector:
            joined[-1][1] = sector + SECTOR
        else:
            joined.append([sector, sector + SECTOR])
    for start, end in joined:
        print(f"  {start:#08x} to {end - 1:#08x}")


def selftest(logger, ask=confirm):
    logger.connect()
    blank = zlib.crc32(b"\xff" * 2 * SECTOR)
    around = logger.crc(0, SELFTEST), logger.crc(SELFTEST + 2 * SECTOR, SIZE - SELFTEST - 2 * SECTOR)
    if logger.crc(SELFTEST, 2 * SECTOR) != blank:
        raise SystemExit(f"flash at {SELFTEST:#x} is not empty, nothing was written")
    ask(f"This writes 8 KB at {SELFTEST:#x}, an empty part of the update area, checks it and erases it again.", "TEST")
    if logger.running_out_of_time():
        raise SystemExit("Too much time passed since the restart. Nothing was written. Please run it again.")
    pattern = b"".join(struct.pack("<I", (i * 2654435761) & 0xFFFFFFFF) for i in range(SECTOR // 2))
    logger.write(SELFTEST, pattern)
    print("  ok    wrote and checked 8 KB")
    logger.write(SELFTEST, b"\xff" * 2 * SECTOR)
    print("  ok    erased it again")
    after = logger.crc(0, SELFTEST), logger.crc(SELFTEST + 2 * SECTOR, SIZE - SELFTEST - 2 * SECTOR)
    if after != around:
        raise IOError("flash outside the test area changed")
    print("  ok    the rest of the flash is unchanged\nPASSED")


def restore(logger, image, bootloader=False, ask=confirm):
    logger.connect()
    sectors = differences(logger, image)
    describe(sectors)
    low = [s for s in sectors if s < BOOTLOADER_END]
    if low and not bootloader:
        raise SystemExit("The bootloader area differs too. Nothing was written. Add --bootloader if that is intended.")
    if not sectors:
        print("Nothing to do")
        return
    ask(f"This replaces those {len(sectors)} sectors with the backup.", "RESTORE")
    while True:
        try:
            if logger.running_out_of_time():
                raise Lost("time for a fresh restart, before the watchdog acts")
            for start, end in runs(write_order(sectors)):
                if logger.running_out_of_time():
                    raise Lost("time for a fresh restart, before the watchdog acts")
                logger.write(start, image[start:end])
                print(f"  ok    {start:#08x} to {end - 1:#08x}", flush=True)
            if logger.crc(0, SIZE) == zlib.crc32(image):
                print("PASSED: the flash equals the backup")
                return
        except Lost as reason:
            print(f"  {reason}. Restart the logger; the rest will follow.", flush=True)
        while True:
            try:
                logger.connect()
                sectors = differences(logger, image)
                break
            except Lost:
                print("  lost it again, waiting for another restart", flush=True)
        if [s for s in sectors if s < BOOTLOADER_END] and not bootloader:
            raise SystemExit("The bootloader area now differs. Stopped.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", help="USB-UART adapter on the 3-pin header, not the logger's own USB plug")
    sub = ap.add_subparsers(dest="action", required=True)
    sub.add_parser("selftest")
    sub.add_parser("compare").add_argument("dump")
    p = sub.add_parser("restore")
    p.add_argument("dump")
    p.add_argument("--bootloader", action="store_true", help="also replace the bootloader area")
    args = ap.parse_args()
    image = load_dump(args.dump) if args.action != "selftest" else None
    logger = Logger(Port(args.port), load_stub())
    if args.action == "selftest":
        selftest(logger)
    elif args.action == "restore":
        restore(logger, image, args.bootloader)
    else:
        logger.connect()
        describe(differences(logger, image))


if __name__ == "__main__":
    try:
        main()
    except (Lost, OSError, TimeoutError, termios.error) as error:
        sys.exit(f"FAILED: {error}")
