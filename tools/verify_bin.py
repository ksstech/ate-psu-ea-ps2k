"""Verify PS2000T LPC1752 application or 0xB000 resident updater binary."""
import struct
import sys

APP_MAX_SIZE = 36864     # REV_1.02 PS2000T FAT12 window (0x9000)
UPD_BASE     = 0x0000B000
UPD_MAX_SIZE = 12288     # Blank Sectors 11..13 (0x3000)
UPD_MAGIC    = 0x55504431


def verify_updater(path: str, data: bytes):
    size = len(data)
    if size < 0x40 or size > UPD_MAX_SIZE:
        print(f"FAIL: updater size {size} out of bounds (64..{UPD_MAX_SIZE})")
        sys.exit(1)
    msp, reset_isr = struct.unpack("<II", data[0:8])
    magic = struct.unpack("<I", data[0x1C:0x20])[0]
    if not (0x10001000 <= msp <= 0x10003FFF):
        print(f"FAIL: updater MSP=0x{msp:08X} invalid")
        sys.exit(1)
    if not ((reset_isr & 1) and (UPD_BASE <= (reset_isr & ~1) < UPD_BASE + size)):
        print(f"FAIL: updater ResetISR=0x{reset_isr:08X} invalid")
        sys.exit(1)
    if magic != UPD_MAGIC:
        print(f"FAIL: updater magic @0x1C=0x{magic:08X}, expected 0x{UPD_MAGIC:08X}")
        sys.exit(1)
    print(f"OK (UPDATER): {path} — {size} / {UPD_MAX_SIZE} bytes ({UPD_MAX_SIZE - size} B free), "
          f"MSP=0x{msp:08X}, ResetISR=0x{reset_isr:08X}, Magic=0x{magic:08X}")


def verify_app(path: str, data: bytes):
    size = len(data)
    if size < 0x40:
        print(f"FAIL: binary too small ({size} bytes)")
        sys.exit(1)
    if size > APP_MAX_SIZE:
        print(f"FAIL: binary size {size} exceeds REV_1.02 PS2000T limit ({APP_MAX_SIZE} bytes)")
        sys.exit(1)
    msp, jump_op = struct.unpack("<II", data[0:8])
    reset_isr = struct.unpack("<I", data[0x20:0x24])[0]
    if not (0x10002000 <= msp <= 0x10003FFF):
        print(f"FAIL: 0x2000 MSP=0x{msp:08X} must lie in 0x10002000..0x10003FFF for harmless Thumb slide")
        sys.exit(1)
    if jump_op != 0xF018F8DF:
        print(f"FAIL: 0x2004 word=0x{jump_op:08X}, expected 0xF018F8DF (ldr.w pc, [pc, #24])")
        sys.exit(1)
    if not ((reset_isr & 1) and (0x2000 <= (reset_isr & ~1) < 0x2000 + size)):
        print(f"FAIL: 0x2020 ResetISR=0x{reset_isr:08X} invalid")
        sys.exit(1)
    print(f"OK: {path} — {size} / {APP_MAX_SIZE} bytes ({APP_MAX_SIZE - size} B free), "
          f"MSP=0x{msp:08X}, ResetISR=0x{reset_isr:08X}")


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--updater":
        path = sys.argv[2]
        verify_updater(path, open(path, "rb").read())
    elif len(sys.argv) == 2:
        path = sys.argv[1]
        verify_app(path, open(path, "rb").read())
    else:
        print("Usage: verify_bin.py [--updater] <firmware.bin>")
        sys.exit(2)


if __name__ == "__main__":
    main()
