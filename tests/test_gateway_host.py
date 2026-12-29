"""Other programs reading through the logger: the real network server, a simulated inverter, real client libraries."""
import random
import shutil
import socket
import struct
import tempfile
import threading
import time
import unittest

import gateway_host

try:
    from pymodbus.client import ModbusTcpClient
    from pysolarmanv5 import PySolarmanV5
except ImportError:
    ModbusTcpClient = None


def modbus(transaction=1, unit=1, function=3, start=0x1000, count=5):
    return struct.pack(">HHHBBHH", transaction, 0, 6, unit, function, start, count)


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = crc >> 1 ^ (0xA001 if crc & 1 else 0)
    return struct.pack("<H", crc)


def solarman(rtu, sequence=0x1234, serial=0):
    rtu += crc16(rtu)
    body = struct.pack("<HBBHI", 15 + len(rtu), 0x10, 0x45, sequence, serial) + b"\x02" + bytes(14) + rtu
    return b"\xA5" + body + bytes([sum(body) & 0xFF, 0x15])


def solarman_client(port):
    class Client(PySolarmanV5):
        """The library expects an answer only after sending, and throws away one that is faster. Ours to a write is."""
        def _send_receive_v5_frame(self, frame):
            self._data_wanted.set()
            return super()._send_receive_v5_frame(frame)
    return Client("127.0.0.1", 0x80000001, port=port, mb_slave_id=1, socket_timeout=6)


@unittest.skipUnless(gateway_host.COMPILER and ModbusTcpClient, "needs a C++ compiler, pymodbus and pysolarmanv5")
class NetworkServerTest(unittest.TestCase):
    sanitizer = "address,undefined"

    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.mkdtemp()
        cls.addClassCleanup(shutil.rmtree, cls.folder)
        cls.program = gateway_host.build(cls.folder, cls.sanitizer)

    def setUp(self):
        self.host = gateway_host.Host(self.program)
        self.addCleanup(self.stop_and_check)

    def stop_and_check(self):
        """After every test: only reads reached the inverter, for unit 1, and no sanitizer complained."""
        codes, other_units = self.host.stop()
        self.assertLessEqual(codes, {3, 4})
        self.assertEqual(other_units, [])

    def connect(self, port=None):
        s = socket.create_connection(("127.0.0.1", port or self.host.modbus), timeout=30)     # a busy computer is slow
        self.addCleanup(s.close)
        return s

    def receive(self, s, length):
        data = b""
        while len(data) < length:
            part = s.recv(length - len(data))
            self.assertTrue(part, f"closed after {len(data)} of {length} bytes")
            data += part
        return data

    def check_answer(self, data, transaction=1, unit=1, start=0x1000, count=5):
        self.assertEqual(data, struct.pack(">HHHBBB", transaction, 0, 3 + 2 * count, unit, 3, 2 * count)
                         + struct.pack(f">{count}H", *range(start, start + count)))

    def assert_closed(self, s):
        try:
            self.assertEqual(s.recv(300), b"")
        except ConnectionResetError:
            pass

    def assert_serving(self):
        s = self.connect()
        s.sendall(modbus())
        self.check_answer(self.receive(s, 19))
        s.close()

    def test_pymodbus(self):
        client = ModbusTcpClient("127.0.0.1", port=self.host.modbus, timeout=6)
        self.addCleanup(client.close)
        self.assertTrue(client.connect())
        for count in (1, 60, 125):
            self.assertEqual(client.read_holding_registers(0x1000, count=count, device_id=1).registers, list(range(0x1000, 0x1000 + count)))
        for answer in (client.write_register(0x1000, 1, device_id=1), client.write_registers(0x1187, [0] * 6, device_id=1)):
            self.assertEqual(answer.exception_code, 1)

    def test_pysolarmanv5(self):
        client = solarman_client(self.host.solarman)
        self.addCleanup(client.disconnect)
        self.assertEqual(client.read_holding_registers(0x1000, 125), list(range(0x1000, 0x107D)))
        with self.assertRaisesRegex(Exception, "(?i)function"):
            client.write_holding_register(0x1000, 1)
        self.assertEqual(client.read_holding_registers(0x1000, 1), [0x1000])

    def test_solarman_answer_bytes(self):
        s = self.connect(self.host.solarman)
        s.sendall(solarman(bytes([1, 3, 0x10, 0, 0, 1])))
        answer = self.receive(s, 11 + 14 + 7 + 2)
        self.assertEqual(answer[:11], struct.pack("<BHBBHI", 0xA5, 21, 0x10, 0x15, 0x1234, 0x80000001))
        rtu = bytes([1, 3, 2, 0x10, 0])
        self.assertEqual(answer[11:25] + answer[25:32], b"\x02\x01" + bytes(12) + rtu + crc16(rtu))
        self.assertEqual(answer[32:], bytes([sum(answer[1:32]) & 0xFF, 0x15]))

    def test_largest_writes_are_refused_not_dropped(self):
        write = bytes([1, 16]) + struct.pack(">HHB", 0x1000, 123, 246) + bytes(246)
        s = self.connect(self.host.solarman)
        s.sendall(solarman(write, serial=0x90000000))
        self.assertEqual(self.receive(s, 32)[25:28], bytes([1, 0x90, 1]))
        s = self.connect()
        s.sendall(struct.pack(">HHH", 7, 0, len(write)) + write)
        self.assertEqual(self.receive(s, 9), struct.pack(">HHHBBB", 7, 0, 3, 1, 0x90, 1))

    def test_both_protocols_on_both_ports(self):
        for port in (self.host.modbus, self.host.solarman):
            s = self.connect(port)
            s.sendall(modbus(transaction=0xA510))
            self.check_answer(self.receive(s, 19), transaction=0xA510)
            s.sendall(solarman(bytes([1, 3, 0x10, 0, 0, 1])))
            self.assertEqual(self.receive(s, 34)[0], 0xA5)

    def test_units_0_and_255_mean_the_inverter(self):
        s = self.connect()
        for unit in (0, 255, 1):
            s.sendall(modbus(unit=unit))
            self.check_answer(self.receive(s, 19), unit=unit)

    def test_split_and_joined_requests(self):
        s = self.connect()
        for byte in modbus(transaction=9):
            s.sendall(bytes([byte]))
            time.sleep(0.02)
        self.check_answer(self.receive(s, 19), transaction=9)
        s.sendall(b"".join(modbus(transaction=t, start=0x1000 + t) for t in range(20)))
        for t in range(20):
            self.check_answer(self.receive(s, 19), transaction=t, start=0x1000 + t)

    def test_garbage(self):
        chance = random.Random(1)
        for _ in range(300):
            s = socket.create_connection(("127.0.0.1", chance.choice((self.host.modbus, self.host.solarman))), timeout=6)
            head = chance.choice((b"", b"\xA5\xFF\xFF\x10\x45", b"\0\1\0\0\xFF\xFF", b"\0\1\0\0\0\6\1\3", b"\xA5\x17\0\x10\x45"))
            try:
                s.sendall(head + chance.randbytes(chance.randrange(700)))
            except OSError:
                pass
            s.close()
        self.assert_serving()

    def test_web_pages_cannot_talk_to_it(self):
        """A page can post to any port. What it can send starts with an HTTP request line, and that is the end of it."""
        # Unit 7, which nobody else asks for: stop_and_check() fails when the inverter saw it
        read, write = modbus(unit=7), struct.pack(">HHHBBHHB", 1, 0, 19, 7, 16, 0x1187, 6, 12) + bytes(12)
        rtu = solarman(bytes([7, 3, 0x10, 0, 0, 1]))
        head = "{} / HTTP/1.1\r\nHost: 192.168.1.2:502\r\nOrigin: http://evil.example\r\nContent-Length: {}\r\n\r\n"
        for port in (self.host.modbus, self.host.solarman):
            for method in ("POST", "GET", "PUT", "OPTIONS"):
                for body in (read, write, rtu, bytes(300) + read, read * 20):
                    request = head.format(method, len(body)).encode() + body
                    for first in (len(request), 1, 3, 4, 20, len(request) - len(body)):
                        s = self.connect(port)
                        try:
                            s.sendall(request[:first])
                            if first < len(request):
                                time.sleep(0.002)
                                s.sendall(request[first:])
                        except OSError:
                            pass    # closed already
                        self.assert_closed(s)
                        s.close()
        self.assert_serving()
        other = gateway_host.Host(self.program)     # without the HTTP lines the same bytes do arrive
        with socket.create_connection(("127.0.0.1", other.modbus), timeout=6) as s:
            s.sendall(read)
            s.recv(300)
        self.assertTrue(other.stop()[1])

    def test_three_busy_clients(self):
        wrong = []

        def work(number):
            s = self.connect()
            for i in range(100):
                start = 0x1000 + (number * 31 + i) % 100
                s.sendall(modbus(transaction=i, start=start))
                if self.receive(s, 19)[9:] != struct.pack(">5H", *range(start, start + 5)):
                    wrong.append((number, i))
        threads = [threading.Thread(target=work, args=(n,)) for n in range(3)]
        [t.start() for t in threads]
        [t.join() for t in threads]
        self.assertEqual(wrong, [])

    def test_a_fourth_client_replaces_the_longest_idle(self):
        clients = [self.connect() for _ in range(3)]
        for s in clients[1:] + clients[:1] + clients[2:]:     # number 1 is idle longest
            s.sendall(modbus())
            self.check_answer(self.receive(s, 19))
        fourth = self.connect()
        for s in (fourth, clients[0], clients[2]):
            s.sendall(modbus())
            self.check_answer(self.receive(s, 19))
        self.assert_closed(clients[1])

    def test_idle_clients_are_dropped(self):
        quiet, slow = self.connect(), self.connect()
        for _ in range(5):                                      # the host's limit is 2 s
            slow.sendall(modbus())
            self.check_answer(self.receive(slow, 19))
            time.sleep(0.7)
        self.assert_closed(quiet)

    def test_a_client_that_never_reads(self):
        s = self.connect()
        s.setblocking(False)
        try:
            for _ in range(200):
                s.send(modbus(count=125) * 20)
        except BlockingIOError:
            pass
        self.assert_serving()

    def test_silent_inverter(self):
        self.host.tell("inverter-off")
        s = self.connect()
        s.sendall(modbus())
        self.assertEqual(self.receive(s, 9)[7:], b"\x83\x0B")
        s = self.connect(self.host.solarman)
        s.sendall(solarman(bytes([1, 3, 0x10, 0, 0, 1])))
        self.assertEqual(self.receive(s, 32)[25:28], b"\x01\x83\x0B")
        self.host.tell("inverter-on")
        self.assert_serving()

    def test_network_and_switch(self):
        for what in ("network", "server"):
            s = self.connect()
            self.host.tell(what + "-off")
            self.assert_closed(s)
            with self.assertRaises(OSError):
                socket.create_connection(("127.0.0.1", self.host.modbus), timeout=2)
            self.host.tell(what + "-on")
            time.sleep(0.8)
            self.assert_serving()


class NetworkServerThreadsTest(NetworkServerTest):
    """The same again, looking for unprotected sharing between threads."""
    sanitizer = "thread"


if __name__ == "__main__":
    unittest.main()
