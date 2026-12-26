#!/usr/bin/env python3
"""Read-only RDA5981 flash backup for the LSW-3 (macOS, standard library only).

Loads the RAM stub via lsw3.load_stub(); the stub also knows write and erase
commands, but lsw3.command() refuses anything outside READ_ONLY, so this script
can only read. Each of the two reads is checked against the chip's own CRC32
before it is saved, then the two are compared.
"""
import argparse, binascii, hashlib, os, struct, sys, termios, time, zlib
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from lsw3 import (BAUD, BLOCK, CHIP_INFO, CRC32, FAST, FLASH_ID, Port, RDA5981_ID,
                  READ, command, load_stub, start_stub)


def read_block(port, addr, size):
    command(port, READ, struct.pack("<II", addr, size))
    data, block, errors = bytearray(), 1, 0
    port.write(b"C")
    while True:
        try:
            kind = port.read(1, 3)
            if kind == b"\x04":
                port.write(b"\x06")
                break
            if kind not in (b"\x01", b"\x02"):
                raise IOError(f"unexpected byte {kind!r}")
            n = 1024 if kind == b"\x02" else 128
            packet = port.read(n + 4, 3)
            seq, payload = packet[0], packet[2:-2]
            if seq ^ packet[1] != 0xFF or binascii.crc_hqx(payload, 0) != int.from_bytes(packet[-2:], "big"):
                raise IOError("damaged packet")
        except (IOError, TimeoutError):
            errors += 1
            if errors > 20:
                raise
            time.sleep(0.05)
            port.flush()
            port.write(b"\x15" if data else b"C")
            continue
        if seq == block & 0xFF:
            data += payload
            block += 1
        elif seq != (block - 1) & 0xFF:
            raise IOError(f"packet {seq} out of order, expected {block & 0xFF}")
        port.write(b"\x06")
    if len(data) != size:
        raise IOError(f"got {len(data)} bytes, expected {size}")
    time.sleep(0.02)
    if chip_crc(port, addr, size) != zlib.crc32(data):
        raise IOError("block does not match the chip's CRC32")
    return bytes(data), errors


def chip_crc(port, addr, size):
    return struct.unpack("<I", command(port, CRC32, struct.pack("<II", addr, size), 30))[0]


def cancel_transfer(port):
    port.write(b"\x18" * 5)
    time.sleep(0.5)
    port.flush()


def read_flash(port, size):
    data, retries = b"", 0
    while len(data) < size:
        for attempt in range(5):
            try:
                block, errors = read_block(port, len(data), BLOCK)
                break
            except (IOError, TimeoutError) as e:
                print(f"  retrying block {len(data):#x}: {e}", flush=True)
                retries += 1
                cancel_transfer(port)
        else:
            raise IOError(f"block {len(data):#x} failed 5 times")
        data += block
        retries += errors
        if len(data) % 0x40000 == 0:
            print(f"  {len(data) // 1024} / {size // 1024} KB", flush=True)
    crc = chip_crc(port, 0, size)
    if crc != zlib.crc32(data):
        raise IOError("full read does not match the chip's CRC32")
    print(f"  matches the chip's CRC32 {crc:08x}, {retries} retries", flush=True)
    return data


def attach(port):
    for rate in (FAST, 460800, 115200):
        port.baud(rate)
        for _ in range(3):
            cancel_transfer(port)
            try:
                command(port, FLASH_ID, timeout=0.5)
                print(f"Helper is still running at {rate} baud", flush=True)
                return True
            except (IOError, TimeoutError):
                pass
    return False


def save(data, index):
    out = Path(__file__).resolve().parent.parent / "backups" / time.strftime(
        f"lsw3-flash-%Y%m%d-%H%M%S-read{index}.bin")
    out.parent.mkdir(mode=0o700, exist_ok=True)
    with os.fdopen(os.open(out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o400), "wb") as f:
        f.write(data)
    print(f"  saved {out}", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port", help="USB-UART adapter on the 3-pin header, not the logger's own USB plug")
    ap.add_argument("--wait", type=int, default=900, help="seconds to wait for power-on")
    ap.add_argument("--baud", type=int, default=460800, help="read baud rate")
    args = ap.parse_args()
    port = Port(args.port)
    if not attach(port):
        start_stub(port, load_stub(), args.wait)
    flash_id = command(port, FLASH_ID)
    if struct.unpack("<I", command(port, CHIP_INFO)[:4])[0] != RDA5981_ID:
        raise IOError("helper does not report an RDA5981")
    capacity = flash_id[2] - 0x20 if 0x31 < flash_id[2] < 0x3C else flash_id[2]
    if not 0x14 <= capacity <= 0x17:
        raise IOError(f"unexpected flash ID {flash_id.hex()}")
    size = 1 << capacity
    print(f"Flash ID {flash_id.hex()}, {size // 1024} KB", flush=True)
    command(port, BAUD, struct.pack("<I", args.baud), new_baud=args.baud)
    dumps = []
    for i in (1, 2):
        print(f"Read {i} of 2", flush=True)
        dumps.append(read_flash(port, size))
        save(dumps[-1], i)
    if dumps[0] != dumps[1]:
        raise IOError("the two reads differ")
    print(f"BACKUP OK: both reads match\nSHA-256 {hashlib.sha256(dumps[0]).hexdigest()}")


if __name__ == "__main__":
    try:
        main()
    except (IOError, TimeoutError) as e:
        sys.exit(f"FAILED: {e}")
