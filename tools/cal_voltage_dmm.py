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
    ap.add_argument("--zero-current", action="store_true", help="Also zero-calibrate IACT offset on CH1 & CH2 at 0 load")
    ap.add_argument("--cold-verify", action="store_true", help="Power-cycle via Shelly after save to verify persistence")
    ap.add_argument("--reset-factory", action="store_true", help="Reset channel calibration to factory defaults and exit")
    args = ap.parse_args()

    dmm = bench_hw.Keysight34465A(ip=args.dmm_ip)
    print(f"DMM: {dmm.idn()}")
    com, ser, p = hil_test.open_psu()

    try:
        print(f"PSU ({com}): {p.query('*IDN?')}")
        p.write("*CLS;*RST")
        time.sleep(0.3)

        # Verify CAL:SEC lock rejects unauthorized writes
        assert p.query("CAL:SEC:STAT?") == "1", "CAL:SEC should start locked"
        p.write("CAL:SAVE")
        err = p.query("SYST:ERR?")
        assert err.startswith("-200"), f"Expected -200 while locked, got {err}"
        p.write("*CLS")

        if args.reset_factory:
            p.write(f"INST:NSEL {args.channel};CAL:SEC:STAT OFF,{CAL_PIN};CAL:DEF;CAL:SEC:STAT ON")
            p.check_no_err("reset factory")
            print(f"CH{args.channel} restored to factory EEPROM calibration.")
            return 0

        # 1. Reset target channel to factory coefficients so baseline is repeatable
        p.write(f"INST:NSEL {args.channel};CAL:SEC:STAT OFF,{CAL_PIN};CAL:DEF")
        p.check_no_err("reset baseline")
        time.sleep(0.2)
        g0_vset, o0_vset, src_s = read_cal_coef(p, "VSET")
        g0_vact, o0_vact, src_a = read_cal_coef(p, "VACT")
        print(f"Before CH{args.channel} VSET: gain={g0_vset} off={o0_vset} ({src_s})")
        print(f"Before CH{args.channel} VACT: gain={g0_vact} off={o0_vact} ({src_a})")

        # 2. Capture calibration data points (2 V, 10 V, 20 V, 30 V, 40 V)
        cal_pts = [2.0, 10.0, 20.0, 30.0, 40.0]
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
            duty14 = ((vset_raw * g0_vset + 32768) >> 16) + o0_vset
            v_true_cnt = v_dmm * RAW_FS / NOM_V
            duties.append(float(duty14))
            v_raw_true.append(v_true_cnt)
            v_os16_list.append(v_os16_avg)
            print(f"  Set {v_set:5.2f}V (raw={vset_raw:5d}, duty14={duty14:5d}) -> DMM={v_dmm:9.6f}V, v_os16={v_os16_avg:7.1f}")

        p.write(f"INST:NSEL {args.channel};VOLT 0;OUTP OFF")

        # 3. Compute optimal integer {gain, offset} via OLS
        slope_s, int_s = ols_fit(v_raw_true, duties)
        new_g_vset = int(round(slope_s * 65536.0))
        new_o_vset = int(round(int_s))

        slope_a, int_a = ols_fit(v_os16_list, v_raw_true)
        new_g_vact = int(round(slope_a * 131072.0))
        new_o_vact = int(round(int_a))

        print(f"\n[2] Computed calibrated CH{args.channel} coefficients:")
        print(f"  VSET: gain={new_g_vset} (was {g0_vset}), offset={new_o_vset:+d} (was {o0_vset:+d})")
        print(f"  VACT: gain={new_g_vact} (was {g0_vact}), offset={new_o_vact:+d} (was {o0_vact:+d})")

        # 4. Unlock CAL:SEC, push new VSET & VACT coefficients to RAM riser
        p.write(f"INST:NSEL {args.channel}")
        p.write(f"CAL:SEC:STAT OFF,{CAL_PIN}")
        p.check_no_err("unlock")
        p.write(f"CAL:COEF VSET,{new_g_vset},{new_o_vset}")
        p.check_no_err("set VSET")
        p.write(f"CAL:COEF VACT,{new_g_vact},{new_o_vact}")
        p.check_no_err("set VACT")

        # Optional zero-load IACT offset calibration on CH1 & CH2
        if args.zero_current:
            print("\n[2b] Zero-load IACT offset calibration (waiting for bulk cap discharge first)...")
            wait_discharge(dmm, target_v=0.05)
            time.sleep(0.5)
            for zch in (1, 2):
                p.write(f"INST:NSEL {zch};OUTP OFF")
                time.sleep(0.25)
                gi, oi, _ = read_cal_coef(p, "IACT")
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
            print(f"  Post-cold-boot CH{args.channel} VSET: {cg_s},{co_s},{cs_s}")
            print(f"  Post-cold-boot CH{args.channel} VACT: {cg_a},{co_a},{cs_a}")
            assert (cg_s, co_s, cs_s) == (new_g_vset, new_o_vset, "USER"), "VSET did not persist!"
            assert (cg_a, co_a, cs_a) == (new_g_vact, new_o_vact, "USER"), "VACT did not persist!"
            # Quick 10 V spot-check on Keysight 34465A after cold boot
            p.write(f"INST:NSEL {args.channel};CURR 0.500;VOLT 10.000;OUTP ON")
            time.sleep(1.0)
            dm10 = dmm.meas_vdc(range_v=10.0, nplc=2.0)
            pm10 = float(p.query("MEAS:VOLT?"))
            p.write("*RST")
            print(f"  Cold-boot 10.000 V spot-check: DMM={dm10:.6f} V (set={(dm10-10)*1e3:+.2f} mV), PSU={pm10:.3f} V (meas={(pm10-dm10)*1e3:+.2f} mV)")
            assert abs((dm10 - 10.0) * 1e3) < 15.0 and abs((pm10 - dm10) * 1e3) < 15.0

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
