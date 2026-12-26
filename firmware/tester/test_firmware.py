#!/usr/bin/env python3
"""lsw3-local firmware tester. Never touches a device.

  pack APP OUT              wrap a raw app as a web-update file
  check FILE                check a web-update file (no backup needed)
  install FILE --flash DUMP install it with the logger's own bootloader, in an emulator (use the Dockerfile)

DUMP is a full 2 MB backup of the logger. It is only read, and nothing from it is printed.
"""
import argparse, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import image

KEEP = [("bootloader", 0x0, 0x4000), ("factory data and stock settings", 0x5000, 0xC000), ("above the app", 0xD4000, 0xFF000)]


class Failed(Exception):
    pass


def expect(condition, text):
    if not condition:
        raise Failed(text)
    print(f"  ok    {text}")


def check(data):
    found = image.unpack(data)
    print(f"  ok    valid web-update file: {len(data)} bytes, app {len(found.app)} bytes")
    return found.app


def install(data, dump, cuts):
    import bootloader as b
    from updater import Updater
    app = check(data)
    expect(len(dump) == b.FLASH_SIZE, "backup is 2 MB")
    old = b.app(dump, image.APP_MAX)

    def staged(contents):
        flash = bytearray(dump)
        b.stage(flash, contents)
        b.request_install(flash)
        return flash

    def finished(flash, result):
        return result.jump is not None and b.app(flash, len(app)) == app and b.config(flash)["valid"] \
            and b.config(flash)["ota"] != b.READY

    def kept(flash):
        return all(flash[low:high] == dump[low:high] for _, low, high in KEEP)

    flash = bytearray(dump)
    b.boot(flash)
    expect(flash == dump, "the stock firmware boots in the emulator without flash writes")

    flash = staged(data)
    result = b.boot(flash)
    expect(finished(flash, result), "the bootloader installs the file")
    expect(kept(flash), "bootloader, factory data and settings are unchanged")
    again = bytearray(flash)
    expect(not b.boot(again).operations and again == flash, "the next boot starts the app without flash writes")

    tables, end = b.start_app(app)
    expect(tables[:1] == [image.APP_BASE] and end and end[0][0] == 2 and image.APP_BASE < end[0][1] < image.APP_BASE + len(app),
           "the app starts at its new address, up to the hand-over to its operating system")

    updater = Updater()
    flash = bytearray(dump)
    expect(updater.start(flash) == 0, "our firmware recognises this logger's flash layout")
    running = bytes(flash)
    expect(flash[:0xFF000] == dump[:0xFF000], "first start only writes its own copy of the factory data")
    expect(updater.upload(data) == 0 and updater.value("sim_bad") == 0, "our update code stores the file")
    result = b.boot(flash)
    expect(finished(flash, result) and kept(flash) and flash[0xFF000:0x100000] == running[0xFF000:0x100000],
           "the bootloader installs what our update code stored")

    for name, bad in (("one changed bit", data[:len(data) // 2] + bytes([data[len(data) // 2] ^ 1]) + data[len(data) // 2 + 1:]),
                      ("a cut-off file", data[:len(data) * 2 // 3]), ("an empty staging area", b"")):
        flash = staged(bad)
        result = b.boot(flash)
        expect(result.jump is not None and b.app(flash, image.APP_MAX) == old, f"{name} is refused and the old app stays")

    steps = b.boot(staged(data)).operations
    total = len(steps)
    points = range(total) if cuts == "all" else sorted({0, 1, total // 2, total - 2, total - 1})
    for point in points:
        flash = staged(data)
        try:
            b.boot(flash, cut_after=point)
        except b.PowerCut:
            pass
        else:
            raise Failed(f"power cut {point} did not happen")
        result = b.boot(flash)
        if not (finished(flash, result) and kept(flash)):
            raise Failed(f"not recovered after losing power in step {point} ({steps[point][0]})")
    expect(True, f"recovers from losing power in {len(points)} of {total} install steps")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("pack")
    p.add_argument("app", type=Path)
    p.add_argument("out", type=Path)
    p = sub.add_parser("check")
    p.add_argument("file", type=Path)
    p = sub.add_parser("install")
    p.add_argument("file", type=Path)
    p.add_argument("--flash", type=Path, required=True)
    p.add_argument("--cuts", choices=("some", "all"), default="all")
    args = ap.parse_args()
    try:
        if args.command == "pack":
            args.out.write_bytes(image.pack(args.app.read_bytes()))
            check(args.out.read_bytes())
        elif args.command == "check":
            check(args.file.read_bytes())
        else:
            install(args.file.read_bytes(), args.flash.read_bytes(), args.cuts)
    except (Failed, image.BadImage, RuntimeError, OSError) as error:
        sys.exit(f"  FAIL  {error}")
    print("PASSED")


if __name__ == "__main__":
    main()
