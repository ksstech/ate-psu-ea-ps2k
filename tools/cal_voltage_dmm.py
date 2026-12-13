#!/usr/bin/env python3
"""Automated Keysight 34465A voltage calibration & verification for EA-PS2342-06B OpenFW (Stage 3.4)."""

import argparse
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bench_hw
import hil_test

NOM_V = 42.0
RAW_FS = 25600.0
CAL_PIN = "2342"


def ols_fit(xs: list[float], ys: list[float]) -> tuple[float, float]:
    """Ordinary least-squares fit y = slope * x + intercept."""
    n = len(xs)
    mx = sum(xs) / n
    my = sum(ys) / n
    num = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    den = sum((x - mx) ** 2 for x in xs)
    slope = num / den
    intercept = my - slope * mx
    return slope, intercept


def quad_basis(x: float) -> float:
    """Floating equivalent of OpenRiser v5.03 quad_bow(x, 1): ((x*(25600-x))/4096)/65536."""
    if x <= 0.0 or x >= RAW_FS:
        return 0.0
    return ((x * (RAW_FS - x)) / 4096.0) / 65536.0


def quad_bow_c(x: int, k2: int) -> int:
    """Bit-exact Python model of firmware/riser/main.c quad_bow()."""
    if k2 == 0 or x <= 0 or x >= 25600:
        return 0
    q = (x * (25600 - x)) >> 12
    prod = q * k2
    return ((prod + 32768) >> 16) if prod >= 0 else -((-prod + 32768) >> 16)


def quad_ols_fit(xs: list[float], qs: list[float], ys: list[float]) -> tuple[float, float, float]:
    """3-parameter OLS fit y = b0 + b1*x + b2*q with [0,1] column scaling (L11)."""
    sx = max((abs(x) for x in xs), default=1.0) or 1.0
    sq = max((abs(q) for q in qs), default=1.0) or 1.0
    rows = [[1.0, x / sx, q / sq] for x, q in zip(xs, qs)]
    a = [[sum(r[i] * r[j] for r in rows) for j in range(3)] for i in range(3)]
    b = [sum(r[i] * y for r, y in zip(rows, ys)) for i in range(3)]
    for col in range(3):
        piv = max(range(col, 3), key=lambda r: abs(a[r][col]))
        a[col], a[piv] = a[piv], a[col]
        b[col], b[piv] = b[piv], b[col]
        if abs(a[col][col]) < 1e-18:
            raise ValueError("Singular normal matrix in quad_ols_fit")
        for r in range(col + 1, 3):
            f = a[r][col] / a[col][col]
            for c in range(col, 3):
                a[r][c] -= f * a[col][c]
            b[r] -= f * b[col]
    sol = [0.0, 0.0, 0.0]
    for r in (2, 1, 0):
        sol[r] = (b[r] - sum(a[r][c] * sol[c] for c in range(r + 1, 3))) / a[r][r]
    return sol[0], sol[1] / sx, sol[2] / sq


def fit_vact_quad(v_os16_list: list[float], v_raw_true: list[float]) -> tuple[int, int, int]:
    """Production 2-pass quadratic VACT fit (models firmware quad_bow(lin, k2))."""
    q_true = [quad_basis(v) for v in v_raw_true]
    b0a, b1a, b2a = quad_ols_fit(v_os16_list, q_true, v_raw_true)
    ga = int(round(b1a * 131072.0))
    oa = int(round(b0a))
    k2a = max(-500, min(500, int(round(b2a))))
    # Refinement pass evaluating quad_basis on the linear intermediate (matching firmware)
    q_lin = [quad_basis(((int(round(o16)) * ga + 65536) >> 17) + oa) for o16 in v_os16_list]
    b0a, b1a, b2a = quad_ols_fit(v_os16_list, q_lin, v_raw_true)
    ga = int(round(b1a * 131072.0))
    oa = int(round(b0a))
    k2a = max(-500, min(500, int(round(b2a))))
    return ga, oa, k2a


def fit_voltage_cal(
    v_raw_true: list[float],
    duties: list[float],
    v_os16_list: list[float],
    quadratic: bool,
) -> tuple[int, int, int, int, int, int]:
    """Production OLS fit returning (g_vset, o_vset, k2_vset, g_vact, o_vact, k2_vact)."""
    if quadratic:
        q_true = [quad_basis(v) for v in v_raw_true]
        b0s, b1s, b2s = quad_ols_fit(v_raw_true, q_true, duties)
        new_g_vset = int(round(b1s * 65536.0))
        new_o_vset = int(round(b0s))
        new_k2_vset = max(-500, min(500, int(round(b2s))))
        new_g_vact, new_o_vact, new_k2_vact = fit_vact_quad(v_os16_list, v_raw_true)
        return new_g_vset, new_o_vset, new_k2_vset, new_g_vact, new_o_vact, new_k2_vact
    slope_s, int_s = ols_fit(v_raw_true, duties)
    new_g_vset = int(round(slope_s * 65536.0))
    new_o_vset = int(round(int_s))
    slope_a, int_a = ols_fit(v_os16_list, v_raw_true)
    new_g_vact = int(round(slope_a * 131072.0))
    new_o_vact = int(round(int_a))
    return new_g_vset, new_o_vset, 0, new_g_vact, new_o_vact, 0


def run_self_test() -> int:
    """Verify production fit_voltage_cal() in quadratic & N1 linear-from-k2 paths (L11 + N1)."""
    true_g_s, true_o_s, true_k2_s = 36187, 439, 18
    true_g_a, true_o_a, true_k2_a = 59723, -197, -24
    pts_v = [1.0, 5.0, 10.0, 20.0, 30.0, 36.0, 41.0]
    v_true = [v * RAW_FS / NOM_V for v in pts_v]
    duties = [float(((int(round(vt)) * true_g_s + 32768) >> 16) + true_o_s + quad_bow_c(int(round(vt)), true_k2_s)) for vt in v_true]
    # Generate synthetic os16 using exact firmware forward model: v_act = lin + quad_bow(lin, k2_a)
    os16s = []
    v_true_from_fw = []
    for vt in v_true:
        o16 = int(round((vt - true_o_a) * 131072.0 / true_g_a))
        lin = ((o16 * true_g_a + 65536) >> 17) + true_o_a
        v_fw = lin + quad_bow_c(lin, true_k2_a)
        os16s.append(float(o16))
        v_true_from_fw.append(float(v_fw))

    gs, os_, k2s, ga, oa, k2a = fit_voltage_cal(v_true, duties, os16s, quadratic=True)
    # Re-fit VACT against exact fw-generated v_true_from_fw so rounding stays <= 1 LSB
    _, _, _, ga, oa, k2a = fit_voltage_cal(v_true_from_fw, duties, os16s, quadratic=True)

    max_q_s = max(abs((((int(round(vt)) * gs + 32768) >> 16) + os_ + quad_bow_c(int(round(vt)), k2s)) - int(d))
                  for vt, d in zip(v_true, duties))
    max_q_a = max(abs(((((int(round(o16)) * ga + 65536) >> 17) + oa) + quad_bow_c(((int(round(o16)) * ga + 65536) >> 17) + oa, k2a)) - vt)
                  for o16, vt in zip(os16s, v_true_from_fw))
    print(f"VSET recovered: g={gs} (true {true_g_s}), o={os_} (true {true_o_s}), k2={k2s} (true {true_k2_s}), max_err={max_q_s} duty14")
    print(f"VACT recovered: g={ga} (true {true_g_a}), o={oa} (true {true_o_a}), k2={k2a} (true {true_k2_a}), max_err={max_q_a:.2f} raw")
    if not (abs(k2s - true_k2_s) <= 1 and max_q_s <= 1):
        raise RuntimeError("VSET quadratic self-test failed")
    if not (abs(k2a - true_k2_a) <= 2 and max_q_a <= 1.0):
        raise RuntimeError("VACT quadratic self-test failed")

    # N1 regression test: measure a linear plant while active riser has stale k2_old != 0,
    # then run production fit_voltage_cal(..., quadratic=False) and verify CAL:QUAD becomes (0, 0).
    k2s_old, k2a_old = 40, -40
    duties_meas = []
    v_meas_true = []
    os16_meas = []
    for vt in v_true:
        vset_raw = int(round(vt))
        # Active riser applies stale k2s_old during measurement sweep (matches main() line 263)
        d_applied = ((vset_raw * true_g_s + 32768) >> 16) + true_o_s + quad_bow_c(vset_raw, k2s_old)
        # True linear plant output for that applied duty
        vt_actual = (d_applied - true_o_s) * 65536.0 / true_g_s
        o16 = int(round((vt_actual - true_o_a) * 131072.0 / true_g_a))
        duties_meas.append(float(d_applied))
        v_meas_true.append(vt_actual)
        os16_meas.append(float(o16))

    gs_l, os_l, k2s_l, ga_l, oa_l, k2a_l = fit_voltage_cal(v_meas_true, duties_meas, os16_meas, quadratic=False)
    if (k2s_l, k2a_l) != (0, 0):
        raise RuntimeError(f"N1 linear mode must emit k2=(0,0), got ({k2s_l},{k2a_l})")
    max_lin_s_ok  = max(abs((((int(round(vt)) * gs_l + 32768) >> 16) + os_l + quad_bow_c(int(round(vt)), k2s_l)) - int(d))
                        for vt, d in zip(v_meas_true, duties_meas))
    max_lin_s_dbl = max(abs((((int(round(vt)) * gs_l + 32768) >> 16) + os_l + quad_bow_c(int(round(vt)), k2s_old)) - int(d))
                        for vt, d in zip(v_meas_true, duties_meas))
    max_lin_a_ok  = max(abs((((int(o16) * ga_l + 65536) >> 17) + oa_l + quad_bow_c(((int(o16) * ga_l + 65536) >> 17) + oa_l, k2a_l)) - vt)
                        for o16, vt in zip(os16_meas, v_meas_true))
    max_lin_a_dbl = max(abs((((int(o16) * ga_l + 65536) >> 17) + oa_l + quad_bow_c(((int(o16) * ga_l + 65536) >> 17) + oa_l, k2a_old)) - vt)
                        for o16, vt in zip(os16_meas, v_meas_true))
    print(f"N1 linear-from-k2 check: k2_new=({k2s_l},{k2a_l}), VSET err={max_lin_s_ok} (vs stale-k2 {max_lin_s_dbl}), VACT err={max_lin_a_ok:.1f} (vs stale-k2 {max_lin_a_dbl:.1f})")
    if not (max_lin_s_ok <= 1 and max_lin_s_dbl >= 20 and max_lin_a_ok <= 1.0 and max_lin_a_dbl >= 20.0):
        raise RuntimeError("N1 linear-from-k2 self-test failed")
    print("SELF-TEST PASS!")
    return 0


def read_cal_raw(p: hil_test.ScpiClient) -> tuple[int, int, int, int, int, int]:
    parts = [int(x) for x in p.query("CAL:RAW?").split(",")]
    return tuple(parts)  # v_os16, i_os16, v_act_raw, i_signed, v_set_raw, i_set_raw


def read_cal_coef(p: hil_test.ScpiClient, name: str) -> tuple[int, int, str]:
    g, o, src = p.query(f"CAL:COEF? {name}").split(",")
    return int(g), int(o), src.strip()


def wait_discharge(dmm: bench_hw.Keysight34465A, target_v: float = 0.25, timeout: float = 15.0) -> None:
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        v = dmm.meas_vdc(range_v=None, nplc=0.2)
        if v <= target_v:
            return
        time.sleep(0.3)


def verify_sweep(p: hil_test.ScpiClient, dmm: bench_hw.Keysight34465A, ch: int,
                 points: list[float], label: str) -> tuple[float, float]:
    print(f"\n=== {label} (CH{ch}) ===")
    print(f"  {'Set V':>7} | {'DMM V':>10} | {'PSU Vact':>9} | {'Set Err':>9} | {'Meas Err':>9} | {'v_os16':>6}")
    print("  " + "-" * 66)
    p.write(f"INST:NSEL {ch};CURR 0.500;VOLT 0;OUTP ON")
    time.sleep(0.3)
    max_set_err = 0.0
    max_meas_err = 0.0
    for v_set in points:
        p.write(f"VOLT {v_set:.3f}")
        time.sleep(0.95)
        rng = 10.0 if v_set <= 9.5 else 100.0
        v_dmm = dmm.meas_vdc(range_v=rng, nplc=2.0)
        v_psu = float(p.query("MEAS:VOLT?"))
        v_os16 = read_cal_raw(p)[0]
        set_err = (v_dmm - v_set) * 1e3
        meas_err = (v_psu - v_dmm) * 1e3
        if v_set >= 0.5:
            max_set_err = max(max_set_err, abs(set_err))
            max_meas_err = max(max_meas_err, abs(meas_err))
        print(f"  {v_set:7.3f} | {v_dmm:10.6f} | {v_psu:9.3f} | {set_err:+8.2f}mV | {meas_err:+8.2f}mV | {v_os16:6d}")
    p.write(f"INST:NSEL {ch};VOLT 0;OUTP OFF")
    print(f"  -> Max |Set Err| = {max_set_err:.2f} mV, Max |Meas Err| = {max_meas_err:.2f} mV")
    return max_set_err, max_meas_err


def main() -> int:
    ap = argparse.ArgumentParser(description="Automated 2/5-point voltage calibration using Keysight 34465A")
    ap.add_argument("--channel", type=int, default=1, choices=[1, 2], help="Channel wired to DMM (default: 1)")
    ap.add_argument("--dmm-ip", default=bench_hw.DEFAULT_DMM_IP)
    ap.add_argument("--quadratic", action="store_true", help="Fit 2nd-order mid-scale bow trim k2 (requires OpenRiser >= v5.03)")
    ap.add_argument("--self-test", action="store_true", help="Run offline quadratic solver self-test and exit")
    ap.add_argument("--zero-current", action="store_true", help="Zero-load IACT offset trim on --channel only")
    ap.add_argument("--force-zero-current", action="store_true", help="Allow --zero-current even when IACT is already USER")
    ap.add_argument("--cold-verify", action="store_true", help="Power-cycle via Shelly after save to verify persistence")
    ap.add_argument("--reset-factory", action="store_true", help="Reset channel calibration to factory defaults and exit")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    dmm = bench_hw.Keysight34465A(ip=args.dmm_ip)
    print(f"DMM: {dmm.idn()}")
    com, ser, p = hil_test.open_psu()

    try:
        print(f"PSU ({com}): {p.query('*IDN?')}")
        p.write("*CLS;*RST")
        time.sleep(0.3)

        # Verify CAL:SEC lock rejects unauthorized writes (L8: explicit raise, never assert)
        if p.query("CAL:SEC:STAT?") != "1":
            raise RuntimeError("CAL:SEC should start locked")
        p.write("CAL:SAVE")
        err = p.query("SYST:ERR?")
        if not err.startswith("-200"):
            raise RuntimeError(f"Expected -200 while locked, got {err}")
        p.write("*CLS")

        if args.reset_factory:
            p.write(f"INST:NSEL {args.channel};CAL:SEC:STAT OFF,{CAL_PIN};CAL:DEF;CAL:SEC:STAT ON")
            p.check_no_err("reset factory")
            print(f"CH{args.channel} restored to factory EEPROM calibration.")
            return 0

        # 1. Read active calibration WITHOUT erasing Flash (M8: non-destructive on abort!)
        p.write(f"INST:NSEL {args.channel}")
        saved_iset = read_cal_coef(p, "ISET")
        saved_iact = read_cal_coef(p, "IACT")
        g0_vset, o0_vset, src_s = read_cal_coef(p, "VSET")
        g0_vact, o0_vact, src_a = read_cal_coef(p, "VACT")
        k2s_0, k2a_0 = (int(x) for x in p.query("CAL:QUAD?").split(","))
        print(f"Before CH{args.channel} VSET: gain={g0_vset} off={o0_vset} k2={k2s_0:+d} ({src_s})")
        print(f"Before CH{args.channel} VACT: gain={g0_vact} off={o0_vact} k2={k2a_0:+d} ({src_a})")
        if saved_iset[2] == "USER" or saved_iact[2] == "USER":
            print(f"Preserved CH{args.channel} current cal: ISET={saved_iset}, IACT={saved_iact}")

        # 2. Capture calibration data points (7 points for quadratic, 5 for linear)
        cal_pts = [1.0, 5.0, 10.0, 20.0, 30.0, 36.0, 41.0] if args.quadratic else [2.0, 10.0, 20.0, 30.0, 40.0]
        ver_pts = [0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 20.0, 30.0, 40.0, 42.0]

        wait_discharge(dmm, target_v=0.1)
        p.write(f"INST:NSEL {args.channel};CURR 0.500;VOLT 0;OUTP ON")
        time.sleep(0.3)

        duties: list[float] = []
        v_raw_true: list[float] = []
        v_os16_list: list[float] = []

        print(f"\n[1] Measuring 5-point calibration curve on CH{args.channel}...")
        for v_set in cal_pts:
            p.write(f"VOLT {v_set:.3f}")
            time.sleep(1.05)
            rng = 10.0 if v_set <= 9.5 else 100.0
            v_dmm = dmm.meas_vdc(range_v=rng, nplc=2.0)
            # Average 4 CAL:RAW? reads for sub-LSB v_os16 accuracy
            vos_samples = []
            vset_raw = 0
            for _ in range(4):
                r = read_cal_raw(p)
                vos_samples.append(r[0])
                vset_raw = r[4]
                time.sleep(0.06)
            v_os16_avg = sum(vos_samples) / len(vos_samples)
            duty14 = ((vset_raw * g0_vset + 32768) >> 16) + o0_vset + quad_bow_c(vset_raw, k2s_0)
            v_true_cnt = v_dmm * RAW_FS / NOM_V
            duties.append(float(duty14))
            v_raw_true.append(v_true_cnt)
            v_os16_list.append(v_os16_avg)
            print(f"  Set {v_set:5.2f}V (raw={vset_raw:5d}, duty14={duty14:5d}) -> DMM={v_dmm:9.6f}V, v_os16={v_os16_avg:7.1f}")

        p.write(f"INST:NSEL {args.channel};VOLT 0;OUTP OFF")

        # 3. Compute optimal integer {gain, offset[, k2]} via shared production OLS fit
        new_g_vset, new_o_vset, new_k2_vset, new_g_vact, new_o_vact, new_k2_vact = fit_voltage_cal(
            v_raw_true, duties, v_os16_list, quadratic=args.quadratic
        )

        print(f"\n[2] Computed calibrated CH{args.channel} coefficients:")
        print(f"  VSET: gain={new_g_vset} (was {g0_vset}), offset={new_o_vset:+d} (was {o0_vset:+d}), k2={new_k2_vset:+d}")
        print(f"  VACT: gain={new_g_vact} (was {g0_vact}), offset={new_o_vact:+d} (was {o0_vact:+d}), k2={new_k2_vact:+d}")

        # 4. Unlock CAL:SEC, push new VSET & VACT coefficients to RAM riser
        p.write(f"INST:NSEL {args.channel}")
        p.write(f"CAL:SEC:STAT OFF,{CAL_PIN}")
        p.check_no_err("unlock")
        p.write(f"CAL:COEF VSET,{new_g_vset},{new_o_vset}")
        p.check_no_err("set VSET")
        p.write(f"CAL:COEF VACT,{new_g_vact},{new_o_vact}")
        p.check_no_err("set VACT")
        # Always write CAL:QUAD (0,0 in linear mode) so active k2 is never double-applied (N1)
        p.write(f"CAL:QUAD {new_k2_vset},{new_k2_vact}")
        p.check_no_err("set QUAD")

        # Optional zero-load IACT offset trim on --channel ONLY (M8: refuse overwriting USER IACT unless forced)
        if args.zero_current:
            zch = args.channel
            p.write(f"INST:NSEL {zch};OUTP OFF")
            time.sleep(0.25)
            gi, oi, src_i = read_cal_coef(p, "IACT")
            if src_i == "USER" and not args.force_zero_current:
                print(f"\n[2b] Skipping --zero-current on CH{zch} (IACT is already USER; pass --force-zero-current to override)")
            else:
                print(f"\n[2b] Zero-load IACT offset calibration on CH{zch} (waiting for bulk cap discharge first)...")
                wait_discharge(dmm, target_v=0.05)
                time.sleep(0.5)
                ios_s = []
                isgn_before = 0
                for _ in range(6):
                    r = read_cal_raw(p)
                    ios_s.append(r[1])
                    isgn_before = r[3]
                    time.sleep(0.05)
                ios_avg = sum(ios_s) / len(ios_s)
                scaled = int(round((ios_avg * gi) / 131072.0))
                new_oi = -scaled
                p.write(f"CAL:COEF IACT,{gi},{new_oi}")
                p.check_no_err(f"set IACT ch{zch}")
                time.sleep(0.35)
                isgn_after = read_cal_raw(p)[3]
                print(f"  CH{zch} IACT: gain={gi}, off {oi:+d} -> {new_oi:+d} | 0-load isgn: {isgn_before:+d} -> {isgn_after:+d} counts ({isgn_after*6000/25600:+.2f} mA)")

        # 5. Persist to Sector 15 NVM and re-lock CAL:SEC
        p.write("CAL:SAVE")
        p.check_no_err("CAL:SAVE")
        p.write("CAL:SEC:STAT ON")
        p.check_no_err("lock")
        print(f"  Saved to Sector 15: {p.query('SYST:NVM:INFO?')}")

        # 6. Full post-calibration 10-point verification sweep (0.5 V .. 42.0 V)
        wait_discharge(dmm, target_v=0.2)
        max_set, max_meas = verify_sweep(p, dmm, args.channel, ver_pts, "POST-CALIBRATION 10-POINT VERIFICATION")

        if max_set > 25.0 or max_meas > 25.0:
            raise AssertionError(f"Post-cal error exceeded 25 mV (0.06% FS) budget: set={max_set:.2f}mV meas={max_meas:.2f}mV")

        # 7. Optional Shelly cold power-cycle persistence check
        if args.cold_verify:
            print("\n[3] Verifying calibration persistence across Shelly cold power-cycle...")
            p.write("*RST")
            ser.close()
            bench_hw.ShellyOutlet().power_cycle(off_sec=4.0, settle_sec=4.5)
            com, ser, p = hil_test.open_psu()
            p.write(f"INST:NSEL {args.channel}")
            cg_s, co_s, cs_s = read_cal_coef(p, "VSET")
            cg_a, co_a, cs_a = read_cal_coef(p, "VACT")
            cg_is, co_is, cs_is = read_cal_coef(p, "ISET")
            cg_ia, co_ia, cs_ia = read_cal_coef(p, "IACT")
            cquad = p.query("CAL:QUAD?")
            print(f"  Post-cold-boot CH{args.channel} VSET: {cg_s},{co_s},{cs_s}")
            print(f"  Post-cold-boot CH{args.channel} VACT: {cg_a},{co_a},{cs_a}")
            print(f"  Post-cold-boot CH{args.channel} QUAD: {cquad}")
            print(f"  Post-cold-boot CH{args.channel} ISET: {cg_is},{co_is},{cs_is} | IACT: {cg_ia},{co_ia},{cs_ia}")
            if (cg_s, co_s, cs_s) != (new_g_vset, new_o_vset, "USER"):
                raise RuntimeError("VSET did not persist!")
            if (cg_a, co_a, cs_a) != (new_g_vact, new_o_vact, "USER"):
                raise RuntimeError("VACT did not persist!")
            if cquad != f"{new_k2_vset},{new_k2_vact}":
                raise RuntimeError(f"QUAD did not persist: {cquad} (expected {new_k2_vset},{new_k2_vact})")
            if saved_iset[2] == "USER" and (cg_is, co_is, cs_is) != saved_iset:
                raise RuntimeError("Preserved ISET lost!")
            if saved_iact[2] == "USER" and not args.zero_current and (cg_ia, co_ia, cs_ia) != saved_iact:
                raise RuntimeError("Preserved IACT lost!")
            # Quick 10 V spot-check on Keysight 34465A after cold boot
            p.write(f"INST:NSEL {args.channel};CURR 0.500;VOLT 10.000;OUTP ON")
            time.sleep(1.0)
            dm10 = dmm.meas_vdc(range_v=10.0, nplc=2.0)
            pm10 = float(p.query("MEAS:VOLT?"))
            p.write("*RST")
            print(f"  Cold-boot 10.000 V spot-check: DMM={dm10:.6f} V (set={(dm10-10)*1e3:+.2f} mV), PSU={pm10:.3f} V (meas={(pm10-dm10)*1e3:+.2f} mV)")
            if not (abs((dm10 - 10.0) * 1e3) < 15.0 and abs((pm10 - dm10) * 1e3) < 15.0):
                raise RuntimeError("Cold-boot 10 V spot-check exceeded 15 mV budget")

        print("\nCALIBRATION & VERIFICATION PASSED 100%!")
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
