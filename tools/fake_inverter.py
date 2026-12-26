#!/usr/bin/env python3
"""Simulated Sofar G3 inverter for the logger's own USB plug.

Answers Modbus RTU reads (functions 3 and 4) and refuses everything else with
exception 1. With --listen-only it logs frames without ever replying. Runtime
log goes to logs/fake_inverter.log.
"""
import argparse, collections, sys, time
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lsw3 import Port, crc16, logger_port


def text(start, value):
    raw = value.encode().ljust((len(value) + 1) // 2 * 2, b"\0")
    return {start + i // 2: int.from_bytes(raw[i:i + 2], "big") for i in range(0, len(raw), 2)}


# Invented values; addresses from ha-solarman sofar_g3hyd.yaml. Everything else reads as 0.
REGISTERS = {
    0x0404: 2, 0x0418: 25, 0x041A: 35,
    **text(0x0445, "SP1TESTFAKE001"), **text(0x044D, "V001"),
    0x0484: 5000, 0x0485: 150, 0x048D: 2300, 0x0498: 2310, 0x04A3: 2290,
    0x0584: 4000, 0x0585: 250, 0x0586: 100,
    0x0604: 5120, 0x0605: 200, 0x0606: 100, 0x0607: 22, 0x0608: 55, 0x0609: 99, 0x060A: 12,
    0x0685: 1234, 0x0687: 56789,
}


def answer(frame):
    unit, function = frame[0], frame[1]
    start, count = int.from_bytes(frame[2:4], "big"), int.from_bytes(frame[4:6], "big")
    if function in (3, 4) and len(frame) == 8 and 1 <= count <= 125:
        values = b"".join(REGISTERS.get(start + i, 0).to_bytes(2, "big") for i in range(count))
        return bytes([unit, function, len(values)]) + values, f"read {start:#06x} +{count}"
    return bytes([unit, function | 0x80, 1]), f"REFUSED function {function:#04x}: {frame.hex(' ')}"


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port", nargs="?", help="serial port (default: auto-detect)")
    ap.add_argument("--seconds", type=float, default=float("inf"), help="capture duration")
    ap.add_argument("--listen-only", action="store_true", help="log frames, never reply")
    args = ap.parse_args()
    path = logger_port(args.port)
    log = Path(__file__).resolve().parent.parent / "logs" / "fake_inverter.log"
    log.parent.mkdir(exist_ok=True)
    port, seen, start, last = Port(path), collections.Counter(), time.time(), time.time()
    port.baud(9600)
    port.flush()
    with log.open("a", buffering=1) as out:
        def say(line):
            line = time.strftime("%T ") + line
            print(line, flush=True)
            out.write(line + "\n")
        say(f"simulated inverter on {path}, 9600 baud")
        while time.time() - start < args.seconds:
            before = len(port.buf)
            port.fill(0.01)
            if len(port.buf) != before:
                last = time.time()
            if not port.buf or time.time() - last < 0.02:
                continue
            frame, port.buf = port.buf, b""
            if len(frame) < 8 or crc16(frame[:-2]) != frame[-2:]:
                say(f"not Modbus RTU: {frame[:64].hex(' ')}  {frame[:64]!r}")
                continue
            if frame[0] != 1:
                say(f"ignored unit {frame[0]}: {frame.hex(' ')}")
                continue
            if args.listen_only:
                say(f"listen: {frame.hex(' ')}")
                continue
            reply, what = answer(frame)
            port.write(reply + crc16(reply))
            seen[what] += 1
            say(f"{what}  (x{seen[what]})")
        say("summary: " + "; ".join(f"{k} x{v}" for k, v in sorted(seen.items())))


if __name__ == "__main__":
    main()
