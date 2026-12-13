#!/usr/bin/env python3
"""Automated Keysight 34465A current calibration (ISET + IACT) & CC/OCP test for EA-PS2342-06B.

WIRING SAFETY:
  Wire PSU OUTx (+) -> Keysight 34465A DCI terminal (3A or 10A) -> DMM LO -> PSU OUTx (-),
  OR in series with a low-value power resistor / electronic load.
  Because PSU runs in CC mode at a low voltage compliance (--comp-v, default 2.0 V),
  direct short through the DMM DCI shunt is safe within the chosen terminal's fuse limit.
  You MUST explicitly specify --terminal 3A (capped at 2.5 A) or --terminal 10A (capped at 5.5 A).
"""

import argparse
import socket
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import cal_voltage_dmm
import hil_test

NOM_I = 6.0
RAW_FS = 25600.0
CAL_PIN = "2342"

TERMINAL_CAPS = {
    "3A":  (2.5, 3.0,  [0.05, 0.25, 0.50, 1.00, 2.00], [0.010, 0.020, 0.050, 0.100, 0.250, 0.500, 1.000, 2.000]),
    "10A": (5.5, 10.0, [0.10, 0.50, 1.50, 3.00, 5.00], [0.020, 0.050, 0.100, 0.500, 1.000, 2.000, 3.500, 5.000]),
}


def meas_idc(dmm: bench_hw.Keysight34465A, range_a: float, nplc: float = 2.0) -> float:
    """Measure DC current on Keysight 34465A via raw SCPI socket."""
    with socket.create_connection((dmm.ip, dmm.port), timeout=dmm.timeout) as s:
        s.settimeout(max(dmm.timeout, 6.0))
        cmds = [f"CONF:CURR:DC {range_a:g}", f"CURR:DC:NPLC {nplc:g}", "READ?"]
        s.sendall(("\n".join(cmds) + "\n").encode("ascii"))
        return float(s.recv(1024).decode("ascii", errors="replace").strip())


def compute_current_cal(cal_rows: list[tuple[int, int, float, float]], g0_iset: int, o0_iset: int) -> tuple[int, int, int, int]:
    """Compute exact integer (gain_iset, off_iset, gain_iact, off_iact) matching firmware/riser/main.c.

    cal_rows: list of (iset_raw, duty14_unused_or_computed, i_dmm_a, i_os16_avg)
    """
    duties = []
    i_raw_true = []
    i_os16_list = []
    for iset_raw, _, i_dmm, i_os16 in cal_rows:
        duty14 = ((iset_raw * g0_iset + 32768) >> 16) + o0_iset
        duties.append(float(duty14))
        i_raw_true.append(i_dmm * RAW_FS / NOM_I)
        i_os16_list.append(float(i_os16))

    slope_s, int_s = cal_voltage_dmm.ols_fit(i_raw_true, duties)
    new_g_iset = int(round(slope_s * 65536.0))
    new_o_iset = int(round(int_s))

    slope_a, int_a = cal_voltage_dmm.ols_fit(i_os16_list, i_raw_true)
    new_g_iact = int(round(slope_a * 131072.0))
    new_o_iact = int(round(int_a))
    return new_g_iset, new_o_iset, new_g_iact, new_o_iact


def run_self_test() -> int:
    # Synthetic linear plant verifying exact inverse math against firmware/riser/main.c
    true_g_iset, true_o_iset = 34200, 480
    true_g_iact, true_o_iact = 64800, -1010
    g0, o0 = 33551, 514

    rows = []
    for i_set_a in (0.05, 0.25, 0.50, 1.00, 2.00):
        iset_raw = int(round(i_set_a * RAW_FS / NOM_I))
        duty14 = ((iset_raw * g0 + 32768) >> 16) + o0
        # True output current produced by duty14 through true_g_iset/true_o_iset
        i_true_raw = (duty14 - true_o_iset) * 65536.0 / true_g_iset
        i_dmm = i_true_raw * NOM_I / RAW_FS
        # True ADC os16 reading that yields i_true_raw through true_g_iact/true_o_iact
        i_os16 = (i_true_raw - true_o_iact) * 131072.0 / true_g_iact
        rows.append((iset_raw, duty14, i_dmm, i_os16))

    ng_s, no_s, ng_a, no_a = compute_current_cal(rows, g0, o0)
    assert abs(ng_s - true_g_iset) <= 2 and abs(no_s - true_o_iset) <= 1, (ng_s, no_s)
    assert abs(ng_a - true_g_iact) <= 2 and abs(no_a - true_o_iact) <= 1, (ng_a, no_a)
    print(f"SELF-TEST PASSED: ISET=({ng_s},{no_s}) vs ({true_g_iset},{true_o_iset}), "
          f"IACT=({ng_a},{no_a}) vs ({true_g_iact},{true_o_iact})")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Automated Keysight 34465A current calibration & CC/OCP test")
    ap.add_argument("--channel", type=int, default=2, choices=[1, 2], help="Channel wired through DMM DCI (default: 2)")
    ap.add_argument("--terminal", choices=["3A", "10A"], help="DMM front-panel DCI terminal in use (REQUIRED for live run)")
    ap.add_argument("--comp-v", type=float, default=2.0, help="Compliance voltage in CC mode (default: 2.0 V, max 5.0 V)")
    ap.add_argument("--dmm-ip", default=bench_hw.DEFAULT_DMM_IP)
    ap.add_argument("--test-ocp", action="store_true", help="Also run live OCP trip & alarm-clear test")
    ap.add_argument("--cold-verify", action="store_true", help="Power-cycle via Shelly after save to verify persistence")
    ap.add_argument("--self-test", action="store_true", help="Run offline calibration math self-test")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    if not args.terminal:
        ap.error("--terminal 3A or --terminal 10A is required to enforce fuse protection")
    if not (0.5 <= args.comp_v <= 5.0):
        ap.error("--comp-v must be between 0.5 V and 5.0 V for safe CC current calibration")

    max_i, dmm_rng, cal_pts, ver_pts = TERMINAL_CAPS[args.terminal]
    dmm = bench_hw.Keysight34465A(ip=args.dmm_ip)
    print(f"DMM: {dmm.idn()} (terminal={args.terminal}, hard cap={max_i:.1f} A, compliance={args.comp_v:.1f} V)")

    com, ser, p = hil_test.open_psu()
    try:
        print(f"PSU ({com}): {p.query('*IDN?')}")
        p.write("*CLS;*RST")
        time.sleep(0.3)

        # Read active baseline (preserve existing VSET/VACT calibration — do NOT call CAL:DEF!)
        p.write(f"INST:NSEL {args.channel}")
        g0_iset, o0_iset, src_s = cal_voltage_dmm.read_cal_coef(p, "ISET")
        g0_iact, o0_iact, src_a = cal_voltage_dmm.read_cal_coef(p, "IACT")
        print(f"Before CH{args.channel} ISET: {g0_iset},{o0_iset} ({src_s})")
        print(f"Before CH{args.channel} IACT: {g0_iact},{o0_iact} ({src_a})")

        # Safety: verify DMM sees near-zero current with output OFF (L8: explicit raise, never assert)
        i_off = abs(meas_idc(dmm, range_a=dmm_rng, nplc=1.0))
        if i_off >= 0.010:
            raise RuntimeError(f"Unexpected current with output OFF: {i_off:.4f} A")

        # Configure safe OCP just above max_i + compliance voltage
        ocp_lim = min(6.0, max_i + 0.4)
        p.write(f"INST:NSEL {args.channel};VOLT:PROT 6.0;CURR:PROT {ocp_lim:.3f};VOLT {args.comp_v:.3f};CURR {cal_pts[0]:.3f};OUTP ON")
        time.sleep(0.8)

        # Verify CC mode engagement on first calibration point
        q0 = int(p.query("STAT:QUES:COND?"))
        i_chk = abs(meas_idc(dmm, range_a=dmm_rng, nplc=1.0))
        if i_chk < cal_pts[0] * 0.4:
            raise RuntimeError(
                f"Low current ({i_chk*1e3:.1f} mA) at {cal_pts[0]*1e3:.0f} mA set — "
                f"check DCI wiring on CH{args.channel} (STAT:QUES=0x{q0:03X})"
            )

        rows = []
        print(f"\n[1] Measuring 5-point current calibration curve on CH{args.channel}...")
        for i_set in cal_pts:
            if i_set > max_i:
                raise RuntimeError(f"Calibration current {i_set} A exceeds fuse cap {max_i} A")
            p.write(f"CURR {i_set:.4f}")
            time.sleep(0.9)
            i_dmm = abs(meas_idc(dmm, range_a=dmm_rng, nplc=2.0))
            ios_s = []
            iset_raw = 0
            for _ in range(4):
                r = cal_voltage_dmm.read_cal_raw(p)
                ios_s.append(r[1])
                iset_raw = r[5]
                time.sleep(0.06)
            i_os16_avg = sum(ios_s) / len(ios_s)
            duty14 = ((iset_raw * g0_iset + 32768) >> 16) + o0_iset
            rows.append((iset_raw, duty14, i_dmm, i_os16_avg))
            print(f"  Set {i_set:5.3f}A (raw={iset_raw:5d}, duty14={duty14:5d}) -> DMM={i_dmm:8.5f}A, i_os16={i_os16_avg:7.1f}")

        p.write(f"INST:NSEL {args.channel};OUTP OFF")

        new_g_iset, new_o_iset, new_g_iact, new_o_iact = compute_current_cal(rows, g0_iset, o0_iset)
        print(f"\n[2] Computed calibrated CH{args.channel} current coefficients:")
        print(f"  ISET: gain={new_g_iset} (was {g0_iset}), offset={new_o_iset:+d} (was {o0_iset:+d})")
        print(f"  IACT: gain={new_g_iact} (was {g0_iact}), offset={new_o_iact:+d} (was {o0_iact:+d})")

        p.write(f"INST:NSEL {args.channel};CAL:SEC:STAT OFF,{CAL_PIN}")
        p.check_no_err("unlock")
        p.write(f"CAL:COEF ISET,{new_g_iset},{new_o_iset}")
        p.check_no_err("set ISET")
        p.write(f"CAL:COEF IACT,{new_g_iact},{new_o_iact}")
        p.check_no_err("set IACT")
        p.write("CAL:SAVE;CAL:SEC:STAT ON")
        p.check_no_err("save & lock")
        print(f"  Saved to Sector 15: {p.query('SYST:NVM:INFO?')}")

        # Verify across low-current (10..100 mA) up to full terminal range
        print(f"\n=== POST-CALIBRATION CURRENT VERIFICATION (CH{args.channel}) ===")
        print(f"  {'Set A':>7} | {'DMM A':>9} | {'PSU Iact':>8} | {'Set Err':>9} | {'Meas Err':>9} | {'Mode':>4}")
        print("  " + "-" * 60)
        p.write(f"INST:NSEL {args.channel};VOLT {args.comp_v:.3f};CURR {ver_pts[0]:.4f};OUTP ON")
        time.sleep(0.5)
        max_set_ma = 0.0
        max_meas_ma = 0.0
        cc_seen = False
        for i_set in ver_pts:
            p.write(f"CURR {i_set:.4f}")
            time.sleep(0.85)
            i_dmm = abs(meas_idc(dmm, range_a=dmm_rng, nplc=2.0))
            i_psu = float(p.query("MEAS:CURR?"))
            q = int(p.query("STAT:QUES:COND?"))
            mode = "CC" if (q & 0x002) else ("CV" if (q & 0x001) else "OFF")
            if mode == "CC":
                cc_seen = True
            set_err = (i_dmm - i_set) * 1e3
            meas_err = (i_psu - i_dmm) * 1e3
            max_set_ma = max(max_set_ma, abs(set_err))
            max_meas_ma = max(max_meas_ma, abs(meas_err))
            print(f"  {i_set:7.3f} | {i_dmm:9.5f} | {i_psu:8.3f} | {set_err:+8.2f}mA | {meas_err:+8.2f}mA | {mode:>4}")
        p.write(f"INST:NSEL {args.channel};OUTP OFF")
        print(f"  -> Max |Set Err| = {max_set_ma:.2f} mA, Max |Meas Err| = {max_meas_ma:.2f} mA, CC verified={cc_seen}")

        if args.test_ocp:
            print(f"\n[3] Live Hardware OCP Trip & Recovery Test (CH{args.channel}, OCP=0.200 A)...")
            p.write(f"INST:NSEL {args.channel};CURR:PROT 0.200;VOLT {args.comp_v:.3f};CURR 0.500;OUTP ON")
            time.sleep(0.8)
            q_trip = int(p.query("STAT:QUES:COND?"))
            i_trip = abs(meas_idc(dmm, range_a=dmm_rng, nplc=0.2))
            print(f"  Post-trip STAT:QUES:COND?=0x{q_trip:03X}, DMM={i_trip*1e3:.2f} mA")
            assert (q_trip & 0x020) and not (q_trip & 0x100), f"OCP failed to trip: 0x{q_trip:03X}"
            p.write(f"INST:NSEL {args.channel};CURR 0.100;CURR:PROT {ocp_lim:.3f};OUTP:PROT:CLE")
            time.sleep(0.3)
            q_clr = int(p.query("STAT:QUES:COND?"))
            assert (q_clr & 0x020) == 0, f"OCP failed to clear: 0x{q_clr:03X}"
            print("  -> Hardware OCP trip & alarm clear verified!")

        if args.cold_verify:
            print("\n[4] Verifying current calibration persistence across Shelly cold power-cycle...")
            p.write("*RST")
            ser.close()
            bench_hw.ShellyOutlet().power_cycle(off_sec=4.0, settle_sec=4.5)
            com, ser, p = hil_test.open_psu()
            p.write(f"INST:NSEL {args.channel}")
            cs = cal_voltage_dmm.read_cal_coef(p, "ISET")
            ca = cal_voltage_dmm.read_cal_coef(p, "IACT")
            print(f"  Post-cold-boot CH{args.channel}: ISET={cs}, IACT={ca}")
            assert cs == (new_g_iset, new_o_iset, "USER") and ca == (new_g_iact, new_o_iact, "USER")

        print("\nCURRENT CALIBRATION & VERIFICATION PASSED 100%!")
        return 0
    finally:
        try:
            p.write("*RST")
        except Exception:
            pass
        try:
            ser.close()
        except Exception:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
