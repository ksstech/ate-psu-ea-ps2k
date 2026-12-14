#!/usr/bin/env python3
"""Increment 2 live bench verification (Front 0.5.2-rc2 + OpenRiser v5.06).

Wiring expected: PSU OUT2 connected to Keysight 34465A DCV (192.168.1.51:5025).
Verifies H3/A1 (12 s USB host read-stall), M3/A3 (tracking contract), A2 (remote
consistency), M4 (shadow cal vs *SAV across reboot), M5 (parser overflow/unit),
M9 (>199-byte line overrun -> -363), L4 (8-entry -350 error queue), M10/R3 (*OPC?).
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


def parse_sys_kv(lines):
    for ln in lines:
        if ln.startswith("SYS:"):
            return dict(re.findall(r"(\w+)=([^\s]+)", ln))
    raise RuntimeError(f"Missing SYS: line in {lines}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-dmm", action="store_true")
    args = ap.parse_args()

    dmm = None
    if not args.no_dmm:
        dmm = bench_hw.Keysight34465A()
        print("DMM (on OUT2):", dmm.idn())

    com, ser, psu, idn = wait_for_psu()
    print(f"PSU ({com}): {idn}")

    try:
        fw = psu.query("SYST:FW:VER?")
        print("SYST:FW:VER? ->", fw)
        if not fw.startswith("0.5."):
            raise RuntimeError(f"Unexpected FW version: {fw}")
        psu.write("*RST")
        time.sleep(0.25)
        drain_errors(psu)
        print(f"[PASS] 1. Identity & clean boot ({fw})")

        # 2. H3 + A1: 12-second USB host read-stall while OUT2 is ON @ 5.000 V
        print("\n--- H3/A1: 12 s USB Read-Stall With OUT2 ON @ 5.000 V ---")
        psu.write("INST:NSEL 2;VOLT 5.000;CURR 1.000;OUTP ON")
        time.sleep(0.9)
        sys_pre = parse_sys_kv(psu.query_block("DIAG:STATE?"))
        up_pre  = int(sys_pre["up_ms"])
        v_pre   = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        print(f"Pre-stall: up_ms={up_pre} OUT2={v_pre:.5f} V txdrop={sys_pre['txdrop']}")
        if abs(v_pre - 5.0) > 0.025:
            raise RuntimeError(f"H3 setup failed: OUT2={v_pre}")

        # Flood DIAG:STATE? without reading a single byte for 12 seconds
        t_start = time.monotonic()
        v_samples = []
        sent = 0
        while time.monotonic() - t_start < 12.2:
            psu.write("DIAG:STATE?")
            sent += 1
            if dmm and (sent % 8 == 1):
                v_now = dmm.meas_vdc()
                v_samples.append(v_now)
                if abs(v_now - 5.0) > 0.025:
                    raise RuntimeError(f"H3 FAIL: OUT2 dropped during USB stall! V={v_now:.5f}")
            time.sleep(0.18)

        # Drain unread USB RX buffer and verify PSU never reset, stayed on COM17, OUT2 still ON
        ser.drain()
        time.sleep(0.15)
        ser.drain()
        idn_post = psu.query("*IDN?")
        sys_post = parse_sys_kv(psu.query_block("DIAG:STATE?"))
        up_post  = int(sys_post["up_ms"])
        out_post = psu.query("OUTP?")
        v_post   = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        print(f"Post-stall: sent={sent} up_ms={up_pre}->{up_post} (+{up_post - up_pre} ms) OUTP={out_post} V={v_post:.5f} V txdrop={sys_post['txdrop']} DMM_min={min(v_samples) if v_samples else v_post:.5f}")
        if "0.5." not in idn_post or out_post != "1" or (up_post - up_pre) < 11500:
            raise RuntimeError(f"H3 FAIL: reset or output drop! idn={idn_post} out={out_post} dup={up_post - up_pre}")
        psu.write("OUTP OFF")
        time.sleep(0.3)
        print("[PASS] 2. H3/A1 12 s USB read-stall: OUT2 stayed 5.000 V, zero WWDT reset, zero updater entry")

        # 3. M3 + A3: Tracking contract (safe enable forces OFF + mirrors limits + coupled alarm)
        print("\n--- M3/A3: Tracking Contract ---")
        psu.write("OUTP:ALL OFF")
        time.sleep(0.3)
        psu.write("INST:NSEL 1;VOLT 5.000;CURR 1.200;VOLT:PROT 15.000;CURR:PROT 3.000;VOLT:SLEW 12.0;POW:LIM 40.0;OUTP ON")
        time.sleep(0.6)
        psu.write("INST:NSEL 2;VOLT 1.000")
        if psu.query("OUTP:ALL?") != "1,0":
            raise RuntimeError(f"M3 setup expected 1,0, got {psu.query('OUTP:ALL?')}")

        # Enable tracking: MUST force both OFF (never energise CH2!) and mirror all limits
        v2_before_trac = dmm.meas_vdc() if dmm else float(psu.query("INST:NSEL 2;MEAS:VOLT?"))
        psu.write("OUTP:TRAC ON")
        time.sleep(0.3)
        all_after_trac = psu.query("OUTP:ALL?")
        v2_after_trac  = dmm.meas_vdc() if dmm else float(psu.query("INST:NSEL 2;MEAS:VOLT?"))
        psu.write("INST:NSEL 2")
        v2_set  = float(psu.query("VOLT?"))
        ovp2    = float(psu.query("VOLT:PROT?"))
        ocp2    = float(psu.query("CURR:PROT?"))
        slew2   = float(psu.query("VOLT:SLEW?"))
        plim2   = float(psu.query("POW:LIM?"))
        print(f"On TRAC ON: OUTP:ALL={all_after_trac} OUT2_DMM={v2_before_trac:.4f}->{v2_after_trac:.4f} V CH2_mirrored=({v2_set}V, OVP={ovp2}, OCP={ocp2}, SLEW={slew2}, PLIM={plim2})")
        if all_after_trac != "0,0" or v2_after_trac > v2_before_trac + 0.05:
            raise RuntimeError(f"M3 FAIL: TRAC ON energised output! all={all_after_trac} V2={v2_before_trac}->{v2_after_trac}")
        if abs(v2_set - 5.0) > 0.01 or abs(ovp2 - 15.0) > 0.05 or abs(ocp2 - 3.0) > 0.02 or abs(slew2 - 12.0) > 0.2 or abs(plim2 - 40.0) > 0.5:
            raise RuntimeError("A3 FAIL: CH2 did not mirror CH1 limits on TRAC ON!")

        # Turn both ON in tracking mode, then trip CH1 OTP -> BOTH must drop OFF!
        psu.write("INST:NSEL 1;VOLT:SLEW 0;POW:LIM 0;VOLT 3.000;OUTP ON")
        time.sleep(0.8)
        v2_on = dmm.meas_vdc() if dmm else float(psu.query("MEAS:VOLT?"))
        if psu.query("OUTP:ALL?") != "1,1" or abs(v2_on - 3.0) > 0.025:
            raise RuntimeError(f"M3 tracking ON failed: all={psu.query('OUTP:ALL?')} V2={v2_on}")

        psu.write("CAL:SEC:STAT OFF,2342;INST:NSEL 1;DIAG:RISER:FAULT OTP,12800")
        time.sleep(0.35)
        all_trip = psu.query("OUTP:ALL?")
        v2_trip  = dmm.meas_vdc() if dmm else float(psu.query("INST:NSEL 2;MEAS:VOLT?"))
        print(f"CH1 OTP trip in tracking: OUTP:ALL={all_trip} OUT2_DMM={v2_trip:.4f} V")
        if all_trip != "0,0":
            raise RuntimeError(f"M3 FAIL: CH2 stayed ON after CH1 alarm in tracking! all={all_trip}")
        psu.write("INST:NSEL 1;DIAG:RISER:FAULT OFF;OUTP:PROT:CLE;OUTP:TRAC OFF")
        time.sleep(0.25)
        print("[PASS] 3. M3/A3 tracking: safe OFF on enable, full limit mirroring, coupled CH1->CH2 alarm shutdown")

        # 4. A2: Remote-mode consistency
        print("\n--- A2: Remote-Mode Rule ---")
        psu.write("SYST:LOC")
        _ = psu.query("MEAS:VOLT?")
        if parse_sys_kv(psu.query_block("DIAG:STATE?"))["rem"] != "0":
            raise RuntimeError("A2 FAIL: read-only query set g_remote=1")
        for mut_cmd in ("VOLT:SLEW 0", "POW:LIM 0", "OUTP:PROT:CLE"):
            psu.write("SYST:LOC")
            psu.write(mut_cmd)
            if parse_sys_kv(psu.query_block("DIAG:STATE?"))["rem"] != "1":
                raise RuntimeError(f"A2 FAIL: {mut_cmd!r} did not set g_remote=1")
        print("[PASS] 4. A2 remote-mode rule verified (queries leave rem=0, mutating commands set rem=1)")

        # 5. M5 + M9 + L4: Parsers, unit check, >199-byte overrun (-363), 8-entry -350 queue
        print("\n--- M5 / M9 / L4: Parser Hardening, Line Overrun & Error Queue ---")
        drain_errors(psu)
        psu.write("INST:NSEL 2;VOLT 3.000")
        for bad_cmd, want_prefix in [
            ("VOLT 4294968", "-222,"),
            ("VOLT 8589935", "-222,"),
            ("VOLT 5A",      "-100,"),
            ("CURR 1V",      "-100,"),
        ]:
            psu.write(bad_cmd)
            e = psu.query("SYST:ERR?")
            if not e.startswith(want_prefix):
                raise RuntimeError(f"M5 FAIL: {bad_cmd!r} -> expected {want_prefix}, got {e}")
        if abs(float(psu.query("VOLT?")) - 3.0) > 0.005:
            raise RuntimeError(f"M5 FAIL: invalid commands mutated VOLT? -> {psu.query('VOLT?')}")

        # Valid matching unit suffix & rounding
        psu.write("VOLT 5.000V")
        e_ok = psu.query("SYST:ERR?")
        if not e_ok.startswith("0,") or abs(float(psu.query("VOLT?")) - 5.0) > 0.005:
            raise RuntimeError(f"M5 FAIL: valid 'VOLT 5.000V' failed: err={e_ok} V={psu.query('VOLT?')}")

        # CAL:COEF integer overflow
        psu.write("CAL:SEC:STAT OFF,2342")
        psu.write("CAL:COEF VSET,4294977296,0")
        e_cal_ovf = psu.query("SYST:ERR?")
        if not e_cal_ovf.startswith("-222,"):
            raise RuntimeError(f"M5 FAIL: CAL:COEF overflow expected -222, got {e_cal_ovf}")

        # M9: >199-byte line must be discarded and return -363 without executing VOLT 1.000
        long_line = "INST:NSEL 2;" + (" " * 205) + "VOLT 1.000"
        psu.write(long_line)
        time.sleep(0.1)
        e_ovf = psu.query("SYST:ERR?")
        v_after_ovf = float(psu.query("VOLT?"))
        print(f"M9 >199 B line: ERR={e_ovf} VOLT?={v_after_ovf} (expected 5.000)")
        if not e_ovf.startswith("-363,") or abs(v_after_ovf - 5.0) > 0.005:
            raise RuntimeError(f"M9 FAIL: err={e_ovf} V={v_after_ovf}")

        # L4: 8-entry queue with -350 overflow on 9th error
        drain_errors(psu)
        for i in range(9):
            psu.write(f"BADCMD{i}")
        q_errs = drain_errors(psu)
        print(f"L4 9-error queue ({len(q_errs)} entries): last={q_errs[-1]}")
        if len(q_errs) != 8 or not q_errs[-1].startswith("-350,"):
            raise RuntimeError(f"L4 FAIL: expected 8 entries ending in -350, got {q_errs}")
        print("[PASS] 5. M5/M9/L4 parsers, -222 overflow, unit check, -363 line overrun, 8-entry -350 queue")

        # 6. M10 + R3: Real *OPC? waiting for dirty OVP/OCP flush + fresh 0x17
        print("\n--- M10/R3: Real *OPC? Semantics ---")
        psu.write("INST:NSEL 2;VOLT:PROT 20.000;CURR:PROT 3.000;VOLT 5.000;OUTP ON")
        t0 = time.monotonic()
        opc = psu.query("*OPC?")
        dt_ms = (time.monotonic() - t0) * 1000.0
        out_opc = psu.query("OUTP?")
        print(f"*OPC? -> {opc!r} in {dt_ms:.1f} ms, immediate OUTP?={out_opc}")
        if opc != "1" or dt_ms < 20.0 or out_opc != "1":
            raise RuntimeError(f"M10 FAIL: opc={opc} dt={dt_ms:.1f}ms out={out_opc}")
        psu.write("OUTP OFF;*WAI")
        print("[PASS] 6. M10/R3 *OPC? waited for riser sync & dirty flush ({:.1f} ms) and confirmed OUTP=1".format(dt_ms))

        # 7. M4: Uncommitted CAL:COEF must NOT be persisted by *SAV across reboot
        print("\n--- M4: Shadow Working Cal vs *SAV Across Reboot ---")
        psu.write("INST:NSEL 2")
        cal_orig = psu.query("CAL:COEF? VSET")
        parts = cal_orig.split(",")
        g0, o0 = int(parts[0]), int(parts[1])
        psu.write("CAL:SEC:STAT OFF,2342")
        psu.write(f"CAL:COEF VSET,{g0},{o0 + 3}")
        cal_trial = psu.query("CAL:COEF? VSET")
        psu.write("CAL:SEC:STAT ON")
        psu.write("*SAV 0")
        time.sleep(0.2)
        print(f"Committed={cal_orig} -> Trial={cal_trial} -> *SAV 0 -> SYST:REBOOT...")
        psu.write("SYST:REBOOT")
        ser.close()
        time.sleep(1.5)
        com, ser, psu, idn = wait_for_psu()
        psu.write("INST:NSEL 2")
        cal_after_reboot = psu.query("CAL:COEF? VSET")
        print(f"After reboot: CAL:COEF? VSET -> {cal_after_reboot}")
        if cal_after_reboot != cal_orig:
            raise RuntimeError(f"M4 FAIL: *SAV persisted uncommitted cal! orig={cal_orig} after={cal_after_reboot}")
        print("[PASS] 7. M4 uncommitted CAL:COEF was NOT persisted by *SAV across reboot")

        # 8. N15 + N12: 20x single-line OUTP:PROT:CLE;*OPC?;OUTP ON;SYST:ERR? + WDT-while-ON refusal
        print("\n--- N15 + N12: 20x Single-Line ACK+*OPC?+ON Across Both Channels & WDT Guard ---")
        psu.write("*RST")
        time.sleep(0.3)
        drain_errors(psu)
        psu.write("CAL:SEC:STAT OFF,2342")
        for rep in range(20):
            ch = 1 if (rep % 2 == 0) else 2
            if psu.query(f"INST:NSEL {ch};VOLT 2.000;CURR 0.500;OUTP ON;*OPC?") != "1":
                raise RuntimeError(f"N15 setup FAIL CH{ch} rep {rep}: *OPC? failed")
            # N12 check on first rep per channel: WDT injection must be refused while ON
            if rep < 2:
                psu.write("DIAG:RISER:FAULT WDT")
                wdt_err = psu.query("SYST:ERR?")
                if not wdt_err.startswith("-200,"):
                    raise RuntimeError(f"N12 FAIL CH{ch}: WDT while ON returned {wdt_err!r}")
            # Trip OPP latch via guarded injection, wait for trip to propagate, clear injection
            psu.write("DIAG:RISER:FAULT OPP")
            inj_err = psu.query("SYST:ERR?")
            if not inj_err.startswith("0,"):
                raise RuntimeError(f"N15 setup FAIL CH{ch} rep {rep}: OPP inj err={inj_err!r}")
            t_trip = time.monotonic()
            while time.monotonic() - t_trip < 1.5:
                if psu.query("OUTP?") == "0":
                    break
                time.sleep(0.04)
            if psu.query("OUTP?") != "0":
                raise RuntimeError(f"N15 setup FAIL CH{ch} rep {rep}: OPP did not trip OFF")
            psu.write("DIAG:RISER:FAULT OFF")
            # Vary phase relative to 25 ms/ch poll cadence (0..45 ms)
            time.sleep(((rep * 7) % 45) / 1000.0)
            # Single-line hard case: must return "1" then '0,"No error"' and OUTP?=1
            psu.write("OUTP:PROT:CLE;*OPC?;OUTP ON;SYST:ERR?")
            opc_line = psu.ser.readline(timeout=1.5).strip()
            err_line = psu.ser.readline(timeout=1.5).strip()
            out_line = psu.query("*WAI;OUTP?")
            if opc_line != "1" or not err_line.startswith("0,") or out_line != "1":
                raise RuntimeError(
                    f"N15 FAIL rep={rep} CH{ch}: opc={opc_line!r} err={err_line!r} out={out_line!r}"
                )
            psu.query("OUTP OFF;*OPC?")
        psu.write("CAL:SEC:STAT ON")
        print("[PASS] 8. N15 20/20 single-line OUTP:PROT:CLE;*OPC?;OUTP ON;SYST:ERR? passed + N12 WDT-while-ON refused (-200)")

        # 9. N4: Line-level atomic TX under stall WITHOUT purge (every line must match ^\d+\.\d{3}$)
        print("\n--- N4: Line-Atomic TX Under Stall (No Purge, Regex Check) ---")
        psu.write("*RST")
        time.sleep(0.25)
        psu.write("INST:NSEL 2;VOLT 5.000;CURR 0.500;OUTP ON;*WAI")
        time.sleep(0.2)
        sys_n4_pre = parse_sys_kv(psu.query_block("DIAG:STATE?"))
        drop_pre = int(sys_n4_pre["txdrop"])
        # Flood 300x10 chained MEAS:VOLT? (~21,000 B > Windows usbser.sys RX buf + 1 KB TX ring)
        chain10 = ";".join(["MEAS:VOLT?"] * 10)
        for _ in range(300):
            psu.write(chain10)
            time.sleep(0.008)
        # Do NOT purge! Read every single line that arrives until timeout
        pat = re.compile(r"^\d+\.\d{3}$")
        n4_lines = []
        n4_bad = []
        while True:
            try:
                ln = psu.ser.readline(timeout=0.35).strip()
            except Exception:
                break
            if not ln:
                break
            n4_lines.append(ln)
            if not pat.match(ln):
                n4_bad.append(ln)
        sys_n4_post = parse_sys_kv(psu.query_block("DIAG:STATE?"))
        drop_post = int(sys_n4_post["txdrop"])
        psu.write("OUTP OFF;*WAI")
        print(f"N4 stall (no purge): lines_read={len(n4_lines)}, failed={len(n4_bad)}, txdrop={drop_pre}->{drop_post}")
        if len(n4_lines) < 100 or len(n4_bad) > 0 or drop_post <= drop_pre:
            raise RuntimeError(f"N4 FAIL: read={len(n4_lines)} bad={n4_bad[:5]} txdrop={drop_pre}->{drop_post}")
        print("[PASS] 9. N4 line-atomic TX verified under real TX-ring overflow without purge (0 malformed lines)")

        # 10. N17: Tracking mode OUTP:PROT:CLE acknowledges both channels (CH2 tripped, CH1 selected)
        print("\n--- N17: Tracking OUTP:PROT:CLE Both-Channel Ack ---")
        psu.write("*RST")
        time.sleep(0.25)
        drain_errors(psu)
        psu.write("CAL:SEC:STAT OFF,2342")
        psu.write("INST:NSEL 1;VOLT 2.000;CURR 0.500;OUTP:TRAC ON")
        psu.query("OUTP ON;*OPC?")
        psu.write("INST:NSEL 2;DIAG:RISER:FAULT OPP")
        t_trip = time.monotonic()
        while time.monotonic() - t_trip < 1.5:
            if psu.query("OUTP:ALL?") == "0,0":
                break
            time.sleep(0.04)
        if psu.query("OUTP:ALL?") != "0,0":
            raise RuntimeError("N17 setup FAIL: CH2 OPP did not trip both channels OFF")
        psu.write("DIAG:RISER:FAULT OFF")
        # Select CH1 (un-faulted channel) and clear + re-enable on a single line
        psu.write("INST:NSEL 1;OUTP:PROT:CLE;*OPC?;OUTP ON;SYST:ERR?")
        opc_n17 = psu.ser.readline(timeout=1.5).strip()
        err_n17 = psu.ser.readline(timeout=1.5).strip()
        all_n17 = psu.query("*WAI;OUTP:ALL?")
        psu.write("OUTP:ALL OFF;OUTP:TRAC OFF;*WAI")
        print(f"N17 tracking clear (CH2 tripped, CH1 selected): opc={opc_n17!r} err={err_n17!r} OUTP:ALL?={all_n17!r}")
        if opc_n17 != "1" or not err_n17.startswith("0,") or all_n17 != "1,1":
            raise RuntimeError(f"N17 FAIL: opc={opc_n17} err={err_n17} all={all_n17}")
        print("[PASS] 10. N17 tracking OUTP:PROT:CLE cleared CH2 from CH1 and re-enabled both outputs")

        # 11. N12 positive path: WDT injection while OFF resets riser safely and latches fault
        print("\n--- N12 Positive Path: WDT Injection While OFF ---")
        psu.write("INST:NSEL 1;OUTP OFF;*WAI")
        drain_errors(psu)
        psu.write("DIAG:RISER:FAULT WDT")
        wdt_ok = psu.query("SYST:ERR?")
        if not wdt_ok.startswith("0,"):
            raise RuntimeError(f"N12 positive FAIL: WDT while OFF returned {wdt_ok!r}")
        time.sleep(0.75)
        r_lines = psu.query_block("DIAG:RISER?")
        r1_line = r_lines[0] if r_lines else ""
        errs_wdt = drain_errors(psu)
        psu.write("OUTP:PROT:CLE;*WAI")
        psu.write("CAL:SEC:STAT ON")
        print(f"N12 WDT-while-OFF: {r1_line} | errs={errs_wdt}")
        if "wdt=1" not in r1_line or not any(e.startswith("-310,") for e in errs_wdt):
            raise RuntimeError(f"N12 positive FAIL: expected wdt=1 and -310, got {r1_line} / {errs_wdt}")
        print("[PASS] 11. N12 WDT-while-OFF positive path verified (wdt=1, -310, recovered)")

        # Clean reset & save default clean settings so unit stays tidy
        psu.write("*RST")
        time.sleep(0.25)
        errs = drain_errors(psu)
        if errs:
            raise RuntimeError(f"Residual SCPI errors: {errs}")
        print("\n=== ALL INCREMENT 2 LIVE BENCH CHECKS PASSED ===")
    finally:
        try:
            psu.write("*RST")
            ser.close()
        except Exception:
            pass


if __name__ == "__main__":
    main()
