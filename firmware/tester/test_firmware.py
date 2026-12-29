#!/usr/bin/env python3
"""lsw3-local firmware tester. Never touches a device.

  pack APP OUT              wrap a raw app as a web-update file
  check FILE                check a web-update file (no backup needed)
  install FILE --flash DUMP install it with the logger's own bootloader, in an emulator (use the Dockerfile)
  rescue FILE --flash DUMP  send its app over USB to that bootloader, which waits for it because of a marker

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


def rescue(data, dump):
    import bootloader as b
    from xmodem import Noise, Program, Sender, Silent
    from updater import Updater
    sys.path.append(str(Path(__file__).resolve().parents[2] / "tools"))
    import rescue_usb
    app = check(data)
    expect(len(dump) == b.FLASH_SIZE, "backup is 2 MB")
    old = b.app(dump, image.APP_MAX)
    start, settings = image.APP_BASE - b.FLASH, b.CONFIG - b.FLASH

    def waiting():
        flash = bytearray(dump)
        b.set_marker(flash)
        return flash

    def cut(flash, usb, cut_after=None):
        try:
            b.boot(flash, cut_after, usb)
        except b.PowerCut:
            return
        raise Failed("the power cut did not happen")

    def settings_kept(flash, marker):
        """Only the marker, and the sum that covers it, may differ."""
        now, before = bytearray(flash[settings:settings + 0x80]), bytearray(dump[settings:settings + 0x80])
        same = now[b.MARKER] == marker
        for raw in now, before:
            raw[4:8] = bytes(4)
            raw[b.MARKER] = 0
        return same and now == before and b.config(flash)["valid"]

    def outside_kept(flash, size):
        end = start + -(-size // b.PAGE) * b.PAGE
        return flash[:settings] == dump[:settings] and flash[settings + b.PAGE:start] == dump[settings + b.PAGE:start] and flash[end:] == dump[end:]

    def rescued(flash, result):
        return result.jump is not None and b.app(flash, len(app)) == app and settings_kept(flash, 0) and outside_kept(flash, len(app))

    expect(b.config(dump)["marker"] == 0, "the marker is not set in the backup")
    flash = waiting()
    cut(flash, Silent())
    expect(flash == waiting(), "with the marker, the bootloader asks over USB again and again, and writes nothing")

    flash, usb = waiting(), Sender(app, damaged=(0, 5, 300))
    result = b.boot(flash, usb=usb)
    expect(usb.done and usb.refused == 3, "it accepts the whole app over USB, and asks again for 3 damaged packets")
    top = max((address + size for _, address, size in result.operations if address >= start), default=0)
    expect(b.app(flash, len(app)) == app, f"the app is complete in the flash, written up to {top:#x}")
    expect(rescued(flash, result), "it clears the marker and starts the app. Nothing else in the flash changed")

    largest = bytes((i * 167 + (i >> 8) * 13) & 0xFF for i in range(image.APP_MAX))
    flash = waiting()
    b.boot(flash, usb=Sender(largest))
    good = next((i for i in range(0, len(largest), b.PAGE) if b.app(flash, image.APP_MAX)[i:i + b.PAGE] != largest[i:i + b.PAGE]), len(largest))
    print(f"  info  an app of {len(largest)} bytes arrives up to byte {good}")
    expect(good >= len(app), "the bootloader's limit is above this app's size")
    expect(outside_kept(flash, image.APP_MAX), "nothing outside the app's area is overwritten by the largest app")

    for byte in (0x00, 0x20, 0x78, 0xFF):
        flash = waiting()
        result = b.boot(flash, usb=Noise(byte))
        expect(result.jump is not None and b.app(flash, image.APP_MAX) == old and settings_kept(flash, 0),
               f"one wrong byte ({byte:#04x}) ends the waiting: the old app starts, unchanged")

    packets = -(-len(app) // 1024)
    for after in (1, packets // 2, packets):
        flash = waiting()
        cut(flash, Sender(app, unplug_after=after))
        expect(b.config(flash)["marker"] == b.WAIT_FOR_APP and rescued(flash, b.boot(flash, usb=Sender(app))),
               f"unplugged after {after} of {packets} packets: it waits again, and a second try works")

    flash = waiting()
    steps = b.boot(flash, usb=Sender(app)).operations
    clears = [i for i, (_, address, _) in enumerate(steps) if address == settings]
    for point in (len(steps) // 2, *clears):
        flash = waiting()
        cut(flash, Sender(app), point)
        result = b.boot(flash, usb=Sender(app))
        kind, address, _ = steps[point]
        complete = result.jump is not None and b.app(flash, len(app)) == app and b.config(flash)["valid"]
        print(f"  info  power lost in the {kind} at {address:#x}: app {'complete' if complete else 'NOT complete'}, settings "
              f"{'kept' if settings_kept(flash, 0) else 'CHANGED'}")
        expect(complete, "and it starts afterwards")

    flash = waiting()
    b.stage(flash, data)
    b.request_install(flash)
    result = b.boot(flash)
    expect(rescued(flash, result) or (result.jump is not None and b.app(flash, len(app)) == app and b.config(flash)["marker"] == 0),
           "an installation from the web clears the marker")

    def program(change=lambda data: data):
        def work(port):
            sender = rescue_usb.Sender(port, say=lambda _: None, clock=port.clock)
            expect(sender.wait_for_question(10), "tools/rescue_usb.py sees that the bootloader waits, at the pace it relies on")
            sender.send(app)
        return Program(work, change)

    class Cable:
        """Loses a byte of some packets."""
        packets, lost = 0, (3, 256, 500)

        def __call__(self, data):
            self.packets += len(data) > 1000
            return data[:500] + data[501:] if len(data) > 1000 and self.packets in self.lost else data

    updater, flash = Updater(), bytearray(dump)
    starts = 0
    while b.config(flash)["marker"] != b.WAIT_FOR_APP and starts < 20:
        starts += 1
        expect(updater.start(flash) == 0 and updater.begin("does not start") == 0 and b.config(flash)["valid"],
               f"failed start {starts} of a new version")
    before = bytes(flash)
    cut(flash, Silent())
    expect(flash == before, "then the bootloader waits for the owner's computer")
    usb = program(Cable())
    result = b.boot(flash, usb=usb)
    expect(usb.error is None and result.jump is not None and b.app(flash, len(app)) == app and settings_kept(flash, 0),
           "tools/rescue_usb.py sends the whole app, over a cable that loses 3 bytes, and it starts")
    expect(updater.start(flash) == 0 and updater.begin("repaired") == 0 and updater.proven() == 0 and settings_kept(flash, 0),
           "the repaired version runs, and leaves the bootloader's settings alone")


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
    p = sub.add_parser("rescue")
    p.add_argument("file", type=Path)
    p.add_argument("--flash", type=Path, required=True)
    args = ap.parse_args()
    try:
        if args.command == "pack":
            args.out.write_bytes(image.pack(args.app.read_bytes()))
            check(args.out.read_bytes())
        elif args.command == "check":
            check(args.file.read_bytes())
        elif args.command == "rescue":
            rescue(args.file.read_bytes(), args.flash.read_bytes())
        else:
            install(args.file.read_bytes(), args.flash.read_bytes(), args.cuts)
    except (Failed, image.BadImage, RuntimeError, OSError) as error:
        sys.exit(f"  FAIL  {error}")
    print("PASSED")


if __name__ == "__main__":
    main()
