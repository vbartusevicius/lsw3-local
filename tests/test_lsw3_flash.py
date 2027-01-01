"""Runs the real lsw3_flash.c against simulated flash. Needs a C compiler."""
import random
import shutil
import struct
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "firmware" / "tester"))
import image
from updater import Updater

WAITS, STARTS, RECORD = 0xA5, 6, 0x17F000
OK, LAYOUT, SIZE, HEADER, CHECKSUM, FLASH, BOOT_CONFIG, STATE = 0, -1, -2, -3, -4, -5, -6, -7
READY = 0x0A0A55A0
MB2 = 0x200000


def fake_app(size=40000):
    body = random.Random(1).randbytes(size - 8)
    return struct.pack("<II", 0x00118000, image.APP_BASE + 0x131) + body


def factory_record(flags=0x5C001):
    record = bytearray(b"\xff" * 0x1000)
    record[0:4] = struct.pack("<I", flags)
    record[4:12] = b"RDA5981\0"
    record[12:18] = bytes.fromhex("020000000001")
    record[0x180:0x190] = bytes(range(16))
    return bytes(record)


def boot_config():
    raw = bytearray(0x80)
    struct.pack_into("<I", raw, 0, 0x48464254)
    raw[26] = 7
    struct.pack_into("<I", raw, 4, image.crc(bytes(raw[8:])))
    return bytes(raw) + b"\0" * (0x1000 - 0x80)


def logger(size=MB2, banner=b"HF-LPBX30-2MB Bootloader V3.0.10"):
    flash = bytearray(b"\xff" * size)
    flash[0x1000:0x4000] = bytes((i * 31) & 0xFF for i in range(0x3000))
    flash[0x3364:0x3364 + len(banner)] = banner
    flash[0x4000:0x5000] = boot_config()
    flash[0x5000:0x6000] = factory_record()
    flash[0xC000:0xC000 + 40000] = fake_app()
    return flash


class SimulatedLogger(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shutil.which("cc") and not shutil.which("gcc"):
            raise unittest.SkipTest("no C compiler")
        cls.updater = Updater()
        cls.lib = cls.updater.lib
        cls.file = image.pack(fake_app(60000))

    def start(self, *args, **options):
        return self.updater.start(*args, **options)

    def value(self, name):
        return self.updater.value(name)

    def upload(self, *args, **options):
        return self.updater.upload(*args, **options)

    def pending(self, flash):
        raw = bytes(flash[0x4000:0x4080])
        magic, check, _, ota, _, address = struct.unpack("<6I", raw[:24])
        self.assertEqual(magic, 0x48464254)
        self.assertEqual(check, image.crc(raw[8:]))
        return ota == READY and address == 0x18100000

    def assert_safe(self, flash, before):
        self.assertEqual(self.value("sim_bad"), 0)
        self.assertEqual(flash[:0x4000], before[:0x4000])
        self.assertEqual(flash[0x5000:0xFF000], before[0x5000:0xFF000])


class FlashTest(SimulatedLogger):
    def test_good_file_in_any_chunk_size(self):
        for chunk in (1, 13, 255, 256, 257, 1024, 1460, len(self.file)):
            flash = logger()
            before = bytes(flash)
            self.assertEqual(self.start(flash), OK)
            self.assertEqual(self.upload(self.file, chunk), OK)
            self.assertEqual(flash[0x100000:0x100000 + len(self.file)], self.file)
            self.assertTrue(self.pending(flash))
            self.assertEqual(flash[0x4000 + 26], 7)
            self.assert_safe(flash, before)

    def test_damaged_or_wrong_files_never_request_an_install(self):
        good = self.file
        def edit(offset, value):
            return good[:offset] + value + good[offset + len(value):]
        cases = {
            "payload bit": (edit(5000, bytes([good[5000] ^ 1])), CHECKSUM),
            "last byte": (edit(len(good) - 1, bytes([good[-1] ^ 1])), CHECKSUM),
            "app checksum": (edit(32, b"\0\0\0\0"), CHECKSUM),
            "magic": (edit(0, b"XX"), HEADER),
            "type": (edit(24, b"\2"), HEADER),
            "header option": (edit(40, b"\1"), HEADER),
            "app too big": (edit(28, struct.pack("<I", 0xC8001)), SIZE),
            "too long": (good + b"\0", SIZE),
            "too short": (good[:-1], SIZE),
            "OpenBeken file": (b"\xae\xae" + good[2:], HEADER),
        }
        for name, (data, expected) in cases.items():
            with self.subTest(name):
                flash = logger()
                before = bytes(flash)
                self.start(flash)
                self.assertEqual(self.upload(data), expected)
                self.assertFalse(self.pending(flash))
                self.assert_safe(flash, before)

    def test_lzma_settings_the_bootloader_cannot_unpack(self):
        for offset, value in ((256, bytes([5 * 9 * 2 + 9 * 2 + 3])), (257, struct.pack("<I", 0x20000)), (261, b"\1")):
            raw = bytearray(self.file)
            raw[offset:offset + len(value)] = value
            raw[20:24] = struct.pack("<I", image.crc(bytes(raw[24:])))
            flash = logger()
            self.start(flash)
            self.assertEqual(self.upload(bytes(raw)), HEADER)
            self.assertFalse(self.pending(flash))

    def test_wrong_header_is_refused_before_erasing(self):
        flash = logger()
        flash[0x100000:0x100010] = b"previous content"
        self.start(flash)
        before = bytes(flash)
        self.assertEqual(self.upload(b"X" * 5000), HEADER)
        self.assertEqual(flash, before)

    def test_calls_out_of_order(self):
        flash = logger()
        self.start(flash)
        self.assertEqual(self.lib.LSW3_OTA_Write(b"x", 1), STATE)
        self.assertEqual(self.lib.LSW3_OTA_Finish(), STATE)
        self.assertEqual(self.upload(self.file[:5000], total=len(self.file)), SIZE)
        self.assertEqual(self.lib.LSW3_OTA_Finish(), STATE)
        self.assertEqual(self.lib.LSW3_OTA_Begin(0x80001), SIZE)
        self.assertEqual(self.lib.LSW3_OTA_Begin(0), SIZE)
        self.assertFalse(self.pending(flash))

    def test_unknown_or_small_modules_are_never_written(self):
        mirrored = logger()
        mirrored[0x101000:0x104000] = mirrored[0x1000:0x4000]
        for name, flash in (("1 MB bootloader", logger(banner=b"HF-LPBX30 Bootloader V3")), ("mirrored 1 MB chip", mirrored)):
            with self.subTest(name):
                before = bytes(flash)
                self.assertEqual(self.start(flash), LAYOUT)
                self.assertEqual(self.upload(self.file), LAYOUT)
                self.assertEqual(self.value("sim_ops"), 0)
                self.assertEqual(flash, before)

    def test_factory_data_is_copied_once_without_credentials(self):
        flash = logger()
        flash[0x5000:0x5004] = struct.pack("<I", 0x5C001 | 0x3C0E)
        self.start(flash)
        self.assertEqual(struct.unpack("<I", flash[0xFF000:0xFF004])[0], 0x5C001)
        self.assertEqual(flash[0xFF004:0xFF500], flash[0x5004:0x5500])
        after = bytes(flash)
        self.start(flash)
        self.assertEqual(self.value("sim_ops"), 0)
        self.assertEqual(flash, after)

    def test_factory_copy_survives_power_loss(self):
        flash = logger()
        self.start(flash)
        expected, steps = bytes(flash), self.value("sim_ops")
        for cut in range(1, steps):
            flash = logger()
            self.start(flash, cut_at=cut)
            self.start(flash)
            self.assertEqual(flash, expected)

    def test_missing_factory_data_writes_nothing(self):
        flash = logger()
        flash[0x5000:0x6000] = b"\xff" * 0x1000
        before = bytes(flash)
        self.assertEqual(self.start(flash), OK)
        self.assertEqual(flash, before)

    def test_damaged_boot_settings_are_left_alone(self):
        flash = logger()
        flash[0x4010] ^= 1
        before = bytes(flash[0x4000:0x5000])
        self.start(flash)
        self.assertEqual(self.upload(self.file), BOOT_CONFIG)
        self.assertEqual(flash[0x4000:0x5000], before)

    def test_every_single_flash_failure(self):
        flash = logger()
        self.start(flash)
        self.upload(self.file)
        setup = 6
        for step in range(setup + 1, self.value("sim_ops") + 1):
            flash = logger()
            before = bytes(flash)
            self.start(flash, fail_at=step)
            result = self.upload(self.file)
            self.assert_safe(flash, before)
            if result == OK:
                self.assertTrue(self.pending(flash))
                self.assertEqual(flash[0x100000:0x100000 + len(self.file)], self.file)
            else:
                self.assertEqual(result, FLASH)
                self.assertFalse(self.pending(flash))

    def test_the_last_sector_is_not_for_files(self):
        self.start(logger())
        self.assertEqual(self.lib.LSW3_OTA_Begin(0x7F000), OK)
        self.assertEqual(self.lib.LSW3_OTA_Begin(0x7F001), SIZE)


class RescueTest(SimulatedLogger):
    """When a new version does not start, the bootloader is asked to wait for an app over USB."""
    def run_once(self, flash, version="new", proven=False, **trouble):
        """One start. Returns what the firmware answered."""
        result = self.start(flash, **trouble) or self.updater.begin(version)
        return result or (self.updater.proven() if proven else OK)

    def waits(self, flash):
        self.pending(flash)     # the settings are valid
        return flash[0x401A] == WAITS

    def failed(self, starts=STARTS):
        flash = logger()
        for _ in range(starts):
            self.run_once(flash)
        return flash

    def assert_only_marker(self, flash, end=0x5000):
        clean = logger()
        now, before = bytearray(flash[0x4000:end]), clean[0x4000:end]
        now[4:8], now[0x1A] = before[4:8], before[0x1A]
        self.assertEqual(now, before)
        self.assertEqual(flash[:0x4000], clean[:0x4000])
        self.assertEqual(flash[0x5000:0xFF000], clean[0x5000:0xFF000])

    def test_waits_after_the_last_failed_start(self):
        flash = logger()
        settings = bytes(flash[0x4000:0x5000])
        for _ in range(STARTS):
            self.assertEqual(self.run_once(flash), OK)
            self.assertEqual(flash[0x4000:0x5000], settings)
        self.assertEqual(self.run_once(flash), OK)
        self.assertTrue(self.waits(flash))
        self.assert_only_marker(flash)
        self.assertEqual(self.value("sim_bad"), 0)

    def test_a_good_version_never_touches_the_boot_settings(self):
        flash = logger()
        settings = bytes(flash[0x4000:0x5000])
        self.run_once(flash)
        self.assertEqual(self.run_once(flash, proven=True), OK)
        after = bytes(flash)
        for _ in range(3 * STARTS):
            self.assertEqual(self.run_once(flash), OK)
            self.assertEqual(self.value("sim_ops"), 0)
        self.assertEqual(self.updater.proven(), OK)
        self.assertEqual(flash, after)
        self.assertEqual(flash[0x4000:0x5000], settings)

    def test_the_last_try_works(self):
        flash = self.failed()
        self.assertEqual(self.run_once(flash, proven=True), OK)
        self.assertFalse(self.waits(flash))
        self.assert_only_marker(flash)
        self.run_once(flash)
        self.assertEqual(self.value("sim_ops"), 0)

    def test_each_version_counts_for_itself(self):
        flash = self.failed()
        for _ in range(STARTS):
            self.run_once(flash, "newer")
            self.assertFalse(self.waits(flash))
        self.run_once(flash, "newer")
        self.assertTrue(self.waits(flash))

    def test_starts_over_when_the_waiting_was_ended(self):
        flash = self.failed(STARTS + 1)
        flash[0x401A] = 0
        flash[0x4004:0x4008] = struct.pack("<I", image.crc(bytes(flash[0x4008:0x4080])))
        for _ in range(STARTS):
            self.run_once(flash)
            self.assertFalse(self.waits(flash))
        self.run_once(flash)
        self.assertTrue(self.waits(flash))

    def test_only_the_first_start_of_a_version_is_the_first(self):
        """The board restarts once when its own network fails, and must not use up the starts that are counted here."""
        flash = logger()
        for version in ("new", "newer"):
            self.run_once(flash, version)
            self.assertTrue(self.updater.is_first_start())
            for _ in range(STARTS + 2):
                self.run_once(flash, version)
                self.assertFalse(self.updater.is_first_start())
        self.run_once(flash, "good", proven=True)
        self.run_once(flash, "good")
        self.assertFalse(self.updater.is_first_start())

    def test_leftovers_of_a_big_file_are_no_record(self):
        flash = logger()
        flash[RECORD:RECORD + 0x1000] = bytes(0x1000)
        for _ in range(STARTS):
            self.assertEqual(self.run_once(flash), OK)
            self.assertFalse(self.waits(flash))

    def test_an_update_and_the_record_do_not_disturb_each_other(self):
        flash = self.failed()
        self.run_once(flash)
        self.assertEqual(self.lib.LSW3_OTA_Begin(len(self.file)), OK)
        self.assertEqual(self.updater.proven(), OK)
        self.assertTrue(self.waits(flash), "not while an update is being stored")
        self.assertEqual(self.upload(self.file), OK)
        self.assertTrue(self.pending(flash))
        self.assertEqual(self.updater.proven(), OK)
        self.assertFalse(self.waits(flash))
        self.assertTrue(self.pending(flash), "the request survives")
        self.lib.LSW3_OTA_Begin(len(self.file))
        self.lib.LSW3_OTA_Cancel()
        self.assertEqual(self.lib.LSW3_OTA_Finish(), STATE)

    def test_nothing_is_written_without_a_known_layout_or_settings(self):
        damaged = logger()
        self.start(damaged)
        damaged[0x4010] ^= 1
        for name, flash, error in (("layout", logger(banner=b"HF-LPBX30 Bootloader V3"), LAYOUT), ("settings", damaged, BOOT_CONFIG)):
            with self.subTest(name):
                before = bytes(flash)
                self.start(flash)
                self.assertEqual(self.updater.begin("new"), error)
                self.assertEqual(self.updater.proven(), OK)
                self.assertEqual(flash, before)

    def test_every_flash_failure(self):
        for proven in (False, True):
            flash = self.failed()
            self.run_once(flash, proven=proven)
            for step in range(1, self.value("sim_ops") + 1):
                flash = self.failed()
                self.run_once(flash, proven=proven, fail_at=step)
                self.assert_only_marker(flash)
                self.waits(flash)

    def test_power_loss_at_every_step(self):
        """Losing it while the boot settings are written is the bootloader's own weak moment too: it starts the app then."""
        for proven in (False, True):
            flash = self.failed()
            self.run_once(flash, proven=proven)
            steps, broken = self.value("sim_ops"), 0
            for cut in range(1, steps):
                flash = self.failed()
                self.run_once(flash, proven=proven, cut_at=cut)
                settings = bytes(flash[0x4000:0x4080])
                if struct.unpack("<I", settings[4:8])[0] != image.crc(settings[8:]):
                    broken += 1
                    continue
                self.assert_only_marker(flash, end=0x4080)      # the bootloader uses no more of the sector
            self.assertLessEqual(broken, 4 if proven else 2)


if __name__ == "__main__":
    unittest.main()
