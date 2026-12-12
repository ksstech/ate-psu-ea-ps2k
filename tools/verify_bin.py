"""Verify PS2000T LPC1752 application binary header and size bounds."""
import struct
import sys

MAX_SIZE = 36864  # REV_1.02 PS2000T FAT12 window (0x9000)


def main():
    if len(sys.argv) != 2:
        print("Usage: verify_bin.py <firmware.bin>")
        sys.exit(2)
    path = sys.argv[1]
    data = open(path, "rb").read()
    size = len(data)
    if size < 0x40:
        print(f"FAIL: binary too small ({size} bytes)")
        sys.exit(1)
    if size > MAX_SIZE:
        print(f"FAIL: binary size {size} exceeds REV_1.02 PS2000T limit ({MAX_SIZE} bytes)")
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
    print(f"OK: {path} — {size} / {MAX_SIZE} bytes ({MAX_SIZE - size} B free), "
          f"MSP=0x{msp:08X}, ResetISR=0x{reset_isr:08X}")


if __name__ == "__main__":
    main()
