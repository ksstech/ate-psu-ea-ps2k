#!/usr/bin/env python3
"""Increment 3 oscilloscope verification on Rigol MHO98 (<scope-ip>:5555) + PSU OUT1.

Captures live OUT1 waveforms for:
  - H2: PWM resolution switch while OFF (13 -> 12 bit) followed by clean OUTP ON @ 5.0 V
  - M7: Slew-rate soft-start (VOLT 10.0, VOLT:SLEW 5.0) at 5 ms/div (proving no pre-charged step)
        and full 2.0 s ramp check
  - M6: Fast 80 ms setpoint dip captured by pre-median 180 Hz V_min latch
"""
import os
import argparse
import socket
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hil_test


class RigolScope:
    def __init__(self, ip=os.environ.get("BENCH_SCOPE_IP", "192.0.2.54"), port=5555, timeout=4.0):
        self.ip = ip
        self.port = port
        self.s = socket.create_connection((ip, port), timeout=timeout)
        self.s.settimeout(timeout)

    def write(self, cmd: str):
        self.s.sendall((cmd.strip() + "\n").encode("ascii"))

    def query(self, cmd: str) -> str:
        self.write(cmd)
        buf = b""
        while not buf.endswith(b"\n"):
            chunk = self.s.recv(4096)
            if not chunk:
                break
            buf += chunk
        return buf.decode("ascii", errors="replace").strip()

    def query_bin(self, cmd: str, timeout=8.0) -> bytes:
        self.s.settimeout(timeout)
        self.write(cmd)
        # IEEE 488.2 definite-length block: #<n><len_digits><payload>\n
        hdr = b""
        while len(hdr) < 2:
            hdr += self.s.recv(2 - len(hdr))
        if not hdr.startswith(b"#"):
            raise RuntimeError(f"Expected # block header, got {hdr!r}")
        ndig = int(hdr[1:2].decode())
        len_b = b""
        while len(len_b) < ndig:
            len_b += self.s.recv(ndig - len(len_b))
        nbytes = int(len_b.decode())
        data = bytearray()
        while len(data) < nbytes:
            chunk = self.s.recv(min(65536, nbytes - len(data)))
            if not chunk:
                break
            data.extend(chunk)
        # Drain trailing newline if present
        self.s.settimeout(0.2)
        try:
            self.s.recv(16)
        except Exception:
            pass
        self.s.settimeout(4.0)
        return bytes(data)

    def wait_stop(self, timeout=8.0) -> str:
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            st = self.query(":TRIG:STAT?")
            if st.upper().startswith("STOP"):
                return st
            time.sleep(0.15)
        return self.query(":TRIG:STAT?")

    def save_png(self, out_path: Path):
        png = self.query_bin(":DISP:DATA? PNG")
        out_path.write_bytes(png)
        return len(png)

    def close(self):
        self.s.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scope-ip", default=os.environ.get("BENCH_SCOPE_IP", "192.0.2.54"))
    args = ap.parse_args()

    scope = RigolScope(args.scope_ip)
    com, ser, psu = hil_test.open_psu()
    out_dir = Path(__file__).resolve().parent.parent / "backups"

    try:
        print("Scope:", scope.query("*IDN?"))
        print("PSU  :", psu.query("*IDN?"), "| FW:", psu.query("SYST:FW:VER?"))
        psu.write("*RST")
        time.sleep(0.4)

        # Base scope setup for CH1 DC-coupled + enable VMAX/VMIN measurements upfront
        scope.write(":CHAN1:DISP ON")
        scope.write(":CHAN1:COUP DC")
        scope.write(":TRIG:MODE EDGE")
        scope.write(":TRIG:EDGE:SOUR CHAN1")
        scope.write(":TRIG:EDGE:SLOP POS")
        scope.write(":MEAS:CLE")
        scope.write(":MEAS:ITEM VMAX,CHAN1")
        scope.write(":MEAS:ITEM VMIN,CHAN1")

        # ------------------------------------------------------------------
        # 1. H2 Scope Capture: PWM switch OFF (13 -> 12) then clean ON @ 5.0 V
        # ------------------------------------------------------------------
        print("\n--- [1] H2 Scope Capture: PWM 13->12 While OFF, Then OUTP ON @ 5.0 V ---")
        psu.write("INST:NSEL 1;OUTP OFF;VOLT 5.000;VOLT:SLEW 0")
        time.sleep(0.8)  # Let OUT1 cap discharge
        psu.write("CAL:SEC:STAT OFF,2342")
        psu.write("DIAG:RISER:PWM 12")
        time.sleep(0.15)
        err_h2 = psu.query("SYST:ERR?")
        if not err_h2.startswith("0,"):
            raise RuntimeError(f"H2 PWM=12 failed: {err_h2}")

        scope.write(":CHAN1:SCAL 2")
        scope.write(":CHAN1:OFFS -4")
        scope.write(":TIM:MAIN:SCAL 0.05")   # 50 ms/div (500 ms window shows full 5.00 V settle)
        scope.write(":TIM:MAIN:OFFS 0.15")   # Put trigger left of center
        scope.write(":TRIG:EDGE:LEV 1.0")
        scope.write(":RUN")
        time.sleep(0.4)
        scope.write(":SING")
        time.sleep(0.4)

        psu.write("OUTP ON")
        st = scope.wait_stop(timeout=5.0)
        time.sleep(0.6)
        vmax_h2 = float(scope.query(":MEAS:ITEM? VMAX,CHAN1"))
        vmin_h2 = float(scope.query(":MEAS:ITEM? VMIN,CHAN1"))
        nbytes_h2 = scope.save_png(out_dir / "scope_h2_pwm12_turnon.png")
        print(f"H2 capture ({st}): Vmax={vmax_h2:.4f} V, Vmin={vmin_h2:.4f} V, PNG={nbytes_h2} B")
        if vmax_h2 > 5.35 or vmax_h2 < 4.7:
            raise RuntimeError(f"H2 FAIL: unexpected turn-on peak Vmax={vmax_h2:.4f} V")
        psu.write("OUTP OFF")
        time.sleep(0.4)
        psu.write("DIAG:RISER:PWM 13")
        time.sleep(0.15)
        print("[PASS] 1. H2 scope capture clean (no transient spike, Vmax={:.4f} V)".format(vmax_h2))

        # ------------------------------------------------------------------
        # 2. M7 Scope Capture: Slew Soft-Start (VOLT 10.0, SLEW 5.0 V/s) at 5 ms/div
        # ------------------------------------------------------------------
        print("\n--- [2] M7 Scope Capture: Slew Turn-On (10 V @ 5 V/s) at 5 ms/div ---")
        psu.write("INST:NSEL 1;OUTP OFF;VOLT 0.000;VOLT:SLEW 0")
        # Wait for unloaded OUT1 cap to bleed below 0.30 V so 0.50 V rising trigger is guaranteed
        t_bleed = time.monotonic()
        while time.monotonic() - t_bleed < 10.0:
            if float(psu.query("MEAS:VOLT?")) < 0.30:
                break
            time.sleep(0.25)
        v_base = float(psu.query("MEAS:VOLT?"))
        print(f"M7 pre-turn-on residual OUT1={v_base:.3f} V")
        # Program target 10 V + 5 V/s slew while OFF (tests M7 zeroed-ref + 3-pass holdoff!)
        psu.write("VOLT 10.000;VOLT:SLEW 5.000")
        time.sleep(0.3)

        scope.write(":CHAN1:SCAL 0.5")
        scope.write(":CHAN1:OFFS -1.5")
        scope.write(":TIM:MAIN:SCAL 0.005")  # 5 ms/div (50 ms total window)
        scope.write(":TIM:MAIN:OFFS 0.015")
        scope.write(":TRIG:EDGE:LEV 0.50")
        scope.write(":RUN")
        time.sleep(0.4)
        scope.write(":SING")
        time.sleep(0.4)

        psu.write("OUTP ON")
        st_m7 = scope.wait_stop(timeout=5.0)
        time.sleep(0.6)
        vmax_m7_50ms = float(scope.query(":MEAS:ITEM? VMAX,CHAN1"))
        vmin_m7_50ms = float(scope.query(":MEAS:ITEM? VMIN,CHAN1"))
        nbytes_m7 = scope.save_png(out_dir / "scope_m7_slew_5msdiv.png")
        print(f"M7 5 ms/div capture ({st_m7}): Vmin={vmin_m7_50ms:.4f} V, Vmax(first ~35 ms post-trig)={vmax_m7_50ms:.4f} V, PNG={nbytes_m7} B")
        # At 5 V/s, 35 ms post-0.5V-trigger should be ~0.68 V (definitely < 1.5 V; pre-charged bug would spike >> 3 V!)
        if vmax_m7_50ms > 1.5 or vmax_m7_50ms < 0.5:
            raise RuntimeError(f"M7 FAIL: unexpected slew turn-on Vmax={vmax_m7_50ms:.4f} V in first 35 ms")
        # Wait for full ramp to finish and confirm final voltage is ~10.00 V
        time.sleep(2.3)
        v_end = float(psu.query("MEAS:VOLT?"))
        print(f"M7 ramp settled: MEAS:VOLT?={v_end:.3f} V")
        if abs(v_end - 10.0) > 0.05:
            raise RuntimeError(f"M7 ramp did not settle at 10.0 V: {v_end}")
        print("[PASS] 2. M7 slew turn-on verified on Rigol MHO98 (zero pre-charge step, Vmax={:.4f} V in 5 ms/div window)".format(vmax_m7_50ms))

        # ------------------------------------------------------------------
        # 3. M6 Fast Pre-Median 180 Hz Peak Latch Verification
        # ------------------------------------------------------------------
        print("\n--- [3] M6 Fast Pre-Median 180 Hz Peak Latch ---")
        psu.write("INST:NSEL 1;VOLT:SLEW 0;VOLT 10.000;OUTP ON")
        time.sleep(0.8)
        psu.write("MEAS:PEAK:CLE")
        time.sleep(0.1)
        # Brief 60 ms setpoint dip (fast enough that 44 ms IIR heavily attenuates it, while 180 Hz pre-median catches it)
        psu.write("VOLT 3.000")
        time.sleep(0.08)
        psu.write("VOLT 10.000")
        time.sleep(0.5)
        vmin_pk, ipk = psu.query("MEAS:PEAK?").split(",")
        v_now = float(psu.query("MEAS:VOLT?"))
        print(f"M6 80 ms dip (10->3->10 V): latched V_min={vmin_pk} V, I_peak={ipk} A, settled V={v_now:.3f} V")
        if float(vmin_pk) > 9.5:
            raise RuntimeError(f"M6 FAIL: 80 ms dip not captured! V_min={vmin_pk}")
        psu.write("OUTP OFF")
        print("[PASS] 3. M6 pre-median 180 Hz V_min latch captured fast dip cleanly")

        scope.write(":RUN")
        print("\n=== ALL RIGOL MHO98 SCOPE & M6/M7 CHECKS PASSED ===")
    finally:
        try:
            psu.write("*RST")
            ser.close()
        except Exception:
            pass
        scope.close()


if __name__ == "__main__":
    main()
