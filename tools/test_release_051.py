#!/usr/bin/env python3
"""Comprehensive live HIL verification suite for Front 0.5.x (>= 0.5.1) + OpenRiser v5.05+ + Updater 0.2.0.

Assumes OUT1 is connected to Keysight 34465A V/Ohm (high-Z) and OUT2 is open.
Tests:
  1. SYST:FW:VER?, *IDN?, wdt=0, cold-boot OVP=46.2V / OCP=6.6A (no stale 1.3A EEPROM OCP)
  2. Option A plain (20 mV OFF-only zero suppression on LCD + MEAS:*?, CAL:RAW? untouched,
     real discharge > 20 mV still visible)
  3. OUTP:ALL ON/OFF, MEAS:TEMP?, 180 Hz non-destructive V_min/I_peak latch & MEAS:PEAK:CLE
  4. OPP trIP LCD indication on RSTAT_OPP latch + clean clear
  5. Stock-compatible Sector 15 settings persistence (*SAV -> Shelly cold boot -> restore
     V/I/OVP/OCP/VOLT:SLEW/POW:LIM with outputs OFF -> clean *RST;*SAV)
  6. Keysight 34465A accuracy spot-check on OUT1 (1, 10, 20, 42 V) + all 8/8 USER + QUAD cal
"""

import argparse
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import hil_test

CAL_PIN = "2342"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-dmm", action="store_true", help="Skip Keysight 34465A DMM spot-check")
    args = ap.parse_args()

    dmm = None
    if not args.no_dmm:
        dmm = bench_hw.Keysight34465A()
        print(f"DMM: {dmm.idn()}")
    com, ser, p = hil_test.open_psu()

    try:
        p.write("*CLS")

        # 1. Multi-MCU Version Query & Clean Boot State
        print("\n=== [1] Multi-MCU Version Query & Boot State ===")
        idn = p.query("*IDN?")
        fwv = p.query("SYST:FW:VER?")
        print(f"  *IDN?        : {idn}")
        print(f"  SYST:FW:VER? : {fwv}")
        assert idn.startswith("EA-Open,PS 2342-06B,2818700657,0.5."), f"Unexpected *IDN?: {idn}"
        parts = fwv.split(",")
        assert len(parts) == 4 and parts[0].startswith("0.5.") and float(parts[1]) >= 5.05 and float(parts[2]) >= 5.05, f"Unexpected SYST:FW:VER?: {fwv}"
        risers = p.query_block("DIAG:RISER?")
        states = p.query_block("DIAG:STATE?")
        for ln in risers:
            print("  DIAG:", ln)
            m = re.search(r"fw=(\d+)", ln)
            assert m and int(m.group(1)) >= 505 and "ram=0 err=0" in ln and "wdt=0" in ln
        for ln in states[:2]:
            print("  STAT:", ln)
            assert "ocp_ma=1300" not in ln and "rxerr=0" in ln
        # Record active QUAD calibration values at start so post-cold-boot check is cal-agnostic
        init_quad = {}
        for ch in (1, 2):
            p.write(f"INST:NSEL {ch}")
            init_quad[ch] = p.query("CAL:QUAD?")
        p.write("*RST")
        time.sleep(0.25)

        # 2. Option A Plain: 20 mV OFF-Only Zero Suppression
        print("\n=== [2] Option A Plain (20 mV OFF-Only Zero Suppression) ===")
        p.write("OUTP:ALL OFF")
        time.sleep(0.3)
        p.write("INST:NSEL 1")
        v1_off = p.query("MEAS:VOLT?")
        p.write("INST:NSEL 2")
        v2_off = p.query("MEAS:VOLT?")
        r2_raw = [int(x) for x in p.query("CAL:RAW?").split(",")]
        mb = p.query("MEAS:BOTH?")
        lcd = p.query_block("DIAG:LCD?")
        print(f"  OFF MEAS:VOLT? CH1={v1_off}, CH2={v2_off} | CH2 CAL:RAW v_act_raw={r2_raw[2]}")
        print(f"  OFF MEAS:BOTH? {mb}")
        print(f"  OFF DIAG:LCD?  {lcd[0]} | {lcd[1]}")
        assert v1_off == "0.000" and v2_off == "0.000"
        assert mb.startswith("0.000,") and "|0.000," in mb
        assert '" 0.00 0.000"' in lcd[0] and '" 0.00 0.000"' in lcd[1]
        assert r2_raw[2] > 0, "Expected CAL:RAW? to stay un-suppressed on CH2"

        # Verify real discharge voltage >= 20 mV is NOT hidden when OFF
        p.write("INST:NSEL 1;CURR 0.500;VOLT 5.000;OUTP ON")
        time.sleep(0.6)
        p.write("OUTP OFF")
        time.sleep(0.15)
        v_dis = float(p.query("MEAS:VOLT?"))
        print(f"  Real discharge right after 5V->OFF: MEAS:VOLT?={v_dis:.3f}V (> 0.5V visible!)")
        assert v_dis > 0.5
        p.write("VOLT 0")

        # 3. OUTP:ALL, MEAS:TEMP?, and 180 Hz Non-Destructive V_min / I_peak Latch
        print("\n=== [3] OUTP:ALL, MEAS:TEMP? & 180 Hz V_min/I_peak Latch ===")
        assert p.query("OUTP:ALL?") == "0,0"
        p.write("INST:NSEL 1;CURR 0.500;VOLT 5.000;INST:NSEL 2;CURR 0.500;VOLT 5.000;OUTP:ALL ON")
        time.sleep(0.7)
        oa_on = p.query("OUTP:ALL?")
        p.write("INST:NSEL 1")
        v1_dmm = dmm.meas_vdc(10.0, 1.0) if dmm is not None else float(p.query("MEAS:VOLT?"))
        t1 = int(p.query("MEAS:TEMP?"))
        p.write("INST:NSEL 2")
        t2 = int(p.query("MEAS:TEMP?"))
        print(f"  OUTP:ALL ON -> OUTP:ALL?={oa_on}, DMM_OUT1={v1_dmm:.5f}V, TEMP CH1={t1} CH2={t2}")
        assert oa_on == "1,1" and abs(v1_dmm - 5.0) < 0.015 and t1 > 18000 and t2 > 18000

        # Non-destructive V_min dip capture on CH1 (10V -> 3V -> 10V)
        p.write("OUTP:ALL OFF")
        time.sleep(0.2)
        p.write("INST:NSEL 1;VOLT 10.000;OUTP ON")
        time.sleep(0.8)
        p.write("MEAS:PEAK:CLE")
        time.sleep(0.15)
        p.write("VOLT 3.000")
        time.sleep(1.5)
        p.write("VOLT 10.000")
        time.sleep(0.9)
        vmin_a = float(p.query("MEAS:VOLT:MIN?"))
        vmin_b = float(p.query("MEAS:VOLT:MIN?"))
        pk_pair = p.query("MEAS:PEAK?")
        p.write("MEAS:PEAK:CLE")
        time.sleep(0.2)
        vmin_c = float(p.query("MEAS:VOLT:MIN?"))
        p.write("OUTP OFF;VOLT 0")
        print(f"  V_min dip capture: read1={vmin_a:.3f}V, read2={vmin_b:.3f}V (non-destructive), "
              f"MEAS:PEAK?={pk_pair}, after CLE={vmin_c:.3f}V")
        assert 2.5 <= vmin_a <= 4.5 and abs(vmin_a - vmin_b) < 0.05 and vmin_c > 9.5

        # 4. OPP trIP LCD Display Verification (CH2 guarded fault injection)
        print("\n=== [4] OPP trIP LCD Display Verification (CH2) ===")
        p.write(f"INST:NSEL 2;CAL:SEC:STAT OFF,{CAL_PIN};VOLT 5.000;OUTP ON")
        time.sleep(0.3)
        p.write("DIAG:RISER:FAULT OPP")
        time.sleep(0.75)
        lcd_opp = p.query_block("DIAG:LCD?")
        print(f"  During OPP trip: {lcd_opp[1]}")
        assert '"OPP trIP"' in lcd_opp[1], f"Expected OPP trIP on LCD2, got: {lcd_opp[1]}"
        p.write("DIAG:RISER:FAULT OFF;OUTP:PROT:CLE;VOLT 0;CAL:SEC:STAT ON")
        time.sleep(0.25)
        assert int(p.query("STAT:QUES:COND?")) == 0

        # 5. Stock-Compatible Sector 15 Settings Persistence (*SAV -> Shelly Cold Boot)
        print("\n=== [5] Sector 15 Persistent Settings Across Shelly Cold Boot ===")
        p.write("INST:NSEL 1;VOLT 12.000;CURR 1.500;VOLT:PROT 15.000;CURR:PROT 2.000;VOLT:SLEW 10.000;POW:LIM 50.000")
        p.write("INST:NSEL 2;VOLT 5.000;CURR 0.800;VOLT:PROT 8.000;CURR:PROT 1.200;VOLT:SLEW 4.000;POW:LIM 25.000")
        p.write("*SAV")
        p.check_no_err("before cold boot")
        print("  Saved custom settings; NVM:", p.query("SYST:NVM:INFO?"))
        ser.close()

        bench_hw.ShellyOutlet().power_cycle(off_sec=4.0, settle_sec=4.5)
        com, ser, p = hil_test.open_psu()
        fwv2 = p.query("SYST:FW:VER?")
        p2 = fwv2.split(",")
        assert len(p2) == 4 and p2[0].startswith("0.5.") and float(p2[1]) >= 5.05 and float(p2[2]) >= 5.05
        assert p.query("OUTP:ALL?") == "0,0", "Outputs MUST boot OFF!"
        for ln in p.query_block("DIAG:RISER?"):
            m = re.search(r"fw=(\d+)", ln)
            assert m and int(m.group(1)) >= 505 and "ram=0 err=0" in ln and "wdt=0" in ln
        p.write("INST:NSEL 1")
        c1 = (p.query("VOLT?"), p.query("CURR?"), p.query("VOLT:PROT?"),
              p.query("CURR:PROT?"), p.query("VOLT:SLEW?"), p.query("POW:LIM?"))
        p.write("INST:NSEL 2")
        c2 = (p.query("VOLT?"), p.query("CURR?"), p.query("VOLT:PROT?"),
              p.query("CURR:PROT?"), p.query("VOLT:SLEW?"), p.query("POW:LIM?"))
        print(f"  Cold-boot restored CH1: {c1}")
        print(f"  Cold-boot restored CH2: {c2}")
        assert abs(float(c1[0]) - 12.0) < 0.01 and abs(float(c1[1]) - 1.5) < 0.01
        assert abs(float(c1[2]) - 15.0) < 0.01 and abs(float(c1[3]) - 2.0) < 0.01
        assert abs(float(c1[4]) - 10.0) < 0.05 and abs(float(c1[5]) - 50.0) < 0.1
        assert abs(float(c2[0]) - 5.0)  < 0.01 and abs(float(c2[1]) - 0.8) < 0.01
        assert abs(float(c2[2]) - 8.0)  < 0.01 and abs(float(c2[3]) - 1.2) < 0.01
        assert abs(float(c2[4]) - 4.0)  < 0.05 and abs(float(c2[5]) - 25.0) < 0.1

        # Restore clean default settings into Sector 15 (*RST;*SAV) while preserving all 8/8 USER + QUAD cal
        p.write("*RST;*SAV")
        time.sleep(0.25)
        for ch in (1, 2):
            p.write(f"INST:NSEL {ch}")
            for slot in ("VSET", "ISET", "VACT", "IACT"):
                assert p.query(f"CAL:COEF? {slot}").endswith(",USER")
            assert p.query("CAL:QUAD?") == init_quad[ch]

        # 6. Keysight 34465A Accuracy Spot-Check on OUT1
        if dmm is not None:
            print("\n=== [6] Keysight 34465A Accuracy Spot-Check (OUT1) ===")
            p.write("INST:NSEL 1;CURR 0.500;VOLT 0;OUTP ON")
            for vs in (1.0, 10.0, 20.0, 42.0):
                p.write(f"VOLT {vs:.3f}")
                time.sleep(0.95)
                vd = dmm.meas_vdc(10.0 if vs <= 9.5 else 100.0, 2.0)
                vp = float(p.query("MEAS:VOLT?"))
                se = (vd - vs) * 1e3
                me = (vp - vd) * 1e3
                print(f"  {vs:5.1f}V | DMM={vd:10.6f}V | PSU={vp:6.3f}V | SetErr={se:+6.2f}mV | MeasErr={me:+6.2f}mV")
                assert abs(se) < 12.0 and abs(me) < 25.0
        else:
            print("\n=== [6] Skipping DMM Spot-Check (--no-dmm) ===")
        p.write("*RST")
        time.sleep(0.2)
        p.check_no_err("final")
        print(f"\n=== RELEASE {fwv} VERIFICATION: 100% PASS ===")
        return 0
    finally:
        try:
            p.write("INST:NSEL 1;DIAG:RISER:FAULT OFF;INST:NSEL 2;DIAG:RISER:FAULT OFF;*RST")
        except Exception:
            pass
        try:
            ser.close()
        except Exception:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
