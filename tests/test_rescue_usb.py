"""The PC's side of the rescue over USB, against a model of the bootloader's receiver. No hardware, standard library only.

The model follows the bootloader's code. The real one runs in tools/check.sh rescue, which needs a private backup.
"""
import binascii
import contextlib
import os
import random
import signal
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import rescue_usb
import usb_port
from rescue_usb import PortLost, Sender


class Receiver:
    """Is the port, too. Time only passes in fill()."""
    LIMIT = 4000

    def __init__(self, pause=1.325, lose_byte=(), lose_packet_part=(), lose_answer=(), unplug_at=None, restart_at=None,
                 late_answer=(), watchdog=None):
        self.now, self.pause, self.buf = 0.0, pause, b""
        self.input, self.output = [], []            # (time, byte)
        self.lose_byte, self.lose_part, self.lose_answer = set(lose_byte), set(lose_packet_part), set(lose_answer)
        self.unplug_at, self.restart_at, self.packets, self.answers = unplug_at, restart_at, 0, 0
        self.late_answer, self.watchdog = set(late_answer), watchdog
        self.app, self.ended, self.alive = bytearray(), None, self.run()
        self.wake = next(self.alive)

    def clock(self):
        return self.now

    def write(self, data):
        if self.now > self.LIMIT or self.packets > self.LIMIT:
            raise AssertionError("it never ends")
        if self.unplug_at is not None and self.packets >= self.unplug_at:
            raise OSError("gone")
        if len(data) > 1000:
            self.packets += 1
            if self.packets in self.lose_byte:
                data = data[:500] + data[501:]
            if self.packets in self.lose_part:
                data = data[:300]
            if self.packets == self.restart_at:
                return self.restart()
            self.now += 0.05                        # on the wire
            if self.watchdog and self.now >= self.watchdog:
                self.restart()
                data = data[-10:]                   # what is still to come, with a bootloader that starts at once
        self.input += data

    def restart(self):
        self.alive.close()
        self.input, self.app, self.alive = [], bytearray(), self.run()
        self.wake, self.watchdog = self.now + 0.7 * self.pause, None

    def fill(self, timeout):
        if self.watchdog and self.now >= self.watchdog:
            self.restart()
        end = self.now + timeout
        while self.ended is None and (self.input or self.wake <= end):
            if not self.input:
                self.now = max(self.now, self.wake)
            try:
                self.wake = self.alive.send(None)
            except StopIteration:
                break
            if self.output:
                break
        if self.output:
            self.buf += bytes(self.output)
            self.output = []
        else:
            self.now = end

    def byte(self, limit):
        end = self.now + limit * self.pause
        while not self.input:
            if self.now >= end:
                return None
            yield end
        return self.input.pop(0)

    def say(self, value):
        self.answers += 1
        if self.answers in self.late_answer:
            self.now += 1.5             # as if the flash took long, but no byte is lost
        if self.answers not in self.lose_answer:
            self.output.append(value)

    def run(self):
        head = None
        while head is None:
            self.output.append(0x43)
            head = yield from self.byte(1)
        while True:
            if head == 4:
                self.say(6)
                self.ended = "complete"
                return
            if head != 2:
                self.ended = f"gave up at {head}"
                return
            packet = []
            for _ in range(1028):
                packet.append((yield from self.byte(0.1)))
            body = bytes(value or 0 for value in packet[2:1026])
            number = len(self.app) // 1024 + 1 & 0xFF
            good = None not in packet and packet[0] == number and packet[1] == number ^ 0xFF \
                and binascii.crc_hqx(body, 0) == packet[1026] << 8 | packet[1027]
            if good:
                self.app += body
            self.say(6 if good else 0x15)
            head = yield from self.byte(2)


class SenderTest(unittest.TestCase):
    app = random.Random(5).randbytes(300 * 1024 + 77)

    def send(self, **trouble):
        receiver = Receiver(**trouble)
        sender = Sender(receiver, say=lambda _: None, clock=receiver.clock)
        self.assertTrue(sender.wait_for_question(10))
        sender.send(self.app)
        return receiver

    def assert_complete(self, receiver):
        self.assertEqual(receiver.ended, "complete")
        self.assertEqual(receiver.app[:len(self.app)], self.app)
        self.assertEqual(set(receiver.app[len(self.app):]), {0x1A})

    def test_whole_app(self):
        self.assert_complete(self.send())

    def test_a_faster_or_slower_clock(self):
        for pause in (1.22, 1.43):
            with self.subTest(pause):
                self.assert_complete(self.send(pause=pause, lose_answer=(9,), lose_packet_part=(20,), late_answer=(30,)))
        for pause in (0.3, 1.0, 1.6):
            with self.subTest(pause):
                receiver = Receiver(pause)
                self.assertFalse(Sender(receiver, print, receiver.clock).wait_for_question(20), "its limits are not known")

    def test_lost_bytes(self):
        self.assert_complete(self.send(lose_byte=(1, 2, 90, 303)))

    def test_most_of_a_packet_lost(self):
        self.assert_complete(self.send(lose_packet_part=(1, 40)))

    def test_lost_answers(self):
        self.assert_complete(self.send(lose_answer=(1, 50, 300)))

    def test_lost_last_answer(self):
        self.assert_complete(self.send(lose_answer=(302,)))

    def test_the_external_watchdog_restarts_the_logger(self):
        for at in (1, 2, 100, 258, 301):
            for pause in (1.22, 1.43):
                with self.subTest(at=at, pause=pause):
                    self.assert_complete(self.send(restart_at=at, pause=pause))

    def test_no_packet_is_on_its_way_when_the_watchdog_is_due(self):
        # Two packets that were mostly lost take 2 x 96 s, so that packets would be sent again when it restarts the logger
        for at in (196, 198, 200, 238):
            with self.subTest(at):
                self.assert_complete(self.send(lose_packet_part=(40, 80), watchdog=at))

    def test_late_answers(self):
        self.assert_complete(self.send(late_answer=(1, 77, 301)))

    def test_a_console_that_stands_still_or_is_closed_does_not_stop_it(self):
        def stands_still(*_, **__):
            threading.Event().wait()

        for trouble in (stands_still, BrokenPipeError, ValueError):
            with self.subTest(trouble), mock.patch("builtins.print", side_effect=trouble):
                console = rescue_usb.Console()
                receiver = Receiver()
                sender = Sender(receiver, console.lines.put, clock=receiver.clock)
                sender.wait_for_question(10)
                sender.send(self.app)
                self.assert_complete(receiver)

    def test_nothing_from_the_terminal_stops_it(self):
        sent = []

        class Sending:
            say = staticmethod(lambda _: None)

            def send(self, app):
                for name in ("SIGINT", "SIGTERM", "SIGHUP", "SIGQUIT", "SIGTSTP", "SIGTTIN", "SIGTTOU"):
                    os.kill(os.getpid(), getattr(signal, name))
                sent.append(app)
        with mock.patch.object(rescue_usb.usb_port, "awake", contextlib.nullcontext):
            rescue_usb.send(Sending(), b"app")
        self.assertEqual(sent, [b"app"])
        self.assertIs(signal.getsignal(signal.SIGINT), signal.default_int_handler)

    def test_unplugged(self):
        with self.assertRaises(PortLost):
            self.send(unplug_at=100)

    def test_other_output_is_no_question(self):
        receiver = Receiver()
        receiver.alive.close()
        receiver.wake = float("inf")
        noise = iter([b"\x01\x03CC", b"C", b"\x00", b"CC", b"C", b"boot"])

        def fill(timeout):
            receiver.now += timeout
            receiver.buf += next(noise, b"")
        receiver.fill = fill
        self.assertFalse(Sender(receiver, print, receiver.clock).wait_for_question(5))

    def test_end_the_waiting(self):
        receiver = Receiver()
        sender = Sender(receiver, print, receiver.clock)
        sender.wait_for_question(10)
        sender.start_installed()
        receiver.fill(1)
        self.assertEqual((receiver.ended, bytes(receiver.app)), ("gave up at 120", b""))


class ComputerTest(unittest.TestCase):
    """What differs between the systems. Windows itself was never tried."""
    def test_finds_the_logger_on_linux(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            for tty, usb, product, below in (("ttyACM0", "1-1", "55d3", ""), ("ttyUSB0", "1-2", "7523", "ttyUSB0"), ("ttyACM7", "1-3", "55d3", "")):
                device = root / "devices" / usb / f"{usb}:1.0" / below
                device.mkdir(parents=True)
                (root / "devices" / usb / "idVendor").write_text("1a86\n")
                (root / "devices" / usb / "idProduct").write_text(product + "\n")
                (root / "tty" / tty).mkdir(parents=True)
                (root / "tty" / tty / "device").symlink_to(device)
            self.assertEqual(sorted(usb_port._linux_ports(root / "tty")), ["/dev/ttyACM0", "/dev/ttyACM7"])

    def test_finds_the_logger_on_a_mac_whatever_the_driver_calls_it(self):
        def device(product, port):
            return {"idVendor": 0x1A86, "idProduct": product, "IORegistryEntryChildren": [{"IORegistryEntryChildren": [{"IOCalloutDevice": port}]}]}
        hub = {"idVendor": 1, "idProduct": 1, "IORegistryEntryChildren": [device(0x55D3, "/dev/cu.usbmodem1"), device(0x7523, "/dev/cu.other")]}
        self.assertEqual(list(usb_port._in_registry(hub)), ["/dev/cu.usbmodem1"])

    def test_takes_only_a_logger_that_is_plugged_in_now(self):
        seen = iter([["other", "logger"], ["other", "logger"], ["other"], ["other"], ["logger", "other"]])
        with mock.patch.object(usb_port, "find_ports", lambda: next(seen)), mock.patch("builtins.print"), mock.patch("time.sleep"):
            self.assertEqual(rescue_usb.wait_for_logger(60), "logger")

    def test_starts_without_the_modules_windows_does_not_have(self):
        code = ("import sys; sys.platform = 'win32'; sys.modules.update(fcntl=None, termios=None, serial=None); "
                "sys.path.insert(0, 'tools'); import rescue_usb, usb_port; print(usb_port.problem())")
        result = subprocess.run([sys.executable, "-B", "-c", code], cwd=Path(__file__).resolve().parent.parent, capture_output=True, text=True)
        self.assertIn("pip install pyserial", result.stdout, result.stderr)

    @unittest.skipUnless(sys.platform == "linux", "a Linux terminal")
    def test_sends_through_a_serial_port_of_linux(self):
        ours, theirs = os.openpty()
        port = usb_port.open_port(os.ttyname(theirs), rescue_usb.BAUD)
        receiver, app = Receiver(), random.Random(6).randbytes(9000)
        os.set_blocking(ours, False)

        def logger():
            begin = time.monotonic()
            while receiver.ended is None:
                with contextlib.suppress(BlockingIOError):
                    receiver.input += os.read(ours, 4096)
                receiver.fill(max(0, time.monotonic() - begin - receiver.now))
                os.write(ours, receiver.buf)
                receiver.buf = b""
                time.sleep(0.001)
        thread = threading.Thread(target=logger, daemon=True)
        thread.start()
        sender = Sender(port, lambda _: None)
        self.assertTrue(sender.wait_for_question(20))
        sender.send(app)
        thread.join(5)
        self.assertEqual((receiver.ended, receiver.app[:len(app)]), ("complete", app))


if __name__ == "__main__":
    unittest.main()
