#!/usr/bin/env python3
"""Automated live bench verification suite for Phase R3 (OpenRiser v5.04 / Front 0.4.3-r3).

Tests on live silicon (respecting CH1 10A DCI <= 2.0V wiring safety):
  1. Boot sanity, fw=504, rxerr=0, 8/8 USER calibrations intact
  2. Programmable voltage slew-rate soft-start & instant OFF safety (open CH2)
  3. Critically damped constant-power foldback (live CH1 10A DCI on Keysight 34465A)
  4. Exact 500 ms OPP debounce, latch, live-gate clear refusal, and clean clear (guarded injection)
  5. Exact OTP hysteresis (0x3300 trip / 0x3A00 clear) & PIO0_13 thermal PWM curve (guarded injection)
  6. *RST cleanup & Shelly cold power-cycle persistence check
"""

import argparse
import re
import socket
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import hil_test

CAL_PIN = "2342"


def dmm_meas_idc(dmm: bench_hw.Keysight34465A, nplc: float = 1.0) -> float:
    with socket.create_connection((dmm.ip, dmm.port), timeout=5.0) as s:
        s.settimeout(6.0)
        s.sendall(f"CONF:CURR:DC 10\nCURR:DC:NPLC {nplc}\nREAD?\n".encode("ascii"))
        return float(s.recv(1024).decode("ascii", errors="replace").strip())


def parse_kv(line: str) -> dict[str, str]:
    return dict(re.findall(r"([a-zA-Z0-9_]+)=([^\s]+)", line))


def main() -> int:
    ap = argparse.ArgumentParser(description="Phase R3 (OpenRiser v5.04) automated live verification")
    ap.add_argument("--no-cold", action="store_true", help="Skip final Shelly cold power-cycle check")
    args = ap.parse_args()

    dmm = bench_hw.Keysight34465A()
    print(f"DMM: {dmm.idn()}")
    com, ser, p = hil_test.open_psu()

    try:
        p.write("*CLS;*RST")
        time.sleep(0.35)

        # 1. Identity, Riser v5.04, 8/8 USER Cal
        print("\n=== [1] Boot, Riser v5.04 & Legacy NVM Check ===")
        idn = p.query("*IDN?")
        print("  IDN :", idn)
        assert "0.4.3-r3" in idn or "0.5." in idn, f"Unexpected IDN: {idn}"
        risers = p.query_block("DIAG:RISER?")
        states = p.query_block("DIAG:STATE?")
        for ln in risers:
            print("  DIAG:", ln)
            m = __import__("re").search(r"fw=(\d+)", ln)
            assert m and int(m.group(1)) >= 504 and "err=0" in ln, f"Unexpected riser: {ln}"
        for ln in states[:2]:
            print("  STAT:", ln)
            assert "rxerr=0" in ln
        for ch in (1, 2):
            p.write(f"INST:NSEL {ch}")
            for slot in ("VSET", "ISET", "VACT", "IACT"):
                assert p.query(f"CAL:COEF? {slot}").endswith(",USER"), f"CH{ch} {slot} lost USER"
            assert p.query("CAL:QUAD?") == "0,0"
            assert p.query("VOLT:SLEW?") == "0.000"
            assert p.query("POW:LIM?") == "0.000"
        p.check_no_err("boot sanity")

        # 2. Programmable Voltage Slew-Rate Soft-Start (Open CH2)
        print("\n=== [2] Programmable Voltage Slew-Rate Soft-Start (CH2 @ 5.0 V/s) ===")
        p.write("INST:NSEL 2;OUTP OFF;CURR 0.500;VOLT 10.000;VOLT:SLEW 5.000")
        slew_rb = float(p.query("VOLT:SLEW?"))
        print(f"  VOLT:SLEW? -> {slew_rb:.3f} V/s")
        assert abs(slew_rb - 5.0) < 0.02
        p.check_no_err("set slew")

        t0 = time.monotonic()
        p.write("OUTP ON")
        samples = []
        while time.monotonic() - t0 < 2.6:
            dt = time.monotonic() - t0
            v = float(p.query("MEAS:VOLT?"))
            samples.append((dt, v))
            time.sleep(0.15)
        v_06 = min(samples, key=lambda x: abs(x[0] - 0.65))[1]
        v_12 = min(samples, key=lambda x: abs(x[0] - 1.25))[1]
        v_end = samples[-1][1]
        print(f"  Ramp 0->10V @ 5V/s: t~0.65s={v_06:.3f}V, t~1.25s={v_12:.3f}V, t~2.5s={v_end:.3f}V")
        assert 1.5 <= v_06 <= 4.8, f"0.65s ramp out of window: {v_06:.3f}V"
        assert 4.5 <= v_12 <= 8.0, f"1.25s ramp out of window: {v_12:.3f}V"
        assert 9.8 <= v_end <= 10.2, f"Settled voltage off: {v_end:.3f}V"

        # Downward slew check (10V -> 2V @ 5V/s = 1.6s, plus open-circuit bleeder settle)
        t0 = time.monotonic()
        p.write("VOLT 2.000")
        time.sleep(0.65)
        v_down = float(p.query("MEAS:VOLT?"))
        time.sleep(2.6)
        v_down_end = float(p.query("MEAS:VOLT?"))
        print(f"  Ramp 10->2V @ 5V/s: t~0.65s={v_down:.3f}V, t~3.25s={v_down_end:.3f}V")
        assert 4.5 <= v_down <= 8.5, f"Downward slew out of window: {v_down:.3f}V"
        assert 1.85 <= v_down_end <= 2.15, f"Downward settle off: {v_down_end:.3f}V"

        # Instant OFF bypass check
        p.write("OUTP OFF")
        time.sleep(0.15)
        assert p.query("OUTP?") == "0", "OUTP OFF did not cut immediately!"
        p.write("VOLT 0;VOLT:SLEW 0")
        p.check_no_err("slew test")

        # 3. Live Closed-Loop Constant-Power Foldback (CH1 on 10A DCI, STRICTLY <= 2.0V!)
        print("\n=== [3] Live Closed-Loop Constant-Power Foldback (CH1 10A DCI, <= 2.0V) ===")
        p.write("INST:NSEL 1;OUTP OFF;VOLT:PROT 3.000;CURR:PROT 5.500;VOLT 2.000;CURR 4.000;POW:LIM 0.500")
        plim_rb = float(p.query("POW:LIM?"))
        print(f"  POW:LIM? -> {plim_rb:.3f} W")
        assert abs(plim_rb - 0.500) < 0.030
        p.write("OUTP ON")
        time.sleep(1.2)
        dmm_samples = [dmm_meas_idc(dmm, nplc=1.0) for _ in range(5)]
        psu_v = float(p.query("MEAS:VOLT?"))
        psu_i = float(p.query("MEAS:CURR?"))
        i_avg = sum(dmm_samples) / len(dmm_samples)
        i_pp = (max(dmm_samples) - min(dmm_samples)) * 1e3
        p_act = psu_v * i_avg
        print(f"  Foldback @ 0.50W (Iset=4.00A): DMM_I={i_avg:.4f}A (p-p={i_pp:.2f}mA), "
              f"PSU={psu_v:.3f}V/{psu_i:.3f}A -> P={p_act:.3f}W")
        assert 1.5 <= i_avg <= 3.3, f"Expected foldback below 4.0A, got {i_avg:.3f}A"
        assert i_pp < 30.0, f"Foldback loop oscillating! p-p={i_pp:.2f}mA"
        assert 0.38 <= p_act <= 0.65, f"Measured power off target: {p_act:.3f}W"

        # Disable soft power limit -> verify current rises cleanly back to 4.000A
        p.write("POW:LIM 0")
        time.sleep(0.8)
        dmm_full = dmm_meas_idc(dmm, nplc=2.0)
        print(f"  POW:LIM 0 (disabled): DMM_I={dmm_full:.4f}A (err={(dmm_full-4.0)*1e3:+.2f}mA)")
        assert abs(dmm_full - 4.0) < 0.015, f"Full 4.0A restore failed: {dmm_full:.4f}A"
        p.write("OUTP OFF;VOLT 0;CURR 0.100;VOLT:PROT 46.200;CURR:PROT 6.600")
        p.check_no_err("power foldback")

        # 4. Exact 500 ms OPP Debounce Verification (Guarded Injection on Open CH2)
        print("\n=== [4] Exact 500 ms OPP Debounce & Latch Verification (CH2) ===")
        p.write("INST:NSEL 2;DIAG:RISER:FAULT OPP")
        err = p.query("SYST:ERR?")
        print(f"  Locked fault injection rejected: {err}")
        assert err.startswith("-200")
        p.write(f"*CLS;CAL:SEC:STAT OFF,{CAL_PIN};CURR 0.500;VOLT 5.000;OUTP ON")
        time.sleep(0.4)

        p.write("DIAG:RISER:FAULT OPP")
        t_inj = time.monotonic()
        time.sleep(0.20)
        q_200 = int(p.query("STAT:QUES:COND?"))
        time.sleep(0.45)  # total ~650 ms (> 500 ms debounce)
        q_650 = int(p.query("STAT:QUES:COND?"))
        out_tripped = p.query("OUTP?")
        print(f"  OPP injection: t~200ms QUES=0x{q_200:02X} (exp 0x00), t~650ms QUES=0x{q_650:02X} (exp 0x40), OUTP={out_tripped}")
        assert (q_200 & 0x40) == 0, f"OPP tripped too early at 200ms! 0x{q_200:02X}"
        assert (q_650 & 0x40) != 0 and out_tripped == "0", f"OPP failed to trip at 650ms! 0x{q_650:02X}"

        # Live alarm-clear gate must refuse while fault active
        p.write("OUTP:PROT:CLE")
        time.sleep(0.15)
        q_still = int(p.query("STAT:QUES:COND?"))
        print(f"  PROT:CLE while OPP active -> QUES=0x{q_still:02X} (exp 0x40 refused)")
        assert (q_still & 0x40) != 0, "OPP cleared while fault still active!"

        p.write("DIAG:RISER:FAULT OFF;OUTP:PROT:CLE")
        time.sleep(0.15)
        q_clr = int(p.query("STAT:QUES:COND?"))
        print(f"  After FAULT OFF + PROT:CLE -> QUES=0x{q_clr:02X} (exp 0x00)")
        assert q_clr == 0, f"OPP did not clear: 0x{q_clr:02X}"

        # 5. Exact OTP Hysteresis (0x3300 / 0x3A00) & PIO0_13 Thermal PWM Curve (CH2)
        print("\n=== [5] Exact OTP Hysteresis & Thermal PWM Curve Verification (CH2) ===")
        p.write("INST:NSEL 2;VOLT 5.000;OUTP ON")
        time.sleep(0.3)

        # Warm point below 16384 knee (16000 = 0x3E80): no trip, exact curve tpwm = 26880
        p.write("DIAG:RISER:FAULT OTP,16000")
        time.sleep(0.15)
        q_warm = int(p.query("STAT:QUES:COND?"))
        kv_warm = parse_kv(p.query_block("DIAG:RISER?")[1])
        print(f"  T=16000 (0x3E80): QUES=0x{q_warm:03X}, temp={kv_warm['temp']}, tpwm={kv_warm['tpwm']} (exp 26880)")
        assert (q_warm & 0xF0) == 0 and int(kv_warm["temp"]) == 16000 and int(kv_warm["tpwm"]) == 26880

        # Trip point (< 0x3300 = 13056): T=12800 (0x3200) -> OTP latch + tpwm=45056
        p.write("DIAG:RISER:FAULT OTP,12800")
        time.sleep(0.15)
        q_trip = int(p.query("STAT:QUES:COND?"))
        out_ot = p.query("OUTP?")
        kv_trip = parse_kv(p.query_block("DIAG:RISER?")[1])
        print(f"  T=12800 (0x3200): QUES=0x{q_trip:02X}, OUTP={out_ot}, tpwm={kv_trip['tpwm']} (exp 45056)")
        assert (q_trip & 0x80) != 0 and out_ot == "0" and int(kv_trip["tpwm"]) == 45056

        # Hysteresis band (0x3300..0x3A00): T=13824 (0x3600) -> MUST STAY LATCHED even after PROT:CLE
        p.write("DIAG:RISER:FAULT OTP,13824;OUTP:PROT:CLE")
        time.sleep(0.15)
        q_hyst = int(p.query("STAT:QUES:COND?"))
        print(f"  T=13824 (0x3600, hysteresis band) + PROT:CLE -> QUES=0x{q_hyst:02X} (exp 0x80 latched)")
        assert (q_hyst & 0x80) != 0, f"OTP cleared inside hysteresis band! 0x{q_hyst:02X}"

        # Clear point (> 0x3A00 = 14848): T=15104 (0x3B00) -> clears automatically
        p.write("DIAG:RISER:FAULT OTP,15104")
        time.sleep(0.15)
        q_rel = int(p.query("STAT:QUES:COND?"))
        print(f"  T=15104 (0x3B00, > 0x3A00) -> QUES=0x{q_rel:02X} (exp 0x00 cleared)")
        assert q_rel == 0, f"OTP did not release above 0x3A00: 0x{q_rel:02X}"

        p.write("DIAG:RISER:FAULT OFF")
        time.sleep(0.15)
        kv_amb = parse_kv(p.query_block("DIAG:RISER?")[1])
        print(f"  FAULT OFF -> ambient temp={kv_amb['temp']}, tpwm={kv_amb['tpwm']}")
        assert int(kv_amb["temp"]) > 18000

        # 6. *RST cleanup check
        p.write("*RST")
        time.sleep(0.25)
        assert p.query("CAL:SEC:STAT?") == "1"
        assert p.query("VOLT:SLEW?") == "0.000"
        assert p.query("POW:LIM?") == "0.000"
        p.check_no_err("post-RST")
    finally:
        try:
            p.write("INST:NSEL 1;DIAG:RISER:FAULT OFF;INST:NSEL 2;DIAG:RISER:FAULT OFF;*RST")
        except Exception:
            pass
        ser.close()

    if not args.no_cold:
        print("\n=== [6] Shelly Cold Power-Cycle Gate Check ===")
        bench_hw.ShellyOutlet().power_cycle(off_sec=4.0, settle_sec=4.5)
        com, ser, p = hil_test.open_psu()
        try:
            for ln in p.query_block("DIAG:RISER?"):
                print("  COLD DIAG:", ln)
                m = __import__("re").search(r"fw=(\d+)", ln)
                assert m and int(m.group(1)) >= 504 and "err=0" in ln, f"Unexpected riser: {ln}"
            for ln in p.query_block("DIAG:STATE?")[:2]:
                print("  COLD STAT:", ln)
                assert "rxerr=0" in ln
            for ch in (1, 2):
                p.write(f"INST:NSEL {ch}")
                assert p.query("OUTP?") == "0"
                for slot in ("VSET", "ISET", "VACT", "IACT"):
                    assert p.query(f"CAL:COEF? {slot}").endswith(",USER")
            p.check_no_err("cold boot")
        finally:
            try:
                p.write("*RST")
            except Exception:
                pass
            ser.close()

    print("\n=== PHASE R3 VERIFICATION SUITE: 100% PASS ===")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
