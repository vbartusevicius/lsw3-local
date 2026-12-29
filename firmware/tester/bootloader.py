"""Runs a logger's own bootloader in an emulator, against a copy of its flash. Needs unicorn."""
import struct

from unicorn import (UC_ARCH_ARM, UC_HOOK_CODE, UC_HOOK_INTR, UC_HOOK_MEM_UNMAPPED, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS,
                     UC_MODE_THUMB, Uc, UcError)
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                               UC_ARM_REG_SP)

from image import APP_BASE, STAGE_BASE, crc

FLASH, FLASH_SIZE, PAGE = 0x18000000, 0x200000, 0x1000
BOOT, CONFIG = 0x18001000, 0x18004000
MAGIC, READY, INSTALLED = 0x48464254, 0x0A0A55A0, 0x0505AA50
PROTECTED = 0x4000
ROM_ERASE, ROM_WRITE, ROM_JUMP = {0x21F0, 0x2220}, {0x2240, 0x2270}, {0xAB92, 0xABF4}
UART_USB, UART_DATA, UART_STATUS, UART_RECEIVED = 0x40180000, 0x00, 0x14, 1
MARKER, WAIT_FOR_APP = 0x1A, 0xA5
WATCHDOG, SOFT_RESET, HW_VERSION, PIN_INPUTS = 0x4000000C, 0x200, 0x40001028, 0x42020180


class PowerCut(Exception):
    pass


def config(flash):
    raw = bytes(flash[CONFIG - FLASH:CONFIG - FLASH + 0x80])
    magic, check, _, ota, _, address = struct.unpack("<6I", raw[:24])
    return {"valid": magic == MAGIC and crc(raw[8:]) == check, "ota": ota, "address": address, "marker": raw[MARKER]}


def seal(raw):
    struct.pack_into("<I", raw, 4, crc(bytes(raw[8:])))
    return raw


def set_marker(flash):
    """Ask the bootloader to wait for an app over USB at the next start."""
    offset = CONFIG - FLASH
    raw = bytearray(flash[offset:offset + 0x80])
    raw[MARKER] = WAIT_FOR_APP
    flash[offset:offset + 0x80] = seal(raw)


def request_install(flash):
    """What the running firmware must do after staging a file."""
    offset = CONFIG - FLASH
    raw = bytearray(flash[offset:offset + 0x80])
    struct.pack_into("<I", raw, 12, READY)
    struct.pack_into("<I", raw, 20, STAGE_BASE)
    flash[offset:offset + 0x80] = seal(raw)


def stage(flash, data):
    offset = STAGE_BASE - FLASH
    flash[offset:offset + 0x80000] = data.ljust(0x80000, b"\xff")


class Result:
    def __init__(self):
        self.jump, self.reset, self.operations, self.text = None, False, [], ""


def boot(flash, cut_after=None, usb=None):
    """Boot once. `flash` is changed in place. cut_after: lose power halfway through that flash operation.

    usb: what is connected to the plug. `usb.received(byte)` gets each byte the bootloader sends there, and `usb.pending` is a
    bytearray with what it has yet to read. PowerCut from `received` ends the run.
    """
    uc, result = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS), Result()
    uc.mem_map(0, 0x10000)
    uc.mem_write(0, b"\x70\x47" * 0x8000)
    uc.mem_map(0x00100000, 0x20000)
    uc.mem_map(0x00180000, 0x20000)
    uc.mem_map(FLASH, FLASH_SIZE)
    uc.mem_write(FLASH, bytes(flash))
    for base in (0x40000000, 0x40100000, 0x40180000, 0x42000000, 0xE0000000):
        uc.mem_map(base, 0x40000)
    uc.mem_write(HW_VERSION, struct.pack("<I", 4 << 16))
    uc.mem_write(PIN_INPUTS, struct.pack("<I", 1) * 32)
    failure = []

    def stop(error=None):
        if error:
            failure.append(error)
        uc.emu_stop()

    def operation(kind, address, data):
        offset = address & (FLASH_SIZE - 1)
        if offset < PROTECTED:
            return stop(RuntimeError(f"{kind} at {offset:#x} would destroy the bootloader"))
        result.operations.append((kind, offset, len(data)))
        cut = cut_after is not None and len(result.operations) > cut_after
        if cut:
            data = data[:len(data) // 2]
        if kind == "write":
            old = uc.mem_read(FLASH + offset, len(data))
            data = bytes(a & b for a, b in zip(old, data))
        uc.mem_write(FLASH + offset, data)
        if cut:
            stop(PowerCut())

    def rom(_, address, size, user):
        r0, r1, r2 = (uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))
        if address in ROM_ERASE:
            if r0 % PAGE or r1 % PAGE or not r1:
                return stop(RuntimeError(f"bad erase {r0:#x} +{r1:#x}"))
            operation("erase", r0, b"\xff" * r1)
        elif address in ROM_WRITE:
            operation("write", r0, bytes(uc.mem_read(r1, r2)))
        elif address in ROM_JUMP:
            result.jump = r0
            return stop()
        else:
            return stop(RuntimeError(f"unexpected ROM call {address:#x}"))
        uc.reg_write(UC_ARM_REG_R0, 0)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)

    def write(_, access, address, size, value, user):
        if address == WATCHDOG and value & SOFT_RESET:
            result.reset = True
            stop()
        elif address in (0x40012000, UART_USB) and size:
            result.text += chr(value & 0xFF)

    def read_usb(_, offset, size, user):
        if offset == UART_STATUS:
            return UART_RECEIVED if usb.pending else 0
        return usb.pending.pop(0) if offset == UART_DATA and usb.pending else 0

    def write_usb(_, offset, size, value, user):
        if offset == UART_DATA:
            try:
                usb.received(value & 0xFF)
            except PowerCut as cut:
                stop(cut)

    def unmapped(_, access, address, size, value, user):
        failure.append(RuntimeError(f"access to unknown address {address:#x} from {uc.reg_read(UC_ARM_REG_PC):#x}"))
        return False

    uc.hook_add(UC_HOOK_MEM_UNMAPPED, unmapped)
    uc.hook_add(UC_HOOK_CODE, rom, begin=0, end=0xFFFF)
    uc.hook_add(UC_HOOK_MEM_WRITE, write, begin=0x40000000, end=0x401FFFFF)
    if usb is not None:
        # Not with read hooks: Unicorn calls those only for the first read of a register that changes
        uc.mem_unmap(UART_USB, PAGE)
        uc.mmio_map(UART_USB, PAGE, read_usb, None, write_usb, None)
    stack, entry = struct.unpack("<II", flash[BOOT - FLASH:BOOT - FLASH + 8])
    uc.reg_write(UC_ARM_REG_SP, stack)
    try:
        uc.emu_start(entry | 1, 0, count=2_000_000_000)
    except UcError as error:
        failure.append(RuntimeError(f"{error} at {uc.reg_read(UC_ARM_REG_PC):#x}"))
    flash[:] = uc.mem_read(FLASH, FLASH_SIZE)
    if failure:
        raise failure[0]
    if result.jump is None and not result.reset:
        raise RuntimeError("the bootloader never finished")
    return result


def app(flash, size):
    return bytes(flash[APP_BASE - FLASH:APP_BASE - FLASH + size])


def start_app(code):
    """Run the app from its reset vector until it hands over to its operating system (first SVC)."""
    uc, tables, end, bad = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS), [], [], []
    for base, size in ((0, 0x10000), (0x00100000, 0x20000), (0x00180000, 0x20000), (0x17FFF000, 0x1000),
                       (FLASH, FLASH_SIZE), (0x40000000, 0x200000), (0x42000000, 0x100000), (0xE0000000, 0x100000)):
        uc.mem_map(base, size)
    uc.mem_write(0, b"\x70\x47" * 0x8000)
    uc.mem_write(APP_BASE, code)

    def interrupt(_, number, user):
        end.append((number, uc.reg_read(UC_ARM_REG_PC)))
        uc.emu_stop()

    def unmapped(_, access, address, size, value, user):
        bad.append(address)
        return False

    uc.hook_add(UC_HOOK_INTR, interrupt)
    uc.hook_add(UC_HOOK_MEM_UNMAPPED, unmapped)
    uc.hook_add(UC_HOOK_MEM_WRITE, lambda _, access, address, size, value, user: tables.append(value),
                begin=0xE000ED08, end=0xE000ED0B)
    stack, reset = struct.unpack("<II", code[:8])
    uc.reg_write(UC_ARM_REG_SP, stack)
    try:
        uc.emu_start(reset | 1, 0, count=100_000_000)
    except UcError as error:
        raise RuntimeError(f"app start-up failed: {error}, address {[hex(a) for a in bad]}") from None
    return tables, end
