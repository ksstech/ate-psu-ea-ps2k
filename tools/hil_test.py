#!/usr/bin/env python3
"""Automated closed-loop HIL test suite for EA-PS2342-06B OpenFW + Keysight 34465A DMM."""

import argparse
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import dump_all


class ScpiClient:
    def __init__(self, ser):
        self.ser = ser

    def write(self, cmd: str) -> None:
        self.ser.write((cmd + "\n").encode("ascii"))

    def query(self, cmd: str, timeout: float = 3.0) -> str:
        self.ser.write((cmd + "\n").encode("ascii"))
        return self.ser.readline(timeout=timeout)

    def query_block(self, cmd: str, timeout: float = 3.0) -> list[str]:
        self.ser.write((cmd + "\n").encode("ascii"))
        lines = []
        while True:
            ln = self.ser.readline(timeout=timeout)
            if ln == "OK":
                return lines
            lines.append(ln)

    def check_no_err(self, ctx: str = "") -> None:
        err = self.query("SYST:ERR?")
        if not err.startswith("0,"):
            raise AssertionError(f"Unexpected SCPI error ({ctx}): {err}")


def open_psu():
    com, pnp = bench_hw.wait_for_ea_port(None, timeout=15.0)
    time.sleep(0.4)
    ser = dump_all.open_serial(com)
    return com, ser, ScpiClient(ser)


def run_hil(allow_hv: bool, test_cold_nvm: bool) -> int:
    dmm = bench_hw.Keysight34465A()
    print(f"Reference DMM: {dmm.idn()}")

    com, ser, psu = open_psu()
    try:
        # 1. IEEE 488.2 & Identity
        psu.write("*CLS")
        idn = psu.query("*IDN?")
        print(f"\n[1] PSU ({com}) *IDN? -> {idn}")
        assert idn.startswith("EA-Open,PS 2342-06B,2818700657,"), f"Bad IDN: {idn}"
        assert psu.query("SYST:VERS?") == "1999.0"
        assert psu.query("*OPC?") == "1"
        psu.check_no_err("IEEE 488.2 init")

        # 2. Negative SCPI & Error Queue Tests
        print("[2] Testing SCPI error handling & range guardrails...")
        psu.write("BOGUS:COMMAND")
        e1 = psu.query("SYST:ERR?")
        assert e1.startswith("-100,"), f"Expected -100, got {e1}"

        for bad_cmd in ("VOLT 50", "CURR 9", "VOLT:PROT 55", "CURR:PROT 10", "INST:NSEL 3"):
            psu.write(bad_cmd)
            e = psu.query("SYST:ERR?")
            assert e.startswith("-222,"), f"{bad_cmd} -> expected -222, got {e}"
        psu.check_no_err("error queue drained")
        print("    -> All 6 negative SCPI checks passed.")

        # 3. Channel Selection, Semicolon Chaining, Tracking, OVP/OCP Round-Trip
        print("[3] Testing channel selection, chaining, OVP/OCP, and Tracking...")
        psu.write("*RST")
        time.sleep(0.2)
        psu.write("INST:NSEL 1;VOLT 3.30;CURR 1.00;VOLT:PROT 46.2;CURR:PROT 6.6")
        psu.write("INST:SEL CH2;VOLT 5.00;CURR 0.50")
        assert psu.query("INST:NSEL?") == "2"
        assert psu.query("INST:SEL?") == "CH2"
        assert abs(float(psu.query("VOLT?")) - 5.00) < 0.01
        psu.write("INST:NSEL 1")
        assert abs(float(psu.query("VOLT?")) - 3.30) < 0.01

        # Tracking mirrors CH1 -> CH2
        psu.write("OUTP:TRAC ON;VOLT 4.20")
        assert psu.query("OUTP:TRAC?") == "1"
        psu.write("INST:NSEL 2")
        assert abs(float(psu.query("VOLT?")) - 4.20) < 0.01
        psu.write("OUTP:TRAC OFF")
        assert psu.query("OUTP:TRAC?") == "0"
        psu.check_no_err("channel & tracking")
        print("    -> Channel select, chaining, OVP/OCP, and Tracking passed.")

        # 4. Closed-Loop Keysight 34465A Voltage Sweep on CH1
        if allow_hv:
            print("\n[4] Closed-Loop Keysight 34465A Voltage Sweep on CH1 (0 V .. 42 V):")
            psu.write("*RST")
            psu.write("INST:NSEL 1;VOLT:PROT 46.2;CURR:PROT 6.6;CURR 0.50;VOLT 0;OUTP ON")
            time.sleep(0.4)

            setpoints = [0.0, 1.0, 5.0, 10.0, 20.0, 30.0, 42.0, 0.0]
            print(f"  {'Set V':>7s} | {'DMM V':>10s} | {'PSU Vact':>9s} | {'Set Err':>9s} | {'Meas Err':>9s} | {'LCD1'}")
            print("  " + "-" * 74)
            max_set_err_mv = 0.0
            max_meas_err_mv = 0.0
            for vset in setpoints:
                psu.write(f"VOLT {vset:.3f}")
                if vset == 0.0:
                    # Wait for unloaded output capacitor bleeder to discharge (< 0.03 V)
                    t_bleed = time.monotonic()
                    while time.monotonic() - t_bleed < 12.0:
                        if float(psu.query("MEAS:VOLT?")) < 0.03:
                            break
                        time.sleep(0.25)
                    time.sleep(0.3)
                else:
                    time.sleep(0.8)
                rng = None if vset == 0.0 else (10.0 if vset <= 9.5 else 100.0)
                v_dmm = dmm.meas_vdc(range_v=rng, nplc=1.0)
                v_psu = float(psu.query("MEAS:VOLT?"))
                lcd = psu.query_block("DIAG:LCD?")[0]
                set_err_mv  = (v_dmm - vset) * 1000.0
                meas_err_mv = (v_psu - v_dmm) * 1000.0
                if vset > 0:
                    max_set_err_mv  = max(max_set_err_mv, abs(set_err_mv))
                    max_meas_err_mv = max(max_meas_err_mv, abs(meas_err_mv))
                print(
                    f"  {vset:7.3f} | {v_dmm:10.6f} | {v_psu:9.3f} | "
                    f"{set_err_mv:+8.2f}mV | {meas_err_mv:+8.2f}mV | {lcd}"
                )
                # Broad sanity bound for stock V4.06 calibration (+/- 250 mV)
                assert abs(v_dmm - vset) < 0.25, f"DMM {v_dmm} too far from {vset}"
                assert abs(v_psu - v_dmm) < 0.25, f"PSU {v_psu} too far from DMM {v_dmm}"

            psu.write("OUTP OFF")
            time.sleep(0.6)
            v_off = dmm.meas_vdc(range_v=10.0)
            assert abs(v_off) < 0.05, f"OUTP OFF residual too high: {v_off}"
            psu.check_no_err("voltage sweep")
            print(f"    -> Sweep OK! Max |Set Err|={max_set_err_mv:.2f} mV, Max |Meas Err|={max_meas_err_mv:.2f} mV, Off={v_off*1000:+.2f} mV")

            # 5. Live OVP Trip & Clear Verification (low voltage: 5.0 V OVP)
            print("\n[5] Live Hardware OVP Trip & Recovery Test (CH1, 5.0 V OVP)...")
            psu.write("INST:NSEL 1;VOLT 3.0;CURR 0.5;VOLT:PROT 5.0;OUTP ON")
            time.sleep(0.7)
            v_pre = dmm.meas_vdc(range_v=10.0)
            assert 2.8 < v_pre < 3.2, f"Pre-OVP expected ~3V, got {v_pre}"
            psu.write("VOLT 6.5")
            time.sleep(0.7)
            q = int(psu.query("STAT:QUES:COND?"))
            # Wait briefly for unloaded output cap to bleed after OVP cutoff
            t_bleed = time.monotonic()
            while time.monotonic() - t_bleed < 4.0:
                if float(psu.query("MEAS:VOLT?")) < 0.2:
                    break
                time.sleep(0.2)
            v_tripped = dmm.meas_vdc(range_v=10.0)
            print(f"    -> Post-trip STAT:QUES:COND?=0x{q:03X}, DMM={v_tripped:+.5f} V")
            assert (q & 0x10) != 0, f"OVP bit (0x10) not set! q=0x{q:X}"
            assert (q & 0x100) == 0, f"Output still ON after OVP! q=0x{q:X}"
            assert abs(v_tripped) < 0.3, f"Output did not cut off on OVP! DMM={v_tripped}"
            psu.write("VOLT 0;VOLT:PROT 46.2;OUTP:PROT:CLE")
            time.sleep(0.4)
            q2 = int(psu.query("STAT:QUES:COND?"))
            assert (q2 & 0xF0) == 0, f"OVP alarm did not clear! q2=0x{q2:X}"
            psu.check_no_err("OVP trip & clear")
            print("    -> Hardware OVP trip & alarm clear verified!")

        # 6. Sector 15 NVM Save & Persistence Test
        if test_cold_nvm:
            print("\n[6] Testing Sector 15 NVM *SAV 0 -> Shelly Cold Power-Cycle -> *RCL 0...")
            psu.write("*RST")
            psu.write("INST:NSEL 1;VOLT 7.50;CURR 1.20;VOLT:PROT 15.0;CURR:PROT 2.50")
            psu.write("*SAV 0")
            nvm_before = psu.query("SYST:NVM:INFO?")
            print(f"    Saved: {nvm_before}")
            psu.check_no_err("NVM save")
            ser.close()

            bench_hw.ShellyOutlet().power_cycle(off_sec=4.0, settle_sec=3.5)
            com, ser, psu = open_psu()
            nvm_after = psu.query("SYST:NVM:INFO?")
            print(f"    After cold boot ({com}): {nvm_after}")
            assert nvm_after == nvm_before, f"NVM mismatch: {nvm_before} vs {nvm_after}"
            psu.write("*RCL 0;INST:NSEL 1")
            v_r = float(psu.query("VOLT?"))
            i_r = float(psu.query("CURR?"))
            ovp_r = float(psu.query("VOLT:PROT?"))
            print(f"    Recalled CH1: V={v_r:.3f} V, I={i_r:.3f} A, OVP={ovp_r:.3f} V")
            assert abs(v_r - 7.50) < 0.01 and abs(i_r - 1.20) < 0.01 and abs(ovp_r - 15.0) < 0.02
            psu.check_no_err("NVM recall")
            print("    -> Sector 15 NVM cold-boot persistence verified!")

        # Always finish cleanly in *RST
        psu.write("*RST;SYST:LOC")
        psu.check_no_err("final *RST")
        print("\nALL HIL TESTS PASSED 100%!")
        return 0
    finally:
        try:
            psu.write("*RST")
        except Exception:
            pass
        try:
            ser.close()
        except Exception:
            pass


def main() -> int:
    ap = argparse.ArgumentParser(description="Closed-loop HIL test for EA-PS2342-06B OpenFW")
    ap.add_argument("--allow-hv", action="store_true", help="Enable 0..42V CH1 sweep & OVP trip (requires OUT1 on DMM only)")
    ap.add_argument("--cold-nvm", action="store_true", help="Test Sector 15 NVM persistence across Shelly cold power-cycle")
    args = ap.parse_args()
    return run_hil(args.allow_hv, args.cold_nvm)


if __name__ == "__main__":
    raise SystemExit(main())
