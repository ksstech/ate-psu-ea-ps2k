#!/usr/bin/env python3
"""Hands-free selective CH1/CH2 LPC1315 Riser Flash programmer via 0xB000 Mini-Updater v0.2.0.

Enforces independent host-side + updater-side NO CRP (0x02FC = 0xFFFFFFFF) and ARM vector
checksum (0x001C) verification before erasing or writing a single byte of LPC1315 Flash.
"""

import argparse
import struct
import sys
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import dump_all
import flash_front

FLASH_MAX = 32768
CRP_OFFSET = 0x02FC
NO_CRP = 0xFFFFFFFF


def crc16_ccitt(buf: bytes) -> int:
    crc = 0xFFFF
    for b in buf:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


def audit_riser_image(path: Path) -> tuple[bytes, int]:
    raw = bytearray(path.read_bytes())
    if len(raw) < 0x400 or len(raw) > FLASH_MAX:
        raise ValueError(f"Invalid riser image size {len(raw)} B (must be 1024..32768 B)")
    rem = len(raw) % 256
    if rem:
        raw.extend(b"\xFF" * (256 - rem))

    vec = struct.unpack_from("<8I", raw, 0)
    msp, reset_isr = vec[0], vec[1]
    if not (0x10000100 <= msp <= 0x10001FE0):
        raise ValueError(f"ABORT: MSP 0x{msp:08X} outside LPC1315 SRAM (0x10000100..0x10001FE0)")
    if (reset_isr & 1) == 0 or not (0x0000 < reset_isr < len(raw)):
        raise ValueError(f"ABORT: ResetISR 0x{reset_isr:08X} invalid Thumb address")
    if (sum(vec) & 0xFFFFFFFF) != 0:
        raise ValueError(f"ABORT: Vector checksum sum(vec[0..7]) != 0 (0x{sum(vec) & 0xFFFFFFFF:08X})")

    crp = struct.unpack_from("<I", raw, CRP_OFFSET)[0]
    if crp != NO_CRP:
        raise ValueError(f"ABORT: CRP @ 0x02FC is 0x{crp:08X} != 0xFFFFFFFF (NO CRP required!)")

    crc32 = zlib.crc32(raw) & 0xFFFFFFFF
    return bytes(raw), crc32


def send_expect_ok(ser, cmd: str, timeout: float = 5.0) -> list[str]:
    ser.write((cmd + "\n").encode("ascii"))
    lines = []
    while True:
        ln = ser.readline(timeout=timeout).strip()
        if ln == "OK":
            return lines
        if ln.startswith("ERR:"):
            raise RuntimeError(f"Command '{cmd[:48]}' failed: {ln}")
        lines.append(ln)


def flash_riser(ch: int, bin_path: Path, port: str | None = None,
                no_reboot: bool = False, dry_run: bool = False) -> int:
    data, crc32 = audit_riser_image(bin_path)
    pages = len(data) // 256
    print(f"Riser CH{ch} image: {bin_path} ({len(data)} B / {pages} pages, "
          f"CRP@0x2FC=0x{NO_CRP:08X} OK, vec_csum=0 OK, CRC32=0x{crc32:08X})")
    if dry_run:
        print("DRY-RUN AUDIT OK (no hardware touched).")
        return 0

    com = flash_front.enter_updater_if_needed(port)
    ser = dump_all.open_serial(com)
    t0 = time.monotonic()
    entered = False
    try:
        ser.write(b"*IDN?\n")
        idn = ser.readline(timeout=3.0).strip()
        print(f"Updater ({com}): {idn}")
        if "UPDATER,0.2." not in idn:
            raise RuntimeError(f"Updater v0.2.x required for riser flashing, got: {idn}")

        print(f"Entering LPC1315 ROM ISP on CH{ch}...")
        info = send_expect_ok(ser, f"RISER:ENTER {ch}", timeout=4.0)
        entered = True
        for ln in info:
            print(f"  {ln}")
        if not any("0x3A010523" in ln for ln in info):
            raise RuntimeError(f"Unexpected riser Part ID: {info}")

        print(f"Erasing CH{ch} Flash Sectors 0..7 (32 KB, EEPROM untouched)...")
        send_expect_ok(ser, f"RISER:ERASE {ch} 7", timeout=6.0)

        print(f"Programming {pages} pages (256 B each, page 0 written LAST, CRC-16 + NO CRP guarded)...")
        order = list(range(1, pages)) + [0]  # L7: write vector table page 0 last
        for done, idx in enumerate(order, start=1):
            addr = idx * 256
            page = data[addr:addr + 256]
            crc16 = crc16_ccitt(page)
            cmd = f"RISER:WRITE {ch} {addr:X} {page.hex().upper()} {crc16:04X}"
            for attempt in range(2):
                try:
                    send_expect_ok(ser, cmd, timeout=4.0)
                    break
                except RuntimeError as exc:
                    if attempt == 0 and "CRC16" in str(exc):
                        continue
                    raise
            if done % 8 == 0 or done == pages:
                pct = done * 100 // pages
                print(f"  0x{addr:04X} ({done}/{pages} pages, {pct}%)")

        print(f"Reading back & verifying all {len(data)} B over ISP (CRC-32 + NO CRP)...")
        ver = send_expect_ok(ser, f"RISER:VERIFY {ch} {len(data):X} {crc32:08X}", timeout=25.0)
        for ln in ver:
            print(f"  {ln}")

        send_expect_ok(ser, f"RISER:EXIT {ch}", timeout=3.0)
        entered = False
        dt = time.monotonic() - t0
        print(f"CH{ch} Flash & verify OK in {dt:.2f}s!")

        if not no_reboot:
            print("Sending soft REBOOT...")
            try:
                send_expect_ok(ser, "REBOOT", timeout=3.0)
            except (OSError, TimeoutError):
                pass
            ser.close()
            time.sleep(1.2)
            app_com, pnp = bench_hw.wait_for_ea_port(None, timeout=15.0)
            print(f"Re-enumerated on {app_com} ({pnp})")
        return 0
    finally:
        if entered:
            try:
                send_expect_ok(ser, f"RISER:EXIT {ch}", timeout=2.0)
            except Exception:
                pass
        try:
            ser.close()
        except Exception:
            pass


def main() -> int:
    ap = argparse.ArgumentParser(description="Flash LPC1315 CH1/CH2 riser via 0xB000 Mini-Updater v0.2.0")
    ap.add_argument("--ch", type=int, required=True, choices=[1, 2], help="Target riser channel (1 or 2)")
    ap.add_argument("binary", help="Path to audited LPC1315 Flash binary (.bin)")
    ap.add_argument("--port", default=None, help="Optional COM port override")
    ap.add_argument("--no-reboot", action="store_true", help="Stay in 0xB000 updater after flashing")
    ap.add_argument("--dry-run", action="store_true", help="Audit binary offline without opening port")
    args = ap.parse_args()
    return flash_riser(args.ch, Path(args.binary), args.port, args.no_reboot, args.dry_run)


if __name__ == "__main__":
    raise SystemExit(main())
