#!/usr/bin/env python3
"""Unpack an HF-LPBX300 upgrade image to its LZMA-decompressed binary.

Usage: unpack_firmware.py IN OUT

The 16-byte magic is b"HF-LPBX300 Image". Header words at offset 16..36:
  compressed length, checksum, type, uncompressed length, checksum.
The 256-byte header is followed by the LZMA-alone payload. Both lengths are
verified; the checksums are printed but NOT verified (their algorithm is
unknown). Writes the decompressed binary to OUT.
"""
import lzma, struct, sys
from pathlib import Path

MAGIC = b"HF-LPBX300 Image"


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: unpack_firmware.py IN OUT")
    data = Path(sys.argv[1]).read_bytes()
    out = Path(sys.argv[2])
    if data[:16] != MAGIC:
        sys.exit(f"bad magic: {data[:16]!r}")
    comp_len, checksum, img_type, uncomp_len, checksum2 = struct.unpack("<5I", data[16:36])
    payload = data[256:]
    print(f"magic: {MAGIC.decode()}")
    print(f"compressed length: {comp_len} ({comp_len:#x})")
    print(f"checksum1: {checksum:#x} (not verified)")
    print(f"type: {img_type}")
    print(f"uncompressed length: {uncomp_len} ({uncomp_len:#x})")
    print(f"checksum2: {checksum2:#x} (not verified)")
    print(f"header bytes 36..256 all zero: {not any(data[36:256])}")
    if len(payload) != comp_len:
        sys.exit(f"payload length {len(payload)} != header compressed length {comp_len}")
    decompressed = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(payload)
    if len(decompressed) != uncomp_len:
        sys.exit(f"decompressed length {len(decompressed)} != header uncompressed length {uncomp_len}")
    out.write_bytes(decompressed)
    print(f"wrote {len(decompressed)} bytes to {out}")


if __name__ == "__main__":
    main()
