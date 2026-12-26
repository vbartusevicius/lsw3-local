#!/usr/bin/env python3
"""Record what the firmware prints on the 3-pin serial header. Never sends anything."""
import argparse, sys, time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lsw3 import FAST, Port


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port", help="USB-UART adapter on the 3-pin header")
    ap.add_argument("--baud", type=int, default=FAST)
    ap.add_argument("--seconds", type=float, default=float("inf"))
    args = ap.parse_args()
    path = Path(__file__).resolve().parent.parent / "logs" / time.strftime("serial-%Y%m%d-%H%M%S.log")
    path.parent.mkdir(exist_ok=True)
    print(f"recording to {path}", flush=True)
    end, port, line = time.time() + args.seconds, None, b""
    with path.open("ab", buffering=0) as out:
        while time.time() < end:
            try:
                if port is None:
                    port = Port(args.port)
                    port.baud(args.baud)
                port.fill(0.2)
                line, port.buf = line + port.buf, b""
            except OSError:
                port = None
                time.sleep(0.2)
            *lines, line = line.split(b"\n")
            for text in lines:
                out.write(time.strftime("%T ").encode() + text.rstrip(b"\r") + b"\n")


if __name__ == "__main__":
    main()
