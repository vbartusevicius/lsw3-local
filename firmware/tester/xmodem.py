"""A PC on the logger's USB plug that sends an app by XMODEM with 1 KB packets. Standard library only."""
import binascii
import threading

from bootloader import PowerCut

START, ACK, NAK, END = 0x43, 0x06, 0x15, 0x04
BLOCK = 1024


class Sender:
    def __init__(self, app, unplug_after=None, damaged=()):
        """unplug_after: lose power after that many accepted packets. damaged: packets that arrive broken the first time."""
        padded = app + b"\x1a" * (-len(app) % BLOCK)
        self.blocks = [padded[i:i + BLOCK] for i in range(0, len(padded), BLOCK)]
        self.unplug_after, self.damaged = unplug_after, set(damaged)
        self.pending, self.accepted, self.refused, self.started, self.done = bytearray(), 0, 0, False, False

    def received(self, byte):
        if self.done:
            return
        if byte == START and not self.started:
            self.started = True
            self._send()
        elif byte == NAK and self.started:
            self.refused += 1
            self._send()
        elif byte == ACK and self.started:
            if self.accepted == len(self.blocks):
                self.done = True
                return
            self.accepted += 1
            if self.accepted == self.unplug_after:
                raise PowerCut()
            self._send()

    def _send(self):
        if self.accepted == len(self.blocks):
            self.pending.append(END)
            return
        number, body = self.accepted + 1 & 0xFF, bytearray(self.blocks[self.accepted])
        check = binascii.crc_hqx(bytes(body), 0).to_bytes(2, "big")
        if self.accepted in self.damaged:
            self.damaged.remove(self.accepted)
            body[7] ^= 1
        self.pending += bytes([2, number, number ^ 0xFF]) + body + check


class Silent:
    """Nobody answers. Loses power after the bootloader has asked a few times."""
    def __init__(self, asked=3):
        self.pending, self.left = bytearray(), asked

    def received(self, byte):
        if byte == START:
            self.left -= 1
            if not self.left:
                raise PowerCut()


class Noise:
    """Answers the first question with one byte that means nothing."""
    def __init__(self, byte):
        self.pending, self.byte, self.sent = bytearray(), byte, False

    def received(self, byte):
        if byte == START and not self.sent:
            self.sent = True
            self.pending.append(self.byte)


class Program:
    """Runs the owner's program, tools/rescue_usb.py, as if its serial port led to the bootloader.

    One of the two runs at a time. Time passes while the bootloader looks for a byte that is not there, so the program's limits are
    as long, compared with the bootloader's, as on a real logger.
    """
    LOOKS = 1_000_000 / 1.325   # in a second: it looks a million times between two questions, which takes a logger 1.325 s (measured)

    def __init__(self, work, change=lambda data: data):
        """work: called with this as the port. change: what the cable does to the data."""
        self.pending, self.buf, self.output = self, b"", bytearray()
        self.change, self.input, self.looks = change, bytearray(), 0
        self.turn, self.waiting_until, self.done, self.error = threading.Condition(), None, False, None
        self.thread = threading.Thread(target=self._run, args=(work,), daemon=True)
        self.thread.start()

    def _run(self, work):
        try:
            work(self)
        except BaseException as error:
            self.error = error
        with self.turn:
            self.done = True
            self.turn.notify_all()

    # The program's side
    def clock(self):
        return self.looks / self.LOOKS

    def write(self, data):
        with self.turn:
            self.input += self.change(data)

    def fill(self, timeout):
        with self.turn:
            self.waiting_until = self.looks + max(1, int(timeout * self.LOOKS))
            self.turn.notify_all()
            self.turn.wait_for(lambda: self.waiting_until is None)
            self.buf += bytes(self.output)
            self.output.clear()

    # The bootloader's side
    def received(self, byte):
        with self.turn:
            self.output.append(byte)

    def __bool__(self):
        if not self.input and not self.output and self.waiting_until and self.looks + 1 < self.waiting_until:
            self.looks += 1     # the usual case, without the slow lock: the program is waiting
            return False
        with self.turn:
            self.turn.wait_for(lambda: self.done or self.waiting_until is not None)
            if not self.input and not self.done:
                self.looks += 1
                if self.output or self.looks >= self.waiting_until:
                    self.waiting_until = None
                    self.turn.notify_all()
                    self.turn.wait_for(lambda: self.done or self.waiting_until is not None)
            return bool(self.input)

    def pop(self, index):
        with self.turn:
            return self.input.pop(index)
