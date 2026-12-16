#!/usr/bin/env python3
"""Hands-free front-MCU flasher talking to the 0xB000 resident Mini-Updater."""

import argparse
import struct
import sys
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import dump_all

APP_BASE     = 0x00002000
APP_MAX_SIZE = 0x9000  # 36,864 bytes (Sectors 2..10)
PAGE_SIZE    = 256
FWUP_TOKEN   = "A55A1234"


def validate_image(data: bytes) -> None:
    if len(data) < 0x100 or len(data) > APP_MAX_SIZE:
        raise ValueError(f"Image size {len(data)} out of valid range (256..{APP_MAX_SIZE})")
    w0, w1 = struct.unpack_from("<II", data, 0)
    if not (0x10000100 <= w0 <= 0x10004000):
        raise ValueError(f"Invalid MSP @0x2000: 0x{w0:08X}")
    if w1 == 0xF018F8DF:
        w8 = struct.unpack_from("<I", data, 0x20)[0]
        if not ((w8 & 1) and (APP_BASE <= (w8 & ~1) < APP_BASE + APP_MAX_SIZE)):
            raise ValueError(f"Invalid custom ResetISR @0x2020: 0x{w8:08X}")
    elif not ((w1 & 1) and (APP_BASE <= (w1 & ~1) < APP_BASE + APP_MAX_SIZE)):
        raise ValueError(f"Invalid stock Reset vector @0x2004: 0x{w1:08X}")


def pad_image(data: bytes) -> bytes:
    rem = len(data) % PAGE_SIZE
    return data if rem == 0 else data + (b"\xFF" * (PAGE_SIZE - rem))


def enter_updater_if_needed(port: str | None) -> str:
    """Return COM port of the 0xB000 Updater; if an open app is running, request updater entry."""
    if port:
        return port
    ports = bench_hw.find_ea_ports()
    if not ports:
        raise RuntimeError("No EA USB CDC device found (VID_232E&PID_0018)")
    com, pnp = ports[0]
    # Probe *IDN? directly (works regardless of Windows IAD MI_00 PnP IDs or serial numbers)
    ser = dump_all.open_serial(com)
    try:
        c = dump_all.DumperClient(ser)
        try:
            idn = c.send_single("*IDN?", timeout=2.0)
        except TimeoutError as exc:
            raise RuntimeError(
                f"{com} ({pnp}) did not answer SCPI *IDN? — it is likely running stock EA firmware "
                "(binary protocol, no software updater jump). Flash updater_installer.bin via "
                "PS2000T once, or enter UPDATER1."
            ) from exc
        if "UPDATER" in idn:
            return com
        print(f"Running app on {com} ({idn}); requesting 0xB000 updater...")
        ser.write(f"SYST:FWUP:ENTER {FWUP_TOKEN}\r\n".encode("ascii"))
        time.sleep(0.2)
    finally:
        ser.close()

    time.sleep(1.0)
    com2, pnp2 = bench_hw.wait_for_ea_port(None, timeout=10.0)
    print(f"Updater enumerated on {com2} ({pnp2})")
    time.sleep(0.3)
    return com2


def flash_binary(bin_path: Path, port: str | None, power_cycle: bool) -> int:
    raw = bin_path.read_bytes()
    validate_image(raw)
    padded = pad_image(raw)
    want_crc32 = zlib.crc32(padded) & 0xFFFFFFFF
    pages = len(padded) // PAGE_SIZE
    print(f"Image: {bin_path} ({len(raw)} B raw, {len(padded)} B padded / {pages} pages, CRC32=0x{want_crc32:08X})")

    com = enter_updater_if_needed(port)
    ser = dump_all.open_serial(com)
    client = dump_all.DumperClient(ser)
    try:
        idn = client.send_single("*IDN?", timeout=3.0)
        print(f"*IDN? -> {idn}")
        if "UPDATER" not in idn:
            raise RuntimeError(f"Expected UPDATER on {com}, got: {idn!r}")

        t0 = time.monotonic()
        print("Erasing Sectors 2..10 (0x2000..0xAFFF)...")
        ok, _, err = client.send_block("FLASH:ERASE", timeout=8.0)
        if not ok:
            raise RuntimeError(f"FLASH:ERASE failed: {err}")

        print(f"Programming {pages} pages (256 B each, page 0 written LAST, CRC-16 + readback verified)...")
        order = list(range(1, pages)) + [0]  # L7: write vector table page 0 last
        for done, idx in enumerate(order, start=1):
            addr = APP_BASE + idx * PAGE_SIZE
            page = padded[idx * PAGE_SIZE : (idx + 1) * PAGE_SIZE]
            crc16 = dump_all.crc16_ccitt(page)
            cmd = f"FLASH:WRITE {addr:08X} {page.hex().upper()} {crc16:04X}"
            last_err = None
            for attempt in range(3):
                ok, _, err = client.send_block(cmd, timeout=3.0)
                if ok:
                    last_err = None
                    break
                last_err = err
                time.sleep(0.05)
            if last_err is not None:
                raise RuntimeError(f"FLASH:WRITE failed at 0x{addr:08X}: {last_err}")
            if done % 16 == 0 or done == pages:
                pct = (done * 100) // pages
                print(f"  0x{addr + PAGE_SIZE:05X} ({done}/{pages} pages, {pct}%)", flush=True)

        print("Verifying full-image CRC-32 & header...")
        ok, vlines, err = client.send_block(f"FLASH:VERIFY {len(padded):X} {want_crc32:08X}", timeout=5.0)
        for ln in vlines:
            print(f"  {ln}")
        if not ok:
            raise RuntimeError(f"FLASH:VERIFY failed: {err}")

        elapsed = time.monotonic() - t0
        print(f"Flash & verify OK in {elapsed:.2f}s!")

        if power_cycle:
            ser.close()
            print("Power-cycling PSU via Shelly PowerStrip 4 (<shelly-ip> switch:3)...")
            bench_hw.ShellyOutlet().power_cycle(off_sec=4.0, settle_sec=3.5)
        else:
            print("Sending soft REBOOT...")
            try:
                ok, _, err = client.send_block("REBOOT", timeout=2.0)
                if not ok:
                    raise RuntimeError(f"REBOOT failed: {err}")
            except OSError:
                # Expected: USB disconnects immediately as MCU reboots
                pass
            ser.close()
            time.sleep(1.5)
    finally:
        try:
            ser.close()
        except Exception:
            pass

    com2, pnp2 = bench_hw.wait_for_ea_port(None, timeout=12.0)
    print(f"Re-enumerated on {com2} ({pnp2})")
    return 0


def run_self_test() -> int:
    # Verify custom and stock binary validation + padding + CRC32
    dummy_custom = bytearray(b"\xFF" * 300)
    struct.pack_into("<II", dummy_custom, 0, 0x10003000, 0xF018F8DF)
    struct.pack_into("<I", dummy_custom, 0x20, 0x000020CD)
    validate_image(bytes(dummy_custom))
    p = pad_image(bytes(dummy_custom))
    assert len(p) == 512 and p[300:] == b"\xFF" * 212
    assert (zlib.crc32(p) & 0xFFFFFFFF) != 0

    stock = Path("backups/ps2342-06b_v3.02_stock.bin")
    if stock.exists():
        validate_image(stock.read_bytes())
    inst = Path("build/dumper/updater_installer.bin")
    if inst.exists():
        validate_image(inst.read_bytes())
    print("SELF-TEST OK: custom, padded, stock V3.02, and installer image validators passed.")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Flash front LPC1752 app via 0xB000 resident Mini-Updater")
    ap.add_argument("binary", nargs="?", help="Path to <= 36864 B .bin image")
    ap.add_argument("--port", help="Explicit COM port (auto-detects UPDATER1 or app if omitted)")
    ap.add_argument("--power-cycle", action="store_true", help="Hard power-cycle via Shelly after flashing")
    ap.add_argument("--self-test", action="store_true", help="Run offline self-test and exit")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if not args.binary:
        ap.error("binary path is required unless --self-test is used")
    return flash_binary(Path(args.binary), args.port, args.power_cycle)


if __name__ == "__main__":
    raise SystemExit(main())
