#!/usr/bin/env python3
"""N16 USB bus-reset recovery test (5 repetitions).

For each repetition:
  1. Sends DIAG:STATE? and closes the COM port WITHOUT reading (leaves TX packet armed).
  2. Triggers a USB bus reset via `pnputil /restart-device` (if elevated) or prompts the
     user to unplug & re-insert the USB cable while the PSU stays powered.
  3. Re-opens the COM port and verifies `*IDN?` responds within 1.0 s.
"""
import argparse
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import dump_all
import hil_test


def trigger_bus_reset(pnp_id: str, manual: bool) -> bool:
    if not manual:
        r = subprocess.run(["pnputil", "/restart-device", pnp_id], capture_output=True, text=True)
        out = (r.stdout + r.stderr).strip()
        if r.returncode == 0 and "Failed" not in out and "denied" not in out.lower():
            return True
        print(f"  (pnputil requires Administrator: {out.splitlines()[-1] if out else r.returncode})")
    input("  -> Unplug & re-plug the PSU USB cable (keep PSU powered), then press Enter: ")
    return False


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--reps", type=int, default=5)
    ap.add_argument("--manual", action="store_true", help="Prompt for USB cable replug instead of pnputil")
    args = ap.parse_args()

    passed = 0
    for i in range(1, args.reps + 1):
        com, pnp = bench_hw.wait_for_ea_port(None, timeout=15.0)
        ser = dump_all.open_serial(com)
        psu = hil_test.ScpiClient(ser)
        # 1. Arm IN transfer with unread response and close immediately without reading
        psu.write("DIAG:STATE?")
        time.sleep(0.05)
        ser.close()

        # 2. Trigger USB bus reset
        print(f"[{i}/{args.reps}] Armed unread DIAG:STATE? on {com}; triggering USB bus reset...")
        used_pnp = trigger_bus_reset(pnp, args.manual)
        time.sleep(1.2 if used_pnp else 0.5)

        # 3. Re-open and verify *IDN? replies within 1.0 s
        com2, _ = bench_hw.wait_for_ea_port(None, timeout=15.0)
        ser2 = dump_all.open_serial(com2)
        psu2 = hil_test.ScpiClient(ser2)
        try:
            t0 = time.monotonic()
            idn = psu2.query("*IDN?", timeout=1.0)
            dt_ms = (time.monotonic() - t0) * 1000.0
            if "EA-Open" not in idn or dt_ms > 1000.0:
                raise RuntimeError(f"Rep {i} FAIL: idn={idn!r} dt={dt_ms:.1f} ms")
            print(f"  PASS [{i}/{args.reps}]: {com2} *IDN? -> {idn} ({dt_ms:.1f} ms)")
            passed += 1
        finally:
            ser2.close()

    print(f"\nN16 USB BUS-RESET TEST: {passed}/{args.reps} PASSED!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
