"""Unit tests for the LSW-3 tools. No hardware, no serial ports, standard library only."""
import gzip
import importlib.util
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parent.parent / "tools"
sys.path.insert(0, str(TOOLS))


def load(name):
    spec = importlib.util.spec_from_file_location(name, TOOLS / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


lsw3 = load("lsw3")
fake_inverter = load("fake_inverter")
usb_menu_test = load("usb_menu_test")


class Crc16Test(unittest.TestCase):
    def test_known_frame(self):
        self.assertEqual(lsw3.crc16(bytes.fromhex("010304000032")).hex(), "c52f")


class FakeInverterTest(unittest.TestCase):
    def test_read_reply_length_and_known_register(self):
        body = bytes.fromhex("010304000032")
        reply, what = fake_inverter.answer(body + lsw3.crc16(body))
        self.assertEqual(reply[:3], bytes([1, 3, 100]))
        self.assertEqual(len(reply), 103)
        self.assertEqual(int.from_bytes(reply[3 + 2 * 4:5 + 2 * 4], "big"), fake_inverter.REGISTERS[0x0404])
        self.assertEqual(what, "read 0x0400 +50")

    def test_write_function_6_refused(self):
        frame = bytes([1, 6, 0, 0, 0, 1]) + lsw3.crc16(bytes([1, 6, 0, 0, 0, 1]))
        reply, what = fake_inverter.answer(frame)
        self.assertEqual(reply[0], 1)
        self.assertEqual(reply[1], 0x86)
        self.assertEqual(reply[2], 1)
        self.assertTrue(what.startswith("REFUSED"))

    def test_write_function_0x10_refused(self):
        frame = bytes([1, 0x10, 0, 0, 0, 1]) + lsw3.crc16(bytes([1, 0x10, 0, 0, 0, 1]))
        reply, what = fake_inverter.answer(frame)
        self.assertEqual(reply[1], 0x90)
        self.assertEqual(reply[2], 1)
        self.assertTrue(what.startswith("REFUSED"))

    def test_malformed_count_refused(self):
        frame = bytes([1, 4, 0, 0, 0, 0]) + lsw3.crc16(bytes([1, 4, 0, 0, 0, 0]))
        reply, what = fake_inverter.answer(frame)
        self.assertEqual(reply[1], 0x84)
        self.assertEqual(reply[2], 1)
        self.assertTrue(what.startswith("REFUSED"))


class CommandRejectsNonReadOnly(unittest.TestCase):
    def test_rejects_before_io(self):
        class CrashPort:
            def flush(self):
                raise AssertionError("flush should not be called")
            def write(self, data):
                raise AssertionError("write should not be called")
        with self.assertRaises(PermissionError):
            lsw3.command(CrashPort(), 0x93)


class UsbMenuSendTest(unittest.TestCase):
    def test_rejects_S(self):
        with self.assertRaises(ValueError):
            usb_menu_test.send(None, b"S")

    def test_rejects_B(self):
        with self.assertRaises(ValueError):
            usb_menu_test.send(None, b"B")

    def test_allows_space_and_G(self):
        class Sink:
            def __init__(self):
                self.written = b""
            def write(self, data):
                self.written += data
        sink = Sink()
        usb_menu_test.send(sink, b" ")
        usb_menu_test.send(sink, b"G")
        self.assertEqual(sink.written, b" G")


class FakePort:
    def __init__(self, *chunks):
        self.buf, self.chunks, self.sent = b"", list(chunks), []

    def baud(self, rate):
        pass

    def write(self, data):
        self.sent.append(data)

    def fill(self, timeout):
        chunk = self.chunks.pop(0) if self.chunks else b""
        if isinstance(chunk, Exception):
            raise chunk
        self.buf += chunk


class FindMenuTest(unittest.TestCase):
    def test_menu_split_across_chunks(self):
        port = FakePort(b"\r\nHF-LPBX30-2MB Boot", b"loader V3")
        found, seen = usb_menu_test.find_menu(lambda: port, lambda line: None, 5)
        self.assertIs(found, port)
        self.assertIn(b"Bootloader", seen)
        self.assertEqual(set(port.sent), {b" "})

    def test_survives_port_drop(self):
        first, second = FakePort(b"noise", OSError(6, "gone")), FakePort(b"Run applications")
        ports = iter([first, None, second])
        found, seen = usb_menu_test.find_menu(lambda: next(ports), lambda line: None, 5)
        self.assertIs(found, second)
        self.assertNotIn(b"noise", seen)

    def test_gives_up(self):
        found, _ = usb_menu_test.find_menu(lambda: FakePort(), lambda line: None, 0.05)
        self.assertIsNone(found)


class LoggerPortTest(unittest.TestCase):
    def test_none_match_raises(self):
        with patch("lsw3.glob.glob", return_value=[]):
            with self.assertRaises(SystemExit):
                lsw3.logger_port()

    def test_one_match_returns_it(self):
        with patch("lsw3.glob.glob", return_value=["/dev/cu.wchusbserial99900000001"]):
            self.assertEqual(lsw3.logger_port(), "/dev/cu.wchusbserial99900000001")

    def test_several_match_raises(self):
        with patch("lsw3.glob.glob",
                   return_value=["/dev/cu.wchusbserial99900000001",
                                 "/dev/cu.wchusbserial12345678901"]):
            with self.assertRaises(SystemExit):
                lsw3.logger_port()

    def test_short_suffix_ignored(self):
        with patch("lsw3.glob.glob", return_value=["/dev/cu.wchusbserial1140"]):
            with self.assertRaises(SystemExit):
                lsw3.logger_port()

    def test_explicit_returned(self):
        self.assertEqual(lsw3.logger_port("/dev/cu.usbserial123"), "/dev/cu.usbserial123")


class LoadStubTest(unittest.TestCase):
    def test_rejects_wrong_hash(self):
        with patch.object(lsw3, "STUB_PATH") as stub_path:
            stub_path.exists.return_value = True
            stub_path.read_bytes.return_value = b"wrong stub content"
            with self.assertRaises(IOError):
                lsw3.load_stub()

    def test_bad_download_is_not_saved(self):
        with patch.object(lsw3, "STUB_PATH") as stub_path, patch("lsw3.urllib.request.urlopen") as urlopen:
            stub_path.exists.return_value = False
            urlopen.return_value.read.return_value = gzip.compress(b"wrong")
            with self.assertRaises(IOError):
                lsw3.load_stub()
            stub_path.write_bytes.assert_not_called()


if __name__ == "__main__":
    unittest.main()
