#!/usr/bin/env python3
"""Watchdog test: load the stub and poll FLASH_ID until the watchdog resets the chip.

Three cycles. The first waits up to 900 s for power-on; later cycles wait 30 s.
Each cycle pings every 0.3 s with a 0.25 s timeout; two consecutive misses mean
the helper was lost. A cycle that survives 900 s ends the test.
"""
import argparse, sys, time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lsw3 import FLASH_ID, Port, command, load_stub, start_stub


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port", help="USB-UART adapter on the 3-pin header, not the logger's own USB plug")
    args = ap.parse_args()
    port = Port(args.port)
    stub = load_stub()
    say = lambda *a: print(time.strftime("%T"), *a, flush=True)
    for cycle in range(1, 4):
        while True:
            try:
                start_stub(port, stub, 900 if cycle == 1 else 30)
                command(port, FLASH_ID, timeout=1)
                break
            except (IOError, TimeoutError) as e:
                say("start failed:", e)
                if cycle > 1:
                    sys.exit()
        t0 = time.time()
        say("cycle", cycle, "helper running")
        miss, nxt = 0, 60
        while miss < 2 and time.time() - t0 < 900:
            try:
                command(port, FLASH_ID, timeout=0.25)
                miss = 0
            except (IOError, TimeoutError):
                miss += 1
                continue
            if time.time() - t0 > nxt:
                say("alive", nxt, "s")
                nxt += 60
            time.sleep(0.3)
        say("helper lost after %.1f s" % (time.time() - t0) if miss > 1 else "survived 900 s")
        if miss < 2:
            break


if __name__ == "__main__":
    main()
