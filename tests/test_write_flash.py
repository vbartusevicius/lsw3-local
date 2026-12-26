"""Runs tools/write_flash.py against the real RAM helper in an emulator. Needs unicorn and the downloaded helper."""
import random
import struct
import sys
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import lsw3
import write_flash as wf

try:
    from unicorn import UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
    from unicorn.arm_const import UC_ARM_REG_PC
    SKIP = None if lsw3.STUB_PATH.exists() else "helper not downloaded"
except ImportError:
    SKIP = "unicorn not installed"

RAM, UART, FLASH_CTL, DMA = 0x00100000, 0x40012000, 0x17FFF000, 0x40181000


class Chip:
    """Flash that survives restarts, plus the helper running in RAM."""

    def __init__(self, flash):
        self.flash, self.log, self.boots, self.die_after = bytearray(flash), [], 0, []

    def boot(self):
        self.boots += 1
        self.budget = self.die_after.pop(0) if self.die_after else None
        self.rx, self.tx, self.fifo, self.answer = bytearray(), bytearray(), bytearray(), []
        uc = self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        uc.mem_map(RAM, 0x20000)
        uc.mem_write(RAM, lsw3.load_stub())
        uc.mem_map(0x18000000, 0x200000)
        uc.mem_write(0x18000000, bytes(self.flash))
        for base, size in ((0x40000000, 0x12000), (0x40013000, 0xED000), (0x40100000, 0x81000), (0x40182000, 0x7E000)):
            uc.mem_map(base, size)
        self.registers = {(DMA, 0x80): 1}
        for base in (UART, FLASH_CTL, DMA):
            uc.mmio_map(base, 0x1000, self.read, base, self.write, base)
        self.pc, self.stale = RAM, 0

    def read(self, uc, offset, size, base):
        if (base, offset) == (UART, 0x14):
            if self.rx:
                return 1
            self.idle += 1
            if self.idle > 50:
                uc.emu_stop()
            return 0
        if (base, offset) == (UART, 0):
            self.idle = 0
            return self.rx.pop(0)
        if (base, offset) == (FLASH_CTL, 0x10):
            return self.answer.pop(0) if len(self.answer) > 1 else (self.answer or [0])[0]
        if (base, offset) == (UART, 0x20):
            return 0
        return self.registers.get((base, offset), 0)

    def write(self, uc, offset, size, value, base):
        self.registers[base, offset] = value
        if (base, offset) == (UART, 0) and not self.registers.get((UART, 0xC), 0) & 0x80:
            self.tx.append(value & 0xFF)
        elif (base, offset) == (FLASH_CTL, 8):
            self.fifo.append(value & 0xFF)
        elif (base, offset) == (FLASH_CTL, 0):
            self.flash_command(uc, value & 0xFF, value >> 8)
        elif (base, offset) == (DMA, 0x44):
            self.crc = value
        elif (base, offset) == (DMA, 0):
            data = bytes(uc.mem_read(self.registers[DMA, 4], self.registers[DMA, 12] * 4))
            self.stale -= len(data)
            if -len(data) <= self.stale <= 0:
                self.refresh_cache()
            self.crc = zlib.crc32(data, self.crc ^ 0xFFFFFFFF) ^ 0xFFFFFFFF
            self.registers[DMA, 0x4C] = self.crc
            self.registers[DMA, 0x80] = 1

    def flash_command(self, uc, kind, address):
        self.answer = {0x9F: [0x85, 0x60, 0x15]}.get(kind, [0])
        if kind in (0x20, 0xD8):
            size = 0x1000 if kind == 0x20 else 0x10000
            self.change("erase", address, b"\xff" * size)
        elif kind == 0x02:
            old = self.flash[address:address + 256]
            self.change("write", address, bytes(a & b for a, b in zip(old, self.fifo)))
            self.fifo.clear()

    def change(self, kind, address, data):
        self.log.append((kind, address, len(data)))
        if self.budget is not None:
            self.budget -= 1
            if self.budget < 0:
                data = b""
        self.flash[address:address + len(data)] = data
        self.stale = 0x40000
        if kind == "write":
            self.refresh_cache()

    def refresh_cache(self):
        self.stale = 0
        self.uc.mem_write(0x18000000, bytes(self.flash))

    def run(self):
        if self.budget is not None and self.budget < 0:
            return b""
        self.idle = 0
        self.uc.emu_start(self.pc | 1, 0, timeout=20_000_000)
        self.pc = self.uc.reg_read(UC_ARM_REG_PC)
        out, self.tx = bytes(self.tx), bytearray()
        return out


class ChipPort(lsw3.Port):
    def __init__(self, chip):
        self.chip, self.buf, self.damage = chip, b"", 0

    def baud(self, rate):
        pass

    def flush(self):
        self.buf = b""

    def write(self, data):
        if self.damage and len(data) > 1000:
            self.damage -= 1
            data = data[:500] + bytes([data[500] ^ 1]) + data[501:]
        self.chip.rx += data

    def fill(self, timeout):
        self.buf += self.chip.run()


def dump(seed=1):
    data = bytearray(b"\xff" * wf.SIZE)
    data[0x1000:0x4000] = random.Random(9).randbytes(0x3000)
    data[0x1100:0x1118] = b"HF-LPBX30-2MB Bootloader"
    data[0x4000:0x4004] = b"TBFH"
    data[0xC000:0x40000] = random.Random(seed).randbytes(0x34000)
    return bytes(data)


@unittest.skipIf(SKIP, SKIP)
class WriteFlashTest(unittest.TestCase):
    def setUp(self):
        self.clock = 0.0
        patches = [patch.object(wf, "start_stub", lambda port, stub, wait: port.chip.boot()),
                   patch("time.sleep", lambda s: None), patch("time.time", self.time), patch("builtins.print")]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)
        self.asked = []

    def time(self):
        self.clock += 0.002
        return self.clock

    def logger(self, chip):
        return wf.Logger(ChipPort(chip), b"")

    def yes(self, question, word):
        self.asked.append(word)

    def test_selftest_leaves_flash_as_it_was(self):
        chip = Chip(dump())
        wf.selftest(self.logger(chip), self.yes)
        self.assertEqual(chip.flash, dump())
        self.assertEqual(self.asked, ["TEST"])
        self.assertTrue(any(kind == "write" for kind, _, _ in chip.log))
        for _, address, size in chip.log:
            self.assertTrue(wf.SELFTEST <= address and address + size <= wf.SELFTEST + 0x2000)

    def test_selftest_refuses_used_area(self):
        data = bytearray(dump())
        data[wf.SELFTEST + 5] = 0
        chip = Chip(data)
        with self.assertRaises(SystemExit):
            wf.selftest(self.logger(chip), self.yes)
        self.assertEqual((chip.log, self.asked), ([], []))

    def test_restore_writes_only_what_differs(self):
        good = dump()
        now = bytearray(good)
        now[0xC000:0x20000] = random.Random(5).randbytes(0x14000)
        now[0x4010] = 0
        now[0xFF000:0xFF100] = bytes(256)
        chip = Chip(now)
        wf.restore(self.logger(chip), good, ask=self.yes)
        self.assertEqual(chip.flash, good)
        erased = {a for kind, a, _ in chip.log if kind == "erase"}
        self.assertEqual(erased, {0x4000, 0xFF000} | set(range(0xC000, 0x20000, 0x1000)))
        self.assertEqual([a for kind, a, _ in chip.log if kind == "erase"][-1], 0x4000)

    def test_restore_survives_restarts_at_any_point(self):
        good = dump()
        now = bytearray(good)
        now[0xC000:0x14000] = random.Random(5).randbytes(0x8000)
        for cut in (0, 1, 7, 64, 100, 130):
            chip = Chip(now)
            chip.die_after = [cut, cut + 3]
            wf.restore(self.logger(chip), good, ask=self.yes)
            self.assertEqual(chip.flash, good)
            self.assertGreaterEqual(chip.boots, 2)

    def test_restore_pauses_before_the_watchdog(self):
        good = dump()
        now = bytearray(good)
        now[0xC000:0x20000] = bytes(0x14000)
        chip = Chip(now)
        with patch.object(wf, "SAFE_SECONDS", 0.8):
            wf.restore(self.logger(chip), good, ask=self.yes)
        self.assertEqual(chip.flash, good)
        self.assertGreater(chip.boots, 1)

    def test_bootloader_is_protected(self):
        now = bytearray(dump())
        now[0x2000] ^= 1
        chip = Chip(now)
        with self.assertRaises(SystemExit):
            wf.restore(self.logger(chip), dump(), ask=self.yes)
        self.assertEqual((chip.log, self.asked), ([], []))
        wf.restore(self.logger(chip), dump(), bootloader=True, ask=self.yes)
        self.assertEqual(chip.flash, dump())

    def test_saying_no_writes_nothing(self):
        now = bytearray(dump())
        now[0xC000] ^= 1
        for action in (lambda l: wf.selftest(l), lambda l: wf.restore(l, dump())):
            chip = Chip(now)
            with patch("builtins.input", return_value="no"), self.assertRaises(SystemExit):
                action(self.logger(chip))
            self.assertEqual(chip.log, [])

    def test_damaged_packets_are_sent_again(self):
        now = bytearray(dump())
        now[0xC000:0xE000] = bytes(0x2000)
        chip = Chip(now)
        logger = self.logger(chip)
        logger.port.damage = 3
        wf.restore(logger, dump(), ask=self.yes)
        self.assertEqual(chip.flash, dump())
        self.assertEqual(logger.port.damage, 0)

    def test_bad_ranges_are_refused(self):
        logger = self.logger(Chip(dump()))
        for address, data in ((1, bytes(4096)), (0xC000, bytes(100)), (0x1FF000, bytes(8192)), (-4096, bytes(4096)), (0xC000, b"")):
            with self.assertRaises(ValueError):
                logger.write(address, data)


class DumpTest(unittest.TestCase):
    def test_only_full_backups_are_accepted(self):
        import tempfile
        for data in (b"", dump()[:-1], bytes(wf.SIZE)):
            with tempfile.NamedTemporaryFile() as file:
                file.write(data)
                file.flush()
                with self.assertRaises(SystemExit):
                    wf.load_dump(file.name)


if __name__ == "__main__":
    unittest.main()
