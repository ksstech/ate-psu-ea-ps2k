#!/usr/bin/env python3
"""Structured phased front-panel HMI qualification tool for EA-PS2342-06B OpenFW.

Coordinates each physical front-panel action step-by-step, verifies the internal MCU state
via native SCPI (VOLT?, CURR?, OUTP?, OUTP:TRAC?, MEAS:VOLT?, DIAG:STATE?, DIAG:LCD?),
and captures user visual confirmation or mismatch notes into backups/front_panel_report.txt.
"""

import argparse
import re
import sys
import time
from datetime import datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hil_test

# Exact bitmasks from firmware/app/display.h
FLAG_BITS = [
    (0, "ON"), (1, "OFF"), (2, "CV"), (3, "CC"),
    (4, "OVP"), (5, "OCP"), (6, "OT"), (7, "REM"),
    (8, "PRESET"), (9, "VFINE"), (10, "IFINE"), (11, "LOCK"),
]


def decode_flags(mask: int) -> list[str]:
    return [name for bit, name in FLAG_BITS if mask & (1 << bit)]


def parse_snapshot(state_lines: list[str], lcd_lines: list[str]) -> dict:
    snap = {"ch": [{}, {}], "sys": {}, "lcd": [{}, {}]}
    for ln in state_lines:
        m = re.match(r"CH([12]):\s+(.*)", ln)
        if m:
            idx = int(m.group(1)) - 1
            for kv in m.group(2).split():
                k, _, v = kv.partition("=")
                snap["ch"][idx][k] = int(v, 0) if re.match(r"^(0x[0-9a-fA-F]+|-?\d+)$", v) else v
        elif ln.startswith("SYS:"):
            for kv in ln[4:].split():
                k, _, v = kv.partition("=")
                snap["sys"][k] = int(v, 0) if re.match(r"^(0x[0-9a-fA-F]+|-?\d+)$", v) else v
    for ln in lcd_lines:
        m = re.match(r'LCD([12]):\s+"([^"]*)"\s+fl=(0x[0-9a-fA-F]+)', ln)
        if m:
            idx = int(m.group(1)) - 1
            fl = int(m.group(3), 16)
            snap["lcd"][idx] = {"text": m.group(2), "flags": fl, "names": decode_flags(fl)}
    return snap


def read_snapshot(p: hil_test.ScpiClient) -> dict:
    return parse_snapshot(p.query_block("DIAG:STATE?"), p.query_block("DIAG:LCD?"))


def fmt_ch(snap: dict, ch_idx: int) -> str:
    c = snap["ch"][ch_idx]
    l = snap["lcd"][ch_idx]
    fl = ",".join(l.get("names", []))
    return f'LCD="{l.get("text","")}" [{fl}] (Set {c.get("vset_mv",0)/1000:.2f}V / {c.get("iset_ma",0)/1000:.3f}A)'


def write_status_line(text: str, width: int = 96) -> None:
    """Write a single clean carriage-returned status line padded with spaces (no trailing leftovers)."""
    clipped = text[:width].ljust(width)
    sys.stdout.write("\r" + clipped)
    sys.stdout.flush()


def ask_visual(expected_desc: str) -> tuple[bool, str]:
    print(f"  [VISUAL] Expect: {expected_desc}")
    ans = input("  -> Press Enter if display matches, or type mismatch note: ").strip()
    return (ans == ""), ans


def wait_for_change(p: hil_test.ScpiClient, prompt: str, pred, ch_idx: int,
                    timeout: float = 30.0, settle: float = 0.35) -> tuple[bool, dict]:
    print(f"\n  [ACTION] {prompt}")
    t0 = time.monotonic()
    snap = read_snapshot(p)
    while time.monotonic() - t0 < timeout:
        snap = read_snapshot(p)
        write_status_line(f"  LIVE CH{ch_idx+1}: {fmt_ch(snap, ch_idx)}")
        if pred(snap):
            if settle > 0:
                time.sleep(settle)
                snap = read_snapshot(p)
                write_status_line(f"  LIVE CH{ch_idx+1}: {fmt_ch(snap, ch_idx)}")
            print()
            return True, snap
        time.sleep(0.12)
    print("\n  [SCPI] Timeout waiting for expected change.")
    return False, snap


class PhaseRunner:
    def __init__(self, p: hil_test.ScpiClient, timeout: float, report_path: Path, header: str):
        self.p = p
        self.timeout = timeout
        self.report_path = report_path
        self.results: list[dict] = []
        self.report_path.parent.mkdir(parents=True, exist_ok=True)
        self.report_path.write_text(header + "\n" + "-" * 92 + "\n", encoding="utf-8")

    def record(self, phase: str, scpi_ok: bool, scpi_detail: str, vis_ok: bool, note: str) -> None:
        self.results.append({
            "phase": phase,
            "scpi_ok": scpi_ok,
            "scpi_detail": scpi_detail,
            "vis_ok": vis_ok,
            "note": note,
        })
        tag = "PASS" if (scpi_ok and vis_ok) else "ISSUE"
        vis_txt = "OK" if vis_ok else f"MISMATCH: {note}"
        line = f"[{tag:5s}] {phase:22s} | SCPI: {scpi_detail:28s} | Visual: {vis_txt}"
        print(f"  => {line}")
        with self.report_path.open("a", encoding="utf-8") as f:
            f.write(line + "\n")

    def run_channel_suite(self, ch: int) -> None:
        idx = ch - 1
        print(f"\n================ PHASE: CHANNEL {ch} BUTTONS & ENCODERS ================")
        self.p.write(f"*RST;INST:NSEL {ch};VOLT 1.000;CURR 0.600;SYST:LOC")
        time.sleep(0.25)

        # 1. Press PRESET first so setpoints stay latched on the physical LCD throughout encoder tests
        init_pr = "PRESET" in read_snapshot(self.p)["lcd"][idx]["names"]
        ok, snap = wait_for_change(
            self.p, f"Press CH{ch} PRESET button (latches setpoint view: 1.00 V / 0.600 A)",
            lambda s: ("PRESET" in s["lcd"][idx]["names"]) != init_pr, idx, self.timeout, settle=0.2
        )
        vis_ok, note = ask_visual(f'CH{ch} shows PRESET latched with 1.00 V / 0.600 A ({fmt_ch(snap, idx)})')
        self.record(f"CH{ch} PRESET Latch", ok, f"LCD={snap['lcd'][idx]['text']}", vis_ok, note)

        # 2. Voltage CW (from 1.00 V upward -> expect >= 1.30 V, stays visible because PRESET is latched)
        ok, snap = wait_for_change(
            self.p, f"Turn CH{ch} VOLTAGE knob CLOCKWISE 4 clicks (1.00 V -> >= 1.30 V)",
            lambda s: s["ch"][idx]["vset_mv"] >= 1300, idx, self.timeout
        )
        v_cw = float(self.p.query(f"INST:NSEL {ch};VOLT?"))
        vis_ok, note = ask_visual(f'CH{ch} stepped smoothly CW to {v_cw:.2f} V ({fmt_ch(snap, idx)})')
        self.record(f"CH{ch} V-Enc CW", ok and v_cw >= 1.29, f"1.000V -> {v_cw:.3f}V", vis_ok, note)

        # 3. Voltage CCW (decrease by >= 0.25 V)
        start_mv = snap["ch"][idx]["vset_mv"]
        ok, snap = wait_for_change(
            self.p, f"Turn CH{ch} VOLTAGE knob COUNTER-CLOCKWISE 3 clicks (below {(start_mv-250)/1000:.2f} V)",
            lambda s: s["ch"][idx]["vset_mv"] <= start_mv - 250, idx, self.timeout
        )
        v_ccw = float(self.p.query(f"INST:NSEL {ch};VOLT?"))
        vis_ok, note = ask_visual(f'CH{ch} stepped smoothly CCW to {v_ccw:.2f} V ({fmt_ch(snap, idx)})')
        self.record(f"CH{ch} V-Enc CCW", ok and v_ccw < v_cw - 0.20, f"{v_cw:.3f}V -> {v_ccw:.3f}V", vis_ok, note)

        # 4. Voltage Push (VFINE toggle)
        init_vf = "VFINE" in read_snapshot(self.p)["lcd"][idx]["names"]
        ok, snap = wait_for_change(
            self.p, f"Press CH{ch} VOLTAGE knob (toggle V-FINE indicator)",
            lambda s: ("VFINE" in s["lcd"][idx]["names"]) != init_vf, idx, self.timeout, settle=0.2
        )
        vis_ok, note = ask_visual(f'CH{ch} V-FINE annunciator toggled ({fmt_ch(snap, idx)})')
        self.record(f"CH{ch} V-Push (VFINE)", ok, f"VFINE={not init_vf}", vis_ok, note)

        # 5. Current CW
        self.p.write(f"INST:NSEL {ch};CURR 0.600;SYST:LOC")
        time.sleep(0.2)
        ok, snap = wait_for_change(
            self.p, f"Turn CH{ch} CURRENT knob CLOCKWISE 4 clicks (0.600 A -> >= 0.630 A)",
            lambda s: s["ch"][idx]["iset_ma"] >= 630, idx, self.timeout
        )
        i_cw = float(self.p.query(f"INST:NSEL {ch};CURR?"))
        vis_ok, note = ask_visual(f'CH{ch} I knob stepped smoothly CW to {i_cw:.3f} A ({fmt_ch(snap, idx)})')
        self.record(f"CH{ch} I-Enc CW", ok and i_cw >= 0.629, f"0.600A -> {i_cw:.3f}A", vis_ok, note)

        # 6. Current CCW
        start_ma = snap["ch"][idx]["iset_ma"]
        ok, snap = wait_for_change(
            self.p, f"Turn CH{ch} CURRENT knob COUNTER-CLOCKWISE 3 clicks (below {(start_ma-25)/1000:.3f} A)",
            lambda s: s["ch"][idx]["iset_ma"] <= start_ma - 25, idx, self.timeout
        )
        i_ccw = float(self.p.query(f"INST:NSEL {ch};CURR?"))
        vis_ok, note = ask_visual(f'CH{ch} I knob stepped smoothly CCW to {i_ccw:.3f} A ({fmt_ch(snap, idx)})')
        self.record(f"CH{ch} I-Enc CCW", ok and i_ccw < i_cw - 0.020, f"{i_cw:.3f}A -> {i_ccw:.3f}A", vis_ok, note)

        # 7. Current Push (IFINE toggle)
        init_if = "IFINE" in read_snapshot(self.p)["lcd"][idx]["names"]
        ok, snap = wait_for_change(
            self.p, f"Press CH{ch} CURRENT knob (toggle I-FINE indicator)",
            lambda s: ("IFINE" in s["lcd"][idx]["names"]) != init_if, idx, self.timeout, settle=0.2
        )
        vis_ok, note = ask_visual(f'CH{ch} I-FINE annunciator toggled ({fmt_ch(snap, idx)})')
        self.record(f"CH{ch} I-Push (IFINE)", ok, f"IFINE={not init_if}", vis_ok, note)

        # 8. Unlatch PRESET before ON/OFF live output check
        if "PRESET" in read_snapshot(self.p)["lcd"][idx]["names"]:
            ok, snap = wait_for_change(
                self.p, f"Press CH{ch} PRESET button again (returns to actual readout)",
                lambda s: "PRESET" not in s["lcd"][idx]["names"], idx, self.timeout, settle=0.2
            )
            vis_ok, note = ask_visual(f'CH{ch} PRESET cleared ({fmt_ch(snap, idx)})')
            self.record(f"CH{ch} PRESET Off", ok, f"LCD={snap['lcd'][idx]['text']}", vis_ok, note)

        # 9. ON/OFF button (safe 2.00 V)
        self.p.write(f"INST:NSEL {ch};VOLT 2.000;CURR 0.500;SYST:LOC")
        time.sleep(0.2)
        ok_on, _ = wait_for_change(
            self.p, f"Press CH{ch} ON/OFF button to turn OUTPUT ON (setpoint = 2.00 V)",
            lambda s: "ON" in s["lcd"][idx]["names"], idx, self.timeout, settle=0.6
        )
        v_act = float(self.p.query(f"INST:NSEL {ch};MEAS:VOLT?"))
        out_on = self.p.query(f"INST:NSEL {ch};OUTP?")
        snap_on = read_snapshot(self.p)
        vis_ok1, note1 = ask_visual(f'CH{ch} shows ON + CV and ~{v_act:.2f} V ({fmt_ch(snap_on, idx)})')
        self.record(f"CH{ch} ON/OFF (ON)", ok_on and out_on == "1" and abs(v_act - 2.0) < 0.15,
                    f"OUTP={out_on} Vact={v_act:.3f}V", vis_ok1, note1)

        ok_off, snap_off = wait_for_change(
            self.p, f"Press CH{ch} ON/OFF button again to turn OUTPUT OFF",
            lambda s: "OFF" in s["lcd"][idx]["names"], idx, self.timeout, settle=0.2
        )
        out_off = self.p.query(f"INST:NSEL {ch};OUTP?")
        vis_ok2, note2 = ask_visual(f'CH{ch} shows OFF ({fmt_ch(snap_off, idx)})')
        self.record(f"CH{ch} ON/OFF (OFF)", ok_off and out_off == "0", f"OUTP={out_off}", vis_ok2, note2)

    def run_tracking_and_rwl(self) -> None:
        print("\n================ PHASE: TRACKING & REMOTE LOCKOUT (RWL) ================")
        self.p.write("*RST;INST:NSEL 1;VOLT 1.000;SYST:LOC")
        time.sleep(0.2)
        ok, _ = wait_for_change(
            self.p, "Press TRACKING button (green Tracking LED should turn ON)",
            lambda s: s["sys"].get("track") == 1, 0, self.timeout, settle=0.2
        )
        trk = self.p.query("OUTP:TRAC?")
        vis_ok, note = ask_visual("Tracking LED is ON and CH2 tracks CH1 setpoint")
        self.record("TRACKING button", ok and trk == "1", f"OUTP:TRAC?={trk}", vis_ok, note)

        ok_t, _ = wait_for_change(
            self.p, "Turn CH1 VOLTAGE knob CW (>= 1.40 V) — verify CH2 follows automatically",
            lambda s: s["ch"][0]["vset_mv"] >= 1400 and s["ch"][1]["vset_mv"] >= 1400, 1, self.timeout
        )
        setp = self.p.query("SETP:BOTH?")
        vis_ok_t, note_t = ask_visual(f"Both CH1 and CH2 moved together ({setp})")
        self.record("TRACKING sync", ok_t, setp, vis_ok_t, note_t)

        self.p.write("SYST:RWL")
        time.sleep(0.25)
        v_before = read_snapshot(self.p)["ch"][0]["vset_mv"]
        input("\n  [ACTION] PSU is now in SYST:RWL (Remote Lockout).\n"
              "  Try turning CH1 VOLTAGE knob and pressing CH1 ON/OFF, then press Enter: ")
        snap_after = read_snapshot(self.p)
        rwl_ok = (
            "LOCK" in snap_after["lcd"][0]["names"]
            and "REM" in snap_after["lcd"][0]["names"]
            and snap_after["ch"][0]["vset_mv"] == v_before
            and "OFF" in snap_after["lcd"][0]["names"]
        )
        vis_ok_r, note_r = ask_visual("Both LCDs show REM + LOCK and ignored knob/button input")
        self.record("SYST:RWL lockout", rwl_ok, f"Vset unchanged={v_before}mV", vis_ok_r, note_r)


def run_self_test() -> int:
    sample_st = [
        "CH1: ok=1 fw=501 hw=5 st=0x00 vset_mv=1250 iset_ma=600 vact_mv=0 iact_ma=0 ovp_mv=46200 ocp_ma=6600 rxok=10 rxerr=0",
        "CH2: ok=1 fw=501 hw=5 st=0x00 vset_mv=0 iset_ma=600 vact_mv=0 iact_ma=0 ovp_mv=46200 ocp_ma=6600 rxok=10 rxerr=0",
        "SYS: up_ms=1000 track=1 rem=0 upd=1",
    ]
    sample_lcd = ['LCD1: " 1.25 0.600" fl=0x0302', 'LCD2: " 0.00 0.000" fl=0x0002']
    snap = parse_snapshot(sample_st, sample_lcd)
    assert snap["ch"][0]["vset_mv"] == 1250 and snap["sys"]["track"] == 1
    assert "PRESET" in snap["lcd"][0]["names"] and "VFINE" in snap["lcd"][0]["names"]
    print("SELF-TEST PASSED: phased front-panel verifier parser OK.")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Structured phased front-panel HMI qualification tool")
    ap.add_argument("--snapshot", action="store_true", help="Print one live snapshot and exit")
    ap.add_argument("--raw-keys", action="store_true", help="Live raw GPIO / key / encoder pin monitor (DIAG:KEYS?)")
    ap.add_argument("--channel", type=int, choices=[1, 2], default=None, help="Run only CH1 or CH2 suite")
    ap.add_argument("--timeout", type=float, default=30.0, help="Per-action timeout in seconds")
    ap.add_argument("--report", default="backups/front_panel_report.txt", help="Save report path")
    ap.add_argument("--self-test", action="store_true", help="Run offline parser self-test")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    com, ser, p = hil_test.open_psu()
    try:
        idn = p.query("*IDN?")
        print(f"Connected ({com}): {idn}")
        if args.snapshot:
            snap = read_snapshot(p)
            print(f"CH1: {fmt_ch(snap, 0)} | CH2: {fmt_ch(snap, 1)} | TRK={snap['sys'].get('track',0)} REM={snap['sys'].get('rem',0)}")
            return 0
        if args.raw_keys:
            p.write("SYST:LOC")
            print("Live DIAG:KEYS? raw GPIO monitor (press buttons / turn knobs; Ctrl-C to stop)...")
            prev = ""
            while True:
                ln = " ".join(p.query_block("DIAG:KEYS?"))
                if ln != prev:
                    print(" ", ln)
                    prev = ln
                time.sleep(0.08)

        header = (
            f"EA-PS 2342-06B Front-Panel Qualification Report — {datetime.now().isoformat(timespec='seconds')}\n"
            f"Device: {idn} ({com})"
        )
        runner = PhaseRunner(p, args.timeout, Path(args.report), header)

        if args.channel is None:
            print("\n================ PHASE 0: BASELINE DISPLAY CHECK ================")
            p.write("*RST")
            time.sleep(0.25)
            snap0 = read_snapshot(p)
            vis0, note0 = ask_visual(f"CH1={fmt_ch(snap0,0)} | CH2={fmt_ch(snap0,1)} (crisp segments, both OFF)")
            runner.record("Phase 0 Display", True, f"LCD1={snap0['lcd'][0]['text']} LCD2={snap0['lcd'][1]['text']}", vis0, note0)
            runner.run_channel_suite(1)
            runner.run_channel_suite(2)
            runner.run_tracking_and_rwl()
        else:
            runner.run_channel_suite(args.channel)

        passed = sum(1 for r in runner.results if r["scpi_ok"] and r["vis_ok"])
        summary = f"Summary: {passed}/{len(runner.results)} passed"
        print(f"\n=== {summary} === (saved to {args.report})")
        with Path(args.report).open("a", encoding="utf-8") as f:
            f.write("-" * 92 + f"\n{summary}\n")
        return 0 if passed == len(runner.results) else 1
    except KeyboardInterrupt:
        print(f"\nStopped early — partial results saved to {args.report}")
        return 1
    finally:
        try:
            p.write("*RST;SYST:LOC")
        except Exception:
            pass
        ser.close()


if __name__ == "__main__":
    raise SystemExit(main())
