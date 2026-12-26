#!/usr/bin/env python3
"""Disassemble Thumb code from an unpacked LSW-3 firmware image.

Usage:
  disasm.py FILE --base ADDR range START END
  disasm.py FILE --base ADDR callers ADDR
  disasm.py FILE --base ADDR xref TEXT-or-ADDR

FILE is the unpacked binary (e.g. from unpack_firmware.py). ADDR is the load
address of the file (0x1800C000 for the app, 0x18000000 for a bootloader slice).
range disassembles Thumb instructions from START to END, resolving [pc, #imm]
literal loads and showing strings. callers lists BL target sites for ADDR.
xref finds a string (by text) or an address, then reports 4-byte pointer
references to it (with and without the Thumb bit).
"""
import argparse, re, struct, sys
from pathlib import Path

from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_MCLASS


def load(path, base):
    data = Path(path).read_bytes()
    return data, base


def bl_target(data, base, off):
    if off + 4 > len(data):
        return None
    h1, h2 = struct.unpack("<HH", data[off:off + 4])
    if h1 & 0xF800 != 0xF000 or h2 & 0xD000 not in (0xD000, 0x9000):
        return None
    s = (h1 >> 10) & 1
    j1 = (h2 >> 13) & 1
    j2 = (h2 >> 11) & 1
    im = (s << 24) | ((1 ^ (j1 ^ s)) << 23) | ((1 ^ (j2 ^ s)) << 22) | \
        ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
    return base + off + 4 + (im - (1 << 25) if s else im)


def string_at(data, base, addr):
    if base <= addr < base + len(data):
        m = re.match(rb'[\t\r\n\x20-\x7e]{4,}\0', data[addr - base:addr - base + 120])
        if m:
            return repr(m[0][:90].decode())
    return ''


def literal_value(data, base, insn):
    m = re.search(r'\[pc, #(0x[0-9a-f]+|\d+)\]', insn.op_str)
    if not m:
        return None
    off = ((insn.address + 4) & ~3) + int(m.group(1), 0) - base
    if 0 <= off < len(data) - 4:
        return struct.unpack("<I", data[off:off + 4])[0]
    return None


def cmd_range(data, base, start, end):
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB | CS_MODE_MCLASS)
    lo = start - base
    hi = end - base
    while lo < hi:
        chunk = data[lo:lo + 4]
        if not chunk:
            break
        insn = next(md.disasm(chunk, base + lo), None)
        if not insn:
            print(f"{base + lo:#x} data")
            lo += 2
            continue
        annotation = ''
        if insn.mnemonic.startswith("ldr"):
            v = literal_value(data, base, insn)
            if v is not None:
                s = string_at(data, base, v)
                annotation = f"; ={v:#x} {s}" if s else f"; ={v:#x}"
        print(f"{insn.address:#x} {insn.mnemonic} {insn.op_str} {annotation}".rstrip())
        lo += insn.size


def cmd_callers(data, base, target):
    results = [hex(base + o) for o in range(0, len(data) - 4, 2)
               if bl_target(data, base, o) == target]
    for r in results:
        print(r)


def cmd_xref(data, base, target):
    if target is None:
        return
    seen = set()
    for pat_name, pat in [(f"{target:#x}", struct.pack("<I", target)),
                          (f"{target | 1:#x}", struct.pack("<I", target | 1)),
                          (f"{target & ~1:#x}", struct.pack("<I", target & ~1))]:
        for m in re.finditer(re.escape(pat), data):
            key = (base + m.start(), pat_name)
            if key in seen:
                continue
            seen.add(key)
            print(f"{base + m.start():#x} -> {pat_name}")


def find_string(data, base, text):
    encoded = text.encode()
    for m in re.finditer(re.escape(encoded), data):
        addr = base + m.start()
        print(f"string {text!r} at {addr:#x}")
        cmd_xref(data, base, addr)


def parse_addr(s):
    return int(s, 0)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("file")
    ap.add_argument("--base", type=parse_addr, required=True, help="load address")
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("range")
    r.add_argument("start", type=parse_addr)
    r.add_argument("end", type=parse_addr)
    c = sub.add_parser("callers")
    c.add_argument("addr", type=parse_addr)
    x = sub.add_parser("xref")
    x.add_argument("target", help="string text or address")
    args = ap.parse_args()
    data, base = load(args.file, args.base)

    if args.cmd == "range":
        cmd_range(data, base, args.start, args.end)
    elif args.cmd == "callers":
        cmd_callers(data, base, args.addr)
    elif args.cmd == "xref":
        try:
            addr = parse_addr(args.target)
        except ValueError:
            find_string(data, base, args.target)
        else:
            cmd_xref(data, base, addr)


if __name__ == "__main__":
    main()
