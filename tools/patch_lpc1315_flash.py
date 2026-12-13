#!/usr/bin/env python3
"""Patch LPC1315 valid-user-code checksum (0x001C) and strictly audit NO CRP (0x02FC = 0xFFFFFFFF)."""

import struct
import sys
import zlib
from pathlib import Path

FLASH_MAX = 32768
CRP_OFFSET = 0x02FC
NO_CRP = 0xFFFFFFFF


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <in_raw.bin> <out_flash.bin>", file=sys.stderr)
        return 2

    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    raw = bytearray(src.read_bytes())

    if len(raw) < 0x300:
        raise RuntimeError(f"Image too small ({len(raw)} B) to contain 0x02FC CRP slot")
    if len(raw) > FLASH_MAX:
        raise RuntimeError(f"Image {len(raw)} B exceeds LPC1315 32 KB Flash ({FLASH_MAX} B)")

    # Pad to 256-byte IAP page boundary with 0xFF
    rem = len(raw) % 256
    if rem:
        raw.extend(b"\xFF" * (256 - rem))

    # Strict NO CRP audit BEFORE and AFTER patching
    crp = struct.unpack_from("<I", raw, CRP_OFFSET)[0]
    if crp != NO_CRP:
        raise RuntimeError(f"ABORT: CRP @ 0x02FC is 0x{crp:08X} != 0xFFFFFFFF (NO CRP)!")

    vec = list(struct.unpack_from("<8I", raw, 0))
    msp, reset_isr = vec[0], vec[1]
    if not (0x10000100 <= msp <= 0x10001FE0):
        raise RuntimeError(f"ABORT: MSP 0x{msp:08X} outside LPC1315 safe SRAM (0x10000100..0x10001FE0)")
    if (reset_isr & 1) == 0 or not (0x0000 < reset_isr < len(raw)):
        raise RuntimeError(f"ABORT: ResetISR 0x{reset_isr:08X} invalid Thumb address")

    # Patch valid user code checksum at 0x001C: sum(vec[0..7]) mod 2^32 == 0
    csum = (-sum(vec[:7])) & 0xFFFFFFFF
    struct.pack_into("<I", raw, 0x1C, csum)

    # Re-verify everything
    vec_chk = struct.unpack_from("<8I", raw, 0)
    assert (sum(vec_chk) & 0xFFFFFFFF) == 0, "Vector checksum verification failed"
    assert struct.unpack_from("<I", raw, CRP_OFFSET)[0] == NO_CRP, "CRP re-check failed"

    dst.write_bytes(raw)
    crc32 = zlib.crc32(raw) & 0xFFFFFFFF
    pages = len(raw) // 256
    sectors = (len(raw) + 4095) // 4096
    print(f"OK: {dst} — {len(raw)} / {FLASH_MAX} B ({pages} pages, {sectors}/8 sectors, "
          f"{FLASH_MAX - len(raw)} B free), MSP=0x{msp:08X}, ResetISR=0x{reset_isr:08X}, "
          f"vec7=0x{csum:08X}, CRP@0x2FC=0x{NO_CRP:08X} (NO CRP), CRC32=0x{crc32:08X}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
