#!/usr/bin/env python3
"""Send firmware over USB to a closed logger whose bootloader waits for it. On macOS, Linux and Windows.

  rescue_usb.py FILE.bin          send the app of a web-update file
  rescue_usb.py --start-installed end the waiting and start what is installed. Writes no firmware

The bootloader waits after a new version has failed to start several times: see "Rescue over USB" in docs/user-guide.md.
Plug the logger into this computer, not into the inverter.

If the logger keeps its power but this program stops halfway, the bootloader starts the unfinished firmware. So the program
cannot be interrupted while it sends. Unplugging the logger while it sends is safe: it waits again.
"""
import argparse, binascii, queue, signal, sys, threading, time
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "firmware" / "tester")]
import image
import usb_port

BAUD = 230400
QUESTION, ACCEPTED, REFUSED = b"C", b"\x06", b"\x15"
PACKET, END, MEANINGLESS = b"\x02", b"\x04", b"x"
BLOCK = 1024


# Seconds. The logger asks every 1.325 s (measured). From its code: it waits twice as long for the next packet, and a tenth for each byte in it
PACE = 1.2, 1.45
ANSWER = 1.6
HOLD = 155
WATCHDOG = 170, 300         # seconds after its start in which the logger's external watchdog may restart it. Measured: 238


class PortLost(Exception):
    pass


class Sender:
    """`say` must neither fail nor wait: a transfer that stands still ruins the logger.

    XMODEM with 1 KB packets, for a receiver that starts an unfinished app if the next packet does not begin in time.

    A packet with missing bytes is refused in the end. A whole packet must never be sent while the receiver may still wait for the
    rest of another: what is left over would look like the beginning of a third, and end everything. A single PACKET byte is safe at
    any time, and keeps it waiting for up to 136 s.

    It only asks questions before the first packet. One in the middle means that the logger has restarted, and wants everything again.
    """
    def __init__(self, port, say, clock=time.monotonic):
        self.port, self.clock = port, clock
        self.say, self.started = say, clock()
        self.asked, self.asked_since_write = False, 0

    def _io(self, action, *values):
        try:
            return action(*values)
        except OSError as error:
            raise PortLost(str(error)) from None

    def _write(self, data):
        self.asked_since_write = 0
        self._io(self.port.write, data)

    def wait_for_question(self, limit):
        """Three questions at the known pace, with nothing in between. False if they do not come: the limits above would not fit."""
        end, times = self.clock() + limit, []
        while self.clock() < end:
            self.port.buf = b""
            self._io(self.port.fill, 0.1)
            if not self.port.buf:
                continue
            times = [*times[-2:], self.clock()] if self.port.buf == QUESTION else []
            if len(times) == 3 and all(PACE[0] < later - earlier < PACE[1] for earlier, later in zip(times, times[1:])):
                self.port.buf = b""
                return True
        return False

    def _answer(self, limit):
        end = self.clock() + limit
        while True:
            for position, byte in enumerate(self.port.buf):
                answer = bytes([byte])
                if answer in (ACCEPTED, REFUSED):
                    self.port.buf = self.port.buf[position + 1:]
                    return answer
                if answer == QUESTION:
                    self.asked = True
                    self.asked_since_write += 1
            self.port.buf = b""
            if self.asked_since_write > 1:      # after only one, it may still take what was sent
                return QUESTION
            if self.clock() >= end:
                return None
            self._io(self.port.fill, min(0.05, end - self.clock()))

    def _hold(self):
        """Keeps the receiver busy with nothing on the wire, until it is sure to wait for the next packet. True if it took the last."""
        accepted = False
        while True:
            self._write(PACKET)
            while (answer := self._answer(HOLD)) == ACCEPTED:
                accepted = True         # a late answer: the byte sent here comes after it
            if answer:
                return accepted
            self.say("  No answer. Still trying. To give up, unplug the logger.")

    def _avoid_watchdog(self):
        """It must not restart the logger in the middle of a packet, whose rest the bootloader could take for a wrong answer."""
        if WATCHDOG[0] < self.clock() - self.started < WATCHDOG[1]:
            self.say("  The logger is about to restart. Waiting for up to 3 minutes...")
            self._hold()

    def send(self, app):
        """Only after wait_for_question(). Does not return before all of it has arrived."""
        blocks = [app[i:i + BLOCK].ljust(BLOCK, b"\x1a") for i in range(0, len(app), BLOCK)]
        while not self._send_all(blocks):
            self.say("  The logger has restarted. Sending everything again.")
            self.asked, self.started = False, self.clock()

    def _send_all(self, blocks):
        """False if the logger has restarted."""
        done, step, troubles, shown = 0, 0, 0, -1
        while done < len(blocks):
            self._avoid_watchdog()
            if self.asked:
                return False
            index = min(done + step, len(blocks) - 1)
            number, body = (index + 1) & 0xFF, blocks[index]
            self._write(PACKET + bytes([number, number ^ 0xFF]) + body + binascii.crc_hqx(body, 0).to_bytes(2, "big"))
            answer = self._answer(ANSWER)
            # No answer: it was lost, or bytes are missing
            unsure = answer not in (ACCEPTED, REFUSED)
            accepted = answer == ACCEPTED or (answer is None and self._hold())
            if self.asked:
                return False
            if accepted:
                done, step = index + 1, 0
                if done * 20 // len(blocks) != shown:
                    shown = done * 20 // len(blocks)
                    self.say(f"  {shown * 5:3} %")
                continue
            troubles += 1
            if troubles % 20 == 0:
                self.say("  The logger refuses a lot. Still trying. To give up, unplug the logger.")
            # It counts the packets: if it had taken this one, it only takes the next
            step = 1 - step if unsure or step or troubles % 4 == 0 else 0
        self._avoid_watchdog()
        return not self.asked and self._end()

    def _end(self):
        for _ in range(2):
            self._write(END)
            answer = self._answer(ANSWER)
            if answer == ACCEPTED:
                return True
            if self.asked:
                return False
        return self._answer(4) != QUESTION

    def start_installed(self):
        self._write(MEANINGLESS)


class Console:
    """Prints from a thread of its own. A console can stand still for as long as somebody likes: after Ctrl-S, or a click into it on Windows."""
    def __init__(self):
        self.lines = queue.Queue()
        self.thread = threading.Thread(target=self._print, daemon=True)
        self.thread.start()

    def _print(self):
        while (line := self.lines.get()) is not None:
            try:
                print(line, flush=True)
            except (OSError, ValueError):   # its window is closed
                return

    def close(self):
        self.lines.put(None)
        self.thread.join(2)


def wait_for_logger(limit):
    """The port of a logger that is plugged in from now on. Its external watchdog has the most patience then."""
    end, before = time.monotonic() + limit, set(usb_port.find_ports())
    print("Plug the logger into this computer now. If it is plugged in already, unplug it for 5 seconds first.", flush=True)
    while time.monotonic() < end:
        now = set(usb_port.find_ports())
        if now - before:
            return min(now - before)
        before = now
        time.sleep(0.2)
    raise SystemExit("No logger was plugged in. Nothing was sent.")


def open_port(name):
    """The system may need a moment before it lets anybody use a new port."""
    for attempt in range(10):
        try:
            return usb_port.open_port(name, BAUD)
        except OSError as error:
            problem = error
            time.sleep(0.3)
    hint = " Try again with sudo in front." if isinstance(problem, PermissionError) and sys.platform == "linux" else ""
    raise SystemExit(f"{name} cannot be opened: {problem}.{hint} Nothing was sent.")


def connect(limit, say):
    name = wait_for_logger(limit)
    print(f"Found a logger at {name}. Does it wait for firmware?", flush=True)
    sender = Sender(open_port(name), say)
    try:
        if sender.wait_for_question(20):
            return sender
    except PortLost as error:
        raise SystemExit(f"The logger cannot be reached: {error}. Nothing was sent.")
    raise SystemExit("No, it does not ask for any. Nothing was sent.")


def send(sender, app):
    """Nothing but the end of the transfer or a lost port may stop it."""
    names = "SIGINT", "SIGTERM", "SIGHUP", "SIGQUIT", "SIGTSTP", "SIGTTIN", "SIGTTOU", "SIGBREAK"      # not every system has all
    stops = [getattr(signal, name) for name in names if hasattr(signal, name)]
    before = {number: signal.signal(number, signal.SIG_IGN) for number in stops}
    try:
        with usb_port.awake():
            sender.say(f"Yes. Sending {len(app)} bytes. Do not touch anything until it is done.")
            sender.send(app)
    finally:
        for number, handler in before.items():
            signal.signal(number, handler)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file", type=Path, nargs="?", help="OpenRDA5981_LSW3_VERSION.bin, or the original firmware")
    ap.add_argument("--start-installed", action="store_true")
    ap.add_argument("--wait", type=float, default=300, help="seconds to wait for the logger")
    args = ap.parse_args()
    if bool(args.file) == args.start_installed:
        ap.error("give a file, or --start-installed")
    try:
        app = None if args.start_installed else image.unpack(args.file.read_bytes()).app
    except (OSError, image.BadImage) as error:
        raise SystemExit(f"{args.file}: {error}. Nothing was sent.")
    if usb_port.problem():
        raise SystemExit(usb_port.problem())
    if app is None and input("Was firmware being sent to this logger when it stopped? Then what is installed is not complete, and "
                             "starting it means opening the box. Type START if that is not so: ") != "START":
        raise SystemExit("Nothing was sent.")
    console = Console()
    sender = connect(args.wait, console.lines.put)
    try:
        if app is None:
            sender.start_installed()
        else:
            send(sender, app)
    except PortLost as error:
        console.close()
        raise SystemExit(f"The connection to the logger is lost ({error}). If it is still plugged in, UNPLUG IT NOW. Then start this program again.")
    console.close()
    print("Told it to start what is installed." if app is None else
          "Done. The logger starts the new firmware now. Leave it plugged in for 2 minutes.")


if __name__ == "__main__":
    main()
