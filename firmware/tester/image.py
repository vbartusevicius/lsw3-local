"""The HF-LPBX300 web-update format: pack and check. Standard library only."""
import lzma, struct, zlib
from collections import namedtuple

MAGIC = b"HF-LPBX300 Image"
APP_BASE = 0x1800C000
APP_MAX = 0xC8000
STAGE_BASE = 0x18100000
STAGE_MAX = 0x7F000  # the bootloader takes 0x80000, but our firmware keeps its rescue record in the last sector
DICT = 0x1000
IRAM, DRAM = (0x00100000, 0x00120000), (0x00180000, 0x00198000)

Image = namedtuple("Image", "app packed_size")


class BadImage(ValueError):
    pass


def crc(data):
    """CRC-32 polynomial, start value 0, no final inversion."""
    return zlib.crc32(data, 0xFFFFFFFF) ^ 0xFFFFFFFF


def check_app(app):
    """The vector table must belong to an app linked for this logger."""
    if not 0x1000 < len(app) <= APP_MAX:
        raise BadImage(f"app is {len(app)} bytes, allowed 4097 to {APP_MAX}")
    stack, reset = struct.unpack("<II", app[:8])
    if not any(low < stack <= high and stack % 8 == 0 for low, high in (IRAM, DRAM)):
        raise BadImage(f"stack pointer {stack:#x} is not in RAM")
    if not reset & 1 or not APP_BASE < reset < APP_BASE + len(app):
        raise BadImage(f"reset address {reset:#x} is outside an app at {APP_BASE:#x}")


def compress(app):
    filters = [{"id": lzma.FILTER_LZMA1, "dict_size": DICT, "lc": 3, "lp": 0, "pb": 2, "preset": 9}]
    body = lzma.compress(app, format=lzma.FORMAT_RAW, filters=filters)
    return struct.pack("<BIQ", (2 * 5 + 0) * 9 + 3, DICT, len(app)) + body


def pack(app):
    check_app(app)
    payload = compress(app)
    tail = struct.pack("<III", 1, len(app), crc(app)).ljust(0x100 - 0x18, b"\0")
    data = MAGIC + struct.pack("<II", len(payload), crc(tail + payload)) + tail + payload
    unpack(data)
    return data


def unpack(data):
    if data[:16] != MAGIC:
        raise BadImage("not an HF-LPBX300 image")
    if len(data) > STAGE_MAX:
        raise BadImage(f"file is {len(data)} bytes, allowed {STAGE_MAX}")
    size, check, kind, app_size, app_check = struct.unpack("<5I", data[16:36])
    if kind != 1 or any(data[36:256]):
        raise BadImage("unexpected type or header options")
    if len(data) != 256 + size:
        raise BadImage(f"payload is {len(data) - 256} bytes, header says {size}")
    if crc(data[24:]) != check:
        raise BadImage("file checksum is wrong")
    prop, dictionary, stated = struct.unpack("<BIQ", data[256:269])
    lc, lp = prop % 9, prop // 9 % 5
    if lc + lp > 4 or dictionary > 0x10000 or stated != app_size:
        raise BadImage("the bootloader cannot unpack these LZMA settings")
    try:
        app = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(data[256:])
    except lzma.LZMAError as error:
        raise BadImage(f"LZMA data is damaged: {error}") from None
    if len(app) != app_size or crc(app) != app_check:
        raise BadImage("unpacked app does not match the header")
    check_app(app)
    return Image(app, size)
