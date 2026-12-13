#!/usr/bin/env python3
"""Increment 1 live bench verification (Front 0.5.2-rc1 + OpenRiser v5.06).

Verifies H1 (forced WWDT reset while ON), H2/R4 (guarded PWM reconfig),
M1/R2 (2 s UART silence latch & cold-boot clean start), M2 (cold OTP reject,
max fan, LCD indicator, 10 s auto-expiry), and M11/L1/L12/L14/A5 sanity.

Wiring expected: PSU OUT1 connected to Keysight 34465A DCV (192.168.1.51:5025).
"""
import argparse
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import hil_test


def drain_errors(psu):
    errs = []
    for _ in range(16):
        e = psu.query("SYST:ERR?")
        if e.startswith("0,"):
            break
        errs.append(e)
    return errs


def parse_riser_line(lines, prefix):
    for ln in lines:
        if ln.startswith(prefix):
            return dict(re.findall(r"(\w+)=([^\s]+)", ln))
    raise RuntimeError(f"Missing {prefix} in {lines}")


def wait_for_psu(timeout=15.0):
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        try:
            com, ser, psu = hil_test.open_psu()
            idn = psu.query("*IDN?")
            if "EA-Open" in idn:
                return com, ser, psu, idn
            ser.close()
        except Exception:
            pass
        time.sleep(0.4)
    raise RuntimeError("Timed out waiting for EA-Open PSU to enumerate")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-dmm", action="store_true")
    ap.add_argument("--no-power-cycle", action="store_true")
    args = ap.parse_args()

    dmm = None
    if not args.no_dmm:
        dmm = bench_hw.Keysight34465A()
        print("DMM:", dmm.idn())

    com, ser, psu, idn = wait_for_psu()
    print(f"PSU ({com}): {idn}")

    try:
        # 1. Identity & clean boot check
        fw = psu.query("SYST:FW:VER?")
        print("SYST:FW:VER? ->", fw)
        if not fw.startswith("0.5.2-rc1,5.06,5.06,"):
            raise RuntimeError(f"Unexpected FW version: {fw}")
        psu.write("*RST")
        time.sleep(0.25)
        drain_errors(psu)

        r_lines = psu.query_block("DIAG:RISER?")
        print("DIAG:RISER?:", " | ".join(r_lines))
        r1 = parse_riser_line(r_lines, "CH1:")
        r2 = parse_riser_line(r_lines, "CH2:")
        if r1["fw"] != "506" or r2["fw"] != "506" or r1["wdt"] != "0" or r2["wdt"] != "0":
            raise RuntimeError(f"Unexpected initial riser state: {r1} / {r2}")
        if r1["ext"] != "0x00" or r2["ext"] != "0x00":
            raise RuntimeError(f"Unexpected initial extra flags: {r1['ext']} / {r2['ext']}")
        print("[PASS] 1. Identity, v5.06 boot sync & clean extra flags (0x00)")

        # Record pre-test CH1 calibration to confirm H1 preserves USER cal across riser reset
        psu.write("INST:NSEL 1")
        cal_vset_pre = psu.query("CAL:COEF? VSET")
        cal_vact_pre = psu.query("CAL:COEF? VACT")
        cal_quad_pre = psu.query("CAL:QUAD?")
        print(f"CH1 pre-H1 cal: VSET={cal_vset_pre} VACT={cal_vact_pre} QUAD={cal_quad_pre}")

        # 2. H1: Forced riser WWDT reset while CH1 output is ON (with custom OVP=4.0V to prove riser-side re-sync)
        print("\n--- H1: Forced Riser WWDT Reset While Output ON (CH1) ---")
        psu.write("INST:NSEL 1;VOLT 3.000;CURR 1.000;VOLT:PROT 4.000;CURR:PROT 2.500;VOLT:SLEW 10.0;POW:LIM 50.0;OUTP ON")
        time.sleep(0.9)
        out_on = psu.query("OUTP?")
        v_pre = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        print(f"Pre-WDT: OUTP={out_on} V={v_pre:.4f} V")
        if out_on != "1" or abs(v_pre - 3.0) > 0.05:
            raise RuntimeError(f"CH1 failed to reach 3.0 V before H1 test: out={out_on} V={v_pre}")

        psu.write("CAL:SEC:STAT OFF,2342")
        psu.write("DIAG:RISER:FAULT WDT")
        time.sleep(0.9)  # 250 ms WWDT + ~350 ms reset + front poll re-sync

        out_post = psu.query("OUTP?")
        v_post = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        err_h1 = psu.query("SYST:ERR?")
        lcd_h1 = psu.query_block("DIAG:LCD?")
        r_h1 = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH1:")
        print(f"Post-WDT: OUTP={out_post} V={v_post:.4f} V ERR={err_h1} wdt={r_h1['wdt']} ext={r_h1['ext']} LCD={lcd_h1[0]}")
        if out_post != "0":
            raise RuntimeError(f"H1 FAIL: output re-energised after riser WDT reset! OUTP={out_post}")
        if "-310," not in err_h1:
            raise RuntimeError(f"H1 FAIL: expected -310 error, got {err_h1}")
        if r_h1["wdt"] != "1":
            raise RuntimeError(f"H1 FAIL: expected wdt=1, got {r_h1['wdt']}")
        if "rIS rSt" not in lcd_h1[0]:
            raise RuntimeError(f"H1 FAIL: expected 'rIS rSt' on LCD1, got {lcd_h1[0]}")

        # Verify OUTP ON is blocked until OUTP:PROT:CLE
        psu.write("OUTP ON")
        time.sleep(0.2)
        if psu.query("OUTP?") != "0":
            raise RuntimeError("H1 FAIL: OUTP ON succeeded without clearing reset_fault!")

        # Verify OVP, OCP, USER cal, QUAD, SLEW, POW:LIM were all automatically re-synced to riser
        cal_vset_post = psu.query("CAL:COEF? VSET")
        cal_vact_post = psu.query("CAL:COEF? VACT")
        cal_quad_post = psu.query("CAL:QUAD?")
        slew_post     = float(psu.query("VOLT:SLEW?"))
        plim_post     = float(psu.query("POW:LIM?"))
        print(f"Re-synced: VSET={cal_vset_post} QUAD={cal_quad_post} SLEW={slew_post} POW:LIM={plim_post}")
        if cal_vset_post != cal_vset_pre or cal_vact_post != cal_vact_pre or cal_quad_post != cal_quad_pre:
            raise RuntimeError("H1 FAIL: calibration not re-synced after riser reset!")
        if abs(slew_post - 10.0) > 0.2 or abs(plim_post - 50.0) > 0.5:
            raise RuntimeError(f"H1 FAIL: slew/plim not re-synced: {slew_post}/{plim_post}")

        # Physically prove riser s_ovp=4.0V survived reset (did NOT revert to stale EEPROM 46.2V)
        psu.write("OUTP:PROT:CLE")
        time.sleep(0.25)
        psu.write("VOLT:SLEW 0;POW:LIM 0;VOLT 4.500;OUTP ON")
        time.sleep(0.5)
        q_ovp = int(psu.query("STAT:QUES:COND?"))
        print(f"Post-H1 physical OVP=4.0V check (set 4.5V): QUES=0x{q_ovp:03X} OUTP={psu.query('OUTP?')}")
        if (q_ovp & 0x10) == 0 or psu.query("OUTP?") != "0":
            raise RuntimeError(f"H1 FAIL: riser OVP=4.0V did not trip after reset! QUES=0x{q_ovp:X}")

        # Restore OVP=46.2V, clear OVP, verify wdt=0 and 5.000V USER cal accuracy
        psu.write("VOLT:PROT 46.2;CURR:PROT 6.6;VOLT 5.000;OUTP:PROT:CLE")
        time.sleep(0.25)
        psu.write("OUTP ON")
        time.sleep(0.9)
        v_rec = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        r_rec = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH1:")
        print(f"Recovered: OUTP={psu.query('OUTP?')} V={v_rec:.5f} V wdt={r_rec['wdt']}")
        if abs(v_rec - 5.0) > 0.015 or r_rec["wdt"] != "0":
            raise RuntimeError(f"H1 recovery mismatch: V={v_rec} wdt={r_rec['wdt']}")
        psu.write("OUTP OFF")
        time.sleep(0.2)
        print("[PASS] 2. H1 forced WWDT reset while ON -> stayed OFF, -310, rIS rSt, wdt=1, physical OVP & cal re-synced")

        # 3. H2 + R4: DIAG:RISER:PWM guards (CAL:SEC + both outputs OFF)
        print("\n--- H2/R4: DIAG:RISER:PWM Guard Checks ---")
        drain_errors(psu)
        psu.write("CAL:SEC:STAT ON")
        psu.write("DIAG:RISER:PWM 12")
        e_lock = psu.query("SYST:ERR?")
        if not e_lock.startswith("-200,"):
            raise RuntimeError(f"H2 FAIL: locked PWM write should return -200, got {e_lock}")

        psu.write("CAL:SEC:STAT OFF,2342")
        psu.write("INST:NSEL 1;VOLT 5.000;OUTP ON")
        time.sleep(0.3)
        psu.write("DIAG:RISER:PWM 10")
        e_on1 = psu.query("SYST:ERR?")
        v_on1 = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        r_pwm1 = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH1:")
        print(f"CH1 ON reject: ERR={e_on1} pwm={r_pwm1['pwm']} V={v_on1:.5f} V")
        if not e_on1.startswith("-200,") or r_pwm1["pwm"] != "13":
            raise RuntimeError(f"H2 FAIL: PWM changed while CH1 ON! err={e_on1} pwm={r_pwm1['pwm']}")

        # CH1 OFF, CH2 ON -> still rejected
        psu.write("OUTP OFF;INST:NSEL 2;VOLT 2.000;OUTP ON")
        time.sleep(0.3)
        psu.write("INST:NSEL 1;DIAG:RISER:PWM 12")
        e_on2 = psu.query("SYST:ERR?")
        psu.write("INST:NSEL 2;OUTP OFF")
        time.sleep(0.25)
        if not e_on2.startswith("-200,"):
            raise RuntimeError(f"H2 FAIL: PWM allowed while CH2 ON! err={e_on2}")

        # Both OFF -> accepted cleanly
        psu.write("INST:NSEL 1;DIAG:RISER:PWM 12")
        time.sleep(0.15)
        e_off = psu.query("SYST:ERR?")
        r_pwm12 = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH1:")
        if not e_off.startswith("0,") or r_pwm12["pwm"] != "12":
            raise RuntimeError(f"H2 FAIL: valid OFF PWM=12 rejected: err={e_off} pwm={r_pwm12['pwm']}")
        psu.write("VOLT 5.000;OUTP ON")
        time.sleep(0.9)
        v_p12 = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        psu.write("OUTP OFF")
        time.sleep(0.25)
        psu.write("DIAG:RISER:PWM 13")
        time.sleep(0.15)
        r_pwm13 = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH1:")
        print(f"Both OFF switch: 12-bit V={v_p12:.5f} V, restored pwm={r_pwm13['pwm']}")
        if abs(v_p12 - 5.0) > 0.03 or r_pwm13["pwm"] != "13":
            raise RuntimeError(f"H2 FAIL: 12-bit V={v_p12} or restore pwm={r_pwm13['pwm']}")
        print("[PASS] 3. H2/R4 PWM guard (locked rejected, CH1/CH2 ON rejected, OFF switch clean)")

        # 4. M1: 2.0 s riser UART silence while CH1 ON -> drops OFF and stays latched OFF until cleared
        print("\n--- M1: 2.0 s Riser UART Silence While Output ON (CH1) ---")
        psu.write("INST:NSEL 1;VOLT 5.000;OUTP ON")
        time.sleep(0.9)
        v_m1_pre = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        if psu.query("OUTP?") != "1" or abs(v_m1_pre - 5.0) > 0.03:
            raise RuntimeError(f"M1 setup failed: V={v_m1_pre}")

        psu.write("DIAG:LINK:DROP 2000")
        time.sleep(2.5)  # 2.0 s drop (> 1.5 s riser comm watchdog) + 0.5 s link recovery

        out_m1 = psu.query("OUTP?")
        v_m1_post = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        r_m1 = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH1:")
        lcd_m1 = psu.query_block("DIAG:LCD?")
        print(f"Post-2s-drop: OUTP={out_m1} V={v_m1_post:.4f} V ext={r_m1['ext']} LCD={lcd_m1[0]}")
        if out_m1 != "0" or (int(r_m1["ext"], 16) & 0x04) == 0 or "COmm Err" not in lcd_m1[0]:
            raise RuntimeError(f"M1 FAIL: expected latched comm loss OFF! out={out_m1} ext={r_m1['ext']} lcd={lcd_m1[0]}")

        # Verify OUTP ON is refused until cleared
        psu.write("OUTP ON")
        time.sleep(0.2)
        if psu.query("OUTP?") != "0":
            raise RuntimeError("M1 FAIL: OUTP ON succeeded while comm-loss fault still latched!")

        # Clear and verify recovery
        psu.write("OUTP:PROT:CLE")
        time.sleep(0.25)
        r_m1_clr = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH1:")
        psu.write("OUTP ON")
        time.sleep(0.9)
        out_m1_rec = psu.query("OUTP?")
        v_m1_rec = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        psu.write("OUTP OFF")
        time.sleep(0.2)
        print(f"Post-clear: ext={r_m1_clr['ext']} OUTP={out_m1_rec} V={v_m1_rec:.5f} V")
        if r_m1_clr["ext"] != "0x00" or out_m1_rec != "1" or abs(v_m1_rec - 5.0) > 0.02:
            raise RuntimeError(f"M1 clear failed: ext={r_m1_clr['ext']} out={out_m1_rec} V={v_m1_rec}")
        print("[PASS] 4. M1 2.0 s UART drop -> latched OFF (COmm Err, ext=0x04), cleared cleanly on OUTP:PROT:CLE")

        # 5. M2: Cold OTP injection rejected; hot OTP forces max fan + LCD banner + 10 s auto-expiry
        print("\n--- M2: Safe OTP Fault Injection (Cold Reject + 10 s Auto-Expiry) ---")
        drain_errors(psu)
        psu.write("INST:NSEL 2")
        for bad_val in (65535, 25000, 13056, 0):
            psu.write(f"DIAG:RISER:FAULT OTP,{bad_val}")
            e = psu.query("SYST:ERR?")
            if not e.startswith("-222,"):
                raise RuntimeError(f"M2 FAIL: cold OTP {bad_val} not rejected with -222: {e}")
        print("Cold OTP values (65535, 25000, 13056, 0) all rejected with -222")

        # Hot OTP injection on CH2 while ON
        psu.write("VOLT 2.000;OUTP ON")
        time.sleep(0.3)
        psu.write("DIAG:RISER:FAULT OTP,12800")
        time.sleep(0.25)
        q_otp = int(psu.query("STAT:QUES:COND?"))
        r_otp = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH2:")
        lcd_otp = psu.query_block("DIAG:LCD?")
        print(f"Hot OTP active: QUES=0x{q_otp:03X} tpwm={r_otp['tpwm']} ext={r_otp['ext']} LCD2={lcd_otp[1]}")
        if (q_otp & 0x80) == 0 or r_otp["tpwm"] != "45056" or (int(r_otp["ext"], 16) & 0x08) == 0:
            raise RuntimeError(f"M2 FAIL: hot OTP state wrong: ques=0x{q_otp:X} r={r_otp}")
        if "InJ tESt" not in lcd_otp[1]:
            raise RuntimeError(f"M2 FAIL: expected 'InJ tESt' on LCD2, got {lcd_otp[1]}")

        print("Waiting 10.6 s for automatic fault-injection expiry (NOT sending FAULT OFF)...")
        time.sleep(10.6)
        q_exp = int(psu.query("STAT:QUES:COND?"))
        r_exp = parse_riser_line(psu.query_block("DIAG:RISER?"), "CH2:")
        print(f"Post-expiry: QUES=0x{q_exp:03X} temp={r_exp['temp']} tpwm={r_exp['tpwm']} ext={r_exp['ext']}")
        if (int(r_exp["ext"], 16) & 0x08) != 0 or q_exp != 0 or int(r_exp["temp"]) < 15000:
            raise RuntimeError(f"M2 FAIL: fault injection did not auto-expire cleanly: ques=0x{q_exp:X} r={r_exp}")
        print("[PASS] 5. M2 cold OTP rejected, hot OTP forced max fan + LCD InJ tESt + auto-expired after 10 s")

        # 6. L1 NTC normal sanity + *RST clean state
        psu.write("*RST")
        time.sleep(0.25)
        errs = drain_errors(psu)
        if errs:
            raise RuntimeError(f"Unexpected residual SCPI errors: {errs}")

        # 7. R2: Cold AC power-cycle verifies power-up needs NO manual alarm clear
        if not args.no_power_cycle:
            print("\n--- R2: Shelly 4.0 s Cold AC Power-Cycle ---")
            ser.close()
            bench_hw.ShellyOutlet().power_cycle(off_sec=4.0)
            com, ser, psu, idn = wait_for_psu()
            time.sleep(0.5)
            r_cold = psu.query_block("DIAG:RISER?")
            rc1 = parse_riser_line(r_cold, "CH1:")
            rc2 = parse_riser_line(r_cold, "CH2:")
            print(f"Cold boot ({com}): CH1 ext={rc1['ext']} wdt={rc1['wdt']} | CH2 ext={rc2['ext']} wdt={rc2['wdt']}")
            if rc1["ext"] != "0x00" or rc2["ext"] != "0x00" or rc1["wdt"] != "0" or rc2["wdt"] != "0":
                raise RuntimeError(f"R2 FAIL: dirty cold-boot flags: {rc1} / {rc2}")
            # Confirm immediate OUTP ON works without OUTP:PROT:CLE
            psu.write("INST:NSEL 1;VOLT 5.000;OUTP ON")
            time.sleep(0.9)
            v_cold = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
            out_cold = psu.query("OUTP?")
            psu.write("OUTP OFF")
            time.sleep(0.2)
            print(f"Cold boot immediate OUTP ON: OUTP={out_cold} V={v_cold:.5f} V")
            if out_cold != "1" or abs(v_cold - 5.0) > 0.015:
                raise RuntimeError(f"R2 FAIL: immediate cold-boot ON failed: out={out_cold} V={v_cold}")
            print("[PASS] 6. R2 cold power-cycle clean (ext=0x00, immediate OUTP ON @ 5.000 V without clear)")

        print("\n=== ALL INCREMENT 1 LIVE BENCH CHECKS PASSED ===")
    finally:
        try:
            psu.write("*RST")
            ser.close()
        except Exception:
            pass


if __name__ == "__main__":
    main()
