#!/usr/bin/env python3
"""Runs firmware/keepalive/keepalive.bin from RAM and flips GPIO24 once per second.

Never writes flash: the helper is loaded with the ROM bootloader and the RAM
program only touches GPIO24 and UART0.
"""
import argparse, sys, termios, time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lsw3 import FAST, Port, start_stub

KEEPALIVE = Path(__file__).resolve().parent.parent / "firmware" / "keepalive" / "keepalive.bin"


def ask(port, byte):
    port.flush()
    port.write(byte)
    return port.read(1, 0.5)


def answers(port):
    try:
        return ask(port, b"P") == b"P"
    except TimeoutError:
        return False


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port", help="USB-UART adapter on the 3-pin header, not the logger's own USB plug")
    ap.add_argument("--seconds", type=int, default=900, help="test duration")
    args = ap.parse_args()
    port = Port(args.port)
    code = KEEPALIVE.read_bytes()
    port.baud(FAST)
    if not answers(port):
        start_stub(port, code, 900)
        port.baud(FAST)
        time.sleep(0.05)
        if not answers(port):
            sys.exit("FAILED: the RAM program did not answer")
    start, flips, misses, last = time.time(), 0, 0, None
    print(time.strftime("%T"), "RAM program running, flipping GPIO24 every second", flush=True)
    while (elapsed := time.time() - start) < args.seconds:
        try:
            level = ask(port, b"T")
            if level not in (b"0", b"1") or level == last:
                raise IOError(f"unexpected reply {level!r}")
            last, misses = level, 0
        except (IOError, TimeoutError) as e:
            misses += 1
            print(time.strftime("%T"), f"miss {misses} at {elapsed:.0f} s: {e}", flush=True)
            if misses == 3:
                sys.exit(f"RESTARTED or stopped after {elapsed:.0f} s")
        flips += 1
        if flips % 60 == 0:
            print(time.strftime("%T"), f"alive {elapsed:.0f} s", flush=True)
        time.sleep(max(0, start + flips - time.time()))
    print(f"PASSED: ran {args.seconds} s without a restart")


if __name__ == "__main__":
    try:
        main()
    except (OSError, termios.error) as e:
        sys.exit(f"{time.strftime('%T')} ADAPTER DISCONNECTED, result not valid: {e}")
