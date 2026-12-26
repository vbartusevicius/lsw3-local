#!/usr/bin/env python3
"""Try to open the bootloader menu through the logger's own USB plug, then start the normal firmware.

Only ever sends a space (opens the menu) and G (runs the app). It cannot program
or erase flash.
"""
import argparse, glob, sys, time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lsw3 import Port, logger_port

ALLOWED = {b" ", b"G"}


def send(port, data):
    if data not in ALLOWED:
        raise ValueError(f"refusing to send {data!r}; only {ALLOWED} are allowed")
    port.write(data)


def find_menu(connect, say, limit):
    """Send spaces until the menu shows up. Survives the USB port disappearing."""
    end, port, seen = time.time() + limit, None, b""
    while time.time() < end:
        try:
            if port is None:
                port = connect()
                if port is None:
                    time.sleep(0.02)
                    continue
                port.baud(230400)
                seen = b""
                say("port open, sending spaces")
            send(port, b" ")
            port.fill(0.004)
            if port.buf:
                seen, port.buf = (seen + port.buf)[-4000:], b""
                if b"Bootloader" in seen or b"Run applications" in seen:
                    return port, seen
        except OSError as error:
            say(f"port lost ({error})")
            port = None
            time.sleep(0.05)
    return None, seen


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--seconds", type=float, default=900, help="seconds to wait for the menu")
    args = ap.parse_args()
    log = Path(__file__).resolve().parent.parent / "logs" / "usb_menu_test.log"
    log.parent.mkdir(exist_ok=True)

    def say(line):
        line = time.strftime("%T ") + line
        print(line, flush=True)
        with log.open("a", buffering=1) as out:
            out.write(line + "\n")

    def connect():
        try:
            return Port(logger_port())
        except (OSError, SystemExit):
            return None

    port, seen = find_menu(connect, say, args.seconds)
    if port is None:
        say(f"RESULT: menu not seen; last bytes {seen[-80:]!r}")
        return 1
    quiet = time.time() + 1
    while time.time() < quiet:
        port.fill(0.1)
    seen += port.buf
    port.buf = b""
    say(f"MENU OPEN: {seen[-1200:]!r}")
    send(port, b"G")
    say("sent G")
    end = time.time() + 1
    while time.time() < end:
        port.fill(0.1)
    say(f"after G: {port.buf[:400]!r}")
    port.baud(9600)
    port.flush()
    end = time.time() + 200
    while time.time() < end:
        port.fill(1)
        if bytes.fromhex("010304000032c52f") in port.buf:
            say("RESULT: menu works over USB and the normal firmware is running again")
            return 0
    say(f"RESULT: menu works over USB; no inverter request seen within 200 s: {port.buf[:80]!r}")
    return 2


if __name__ == "__main__":
    sys.exit(main())
