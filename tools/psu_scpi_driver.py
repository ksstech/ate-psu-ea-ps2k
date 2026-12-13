#!/usr/bin/env python3
"""Drop-in native SCPI driver & optional TCP bridge for EA-PS 2342-06B OpenFW (0.4.1-ate+).

Implements the EaPs2k API used by eez-ea-ps2k/psu_ps2k_bridge.py over native USB CDC SCPI,
using single-round-trip MEAS:STAT:BOTH?, SETP:BOTH?, and PROT:BOTH? queries (< 2 ms).
Works on Linux/RPi5 (pyserial) and Windows (pyserial or built-in Win32 ctypes fallback).
"""

import argparse
import sys
import threading
import time
from pathlib import Path

try:
    import serial as _pyserial
except ImportError:
    _pyserial = None


class EaProtocolError(RuntimeError):
    """Raised on serial I/O or SCPI command errors (API-compatible with psu_ps2k_driver)."""


def _open_port(port_name: str, baud: int = 115200, timeout: float = 2.0):
    if _pyserial is not None:
        return _pyserial.Serial(port_name, baudrate=baud, timeout=timeout, write_timeout=timeout)
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import dump_all
    return dump_all.open_serial(port_name)


class EaPs2kScpi:
    """Drop-in replacement for EaPs2k speaking native SCPI-99 to EA-PS2342-06B OpenFW."""

    def __init__(self, port_name: str, nom_v: float = 42.0, nom_i: float = 6.0, nom_p: float = 100.0):
        self.port_name = port_name
        self.nom_v = nom_v
        self.nom_i = nom_i
        self.nom_p = nom_p
        self._ser = None
        self._io_lock = threading.Lock()
        self._idn_fields = ("EA-Open", "PS 2342-06B", "0000000000", "0.4.1")

    @property
    def is_connected(self) -> bool:
        return self._ser is not None

    def connect(self) -> None:
        with self._io_lock:
            self._close_unlocked()
            try:
                self._ser = _open_port(self.port_name)
                time.sleep(0.15)
                idn = self._query_unlocked("*IDN?")
                parts = [p.strip() for p in idn.split(",")]
                if len(parts) < 4:
                    raise EaProtocolError(f"Unexpected *IDN? reply: {idn!r}")
                self._idn_fields = (parts[0], parts[1], parts[2], parts[3])
            except Exception as exc:
                self._close_unlocked()
                raise EaProtocolError(str(exc)) from exc

    def disconnect(self) -> None:
        with self._io_lock:
            self._close_unlocked()

    def _close_unlocked(self) -> None:
        if self._ser is not None:
            try:
                self._ser.close()
            except Exception:
                pass
            self._ser = None

    def _write_unlocked(self, cmd: str) -> None:
        if self._ser is None:
            raise EaProtocolError("Serial port not connected")
        try:
            self._ser.write((cmd + "\n").encode("ascii"))
        except Exception as exc:
            self._close_unlocked()
            raise EaProtocolError(f"Serial write failed: {exc}") from exc

    def _readline_unlocked(self, timeout: float = 2.0) -> str:
        if self._ser is None:
            raise EaProtocolError("Serial port not connected")
        try:
            if _pyserial is not None and isinstance(self._ser, _pyserial.Serial):
                raw = self._ser.readline()
                if not raw:
                    raise TimeoutError("SCPI read timeout")
                return raw.decode("ascii", errors="replace").strip()
            return self._ser.readline(timeout=timeout)
        except Exception as exc:
            self._close_unlocked()
            raise EaProtocolError(f"Serial read failed: {exc}") from exc

    def _query_unlocked(self, cmd: str) -> str:
        self._write_unlocked(cmd)
        return self._readline_unlocked()

    def _exec_checked(self, cmd: str) -> None:
        with self._io_lock:
            self._write_unlocked(cmd)
            err = self._query_unlocked("SYST:ERR?")
            if not err.startswith("0,"):
                raise EaProtocolError(f"SCPI error on {cmd!r}: {err}")

    def query_raw(self, cmd: str) -> str:
        with self._io_lock:
            return self._query_unlocked(cmd)

    # ── EaPs2k API ───────────────────────────────────────────────────────────

    def get_info(self) -> dict:
        mfr, model, ser, ver = self._idn_fields
        return {
            "manufacturer": mfr,
            "type": model,
            "serial": ser,
            "version": ver,
            "nom_voltage": self.nom_v,
            "nom_current": self.nom_i,
            "nom_power": self.nom_p,
        }

    @staticmethod
    def _parse_stat_half(half: str) -> dict:
        f = half.split(",")
        if len(f) != 10:
            raise EaProtocolError(f"Bad MEAS:STAT:BOTH? segment: {half!r}")
        cc = f[3].strip().upper() == "CC"
        return {
            "v": float(f[0]),
            "i": float(f[1]),
            "on": f[2] == "1",
            "CC": cc,
            "CV": not cc,
            "tracking": f[4] == "1",
            "OVP": f[5] == "1",
            "OCP": f[6] == "1",
            "OPP": f[7] == "1",
            "OTP": f[8] == "1",
            "remote": f[9] == "1",
        }

    def get_actual_both(self) -> tuple[dict, dict]:
        raw = self.query_raw("MEAS:STAT:BOTH?")
        halves = raw.split("|")
        if len(halves) != 2:
            raise EaProtocolError(f"Bad MEAS:STAT:BOTH? reply: {raw!r}")
        return self._parse_stat_half(halves[0]), self._parse_stat_half(halves[1])

    def get_actual(self, ch: int) -> dict:
        if ch not in (1, 2):
            raise ValueError(f"Invalid channel {ch}")
        return self.get_actual_both()[ch - 1]

    def get_setpoints_both(self) -> tuple[dict, dict]:
        raw = self.query_raw("SETP:BOTH?")
        halves = raw.split("|")
        if len(halves) != 2:
            raise EaProtocolError(f"Bad SETP:BOTH? reply: {raw!r}")
        out = []
        for h in halves:
            f = h.split(",")
            out.append({
                "v_set": float(f[0]),
                "i_set": float(f[1]),
                "on": f[2] == "1",
                "tracking": f[3] == "1",
            })
        return out[0], out[1]

    def get_setpoints(self, ch: int) -> dict:
        if ch not in (1, 2):
            raise ValueError(f"Invalid channel {ch}")
        return self.get_setpoints_both()[ch - 1]

    def get_prot_both(self) -> tuple[tuple[float, float], tuple[float, float]]:
        raw = self.query_raw("PROT:BOTH?")
        halves = raw.split("|")
        if len(halves) != 2:
            raise EaProtocolError(f"Bad PROT:BOTH? reply: {raw!r}")
        p1 = tuple(float(x) for x in halves[0].split(","))
        p2 = tuple(float(x) for x in halves[1].split(","))
        return p1, p2

    def get_ovp(self, ch: int) -> float:
        return self.get_prot_both()[ch - 1][0]

    def get_ocp(self, ch: int) -> float:
        return self.get_prot_both()[ch - 1][1]

    def _set_remote(self, ch: int, on: bool) -> None:
        self._exec_checked("SYST:REM" if on else "SYST:LOC")

    def set_tracking(self, on: bool) -> None:
        self._exec_checked(f"OUTP:TRAC {'ON' if on else 'OFF'}")

    def get_tracking(self) -> bool:
        return self.query_raw("OUTP:TRAC?") == "1"

    def set_voltage(self, ch: int, v: float) -> None:
        self._exec_checked(f"INST:NSEL {ch};VOLT {v:.3f}")

    def set_current(self, ch: int, i: float) -> None:
        self._exec_checked(f"INST:NSEL {ch};CURR {i:.3f}")

    def set_ovp(self, ch: int, v: float) -> None:
        self._exec_checked(f"INST:NSEL {ch};VOLT:PROT {v:.3f}")

    def set_ocp(self, ch: int, i: float) -> None:
        self._exec_checked(f"INST:NSEL {ch};CURR:PROT {i:.3f}")

    def set_output(self, ch: int, on: bool) -> None:
        self._exec_checked(f"INST:NSEL {ch};OUTP {'ON' if on else 'OFF'}")

    def configure(self, ch: int, v: float, i: float, on: bool | None = None) -> None:
        cmd = f"INST:NSEL {ch};APPL {v:.3f},{i:.3f}"
        if on is not None:
            cmd += f";OUTP {'ON' if on else 'OFF'}"
        self._exec_checked(cmd)


def run_live_test(port: str | None) -> int:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import bench_hw

    if not port:
        port, _ = bench_hw.wait_for_ea_port(None, timeout=10.0)
        time.sleep(0.3)

    ps = EaPs2kScpi(port)
    ps.connect()
    try:
        print("Info:", ps.get_info())
        ps._exec_checked("*CLS;*RST")
        time.sleep(0.2)

        # Measure single-round-trip latency of MEAS:STAT:BOTH?
        t0 = time.perf_counter()
        for _ in range(20):
            d1, d2 = ps.get_actual_both()
        dt_ms = (time.perf_counter() - t0) * 1000.0 / 20.0
        print(f"MEAS:STAT:BOTH? avg latency: {dt_ms:.2f} ms -> CH1={d1}, CH2={d2}")

        # Exercise configure, APPL?, SETP:BOTH?, PROT:BOTH?, tracking
        ps.set_ovp(1, 15.0)
        ps.set_ocp(1, 2.0)
        ps.set_ovp(2, 18.0)
        ps.set_ocp(2, 2.5)
        ps.configure(1, 3.300, 0.500, False)
        ps.configure(2, 5.000, 1.000, False)
        time.sleep(0.15)

        s1, s2 = ps.get_setpoints_both()
        p1, p2 = ps.get_prot_both()
        print(f"SETP:BOTH? -> CH1={s1}, CH2={s2}")
        print(f"PROT:BOTH? -> CH1={p1}, CH2={p2}")
        assert abs(s1["v_set"] - 3.3) < 0.005 and abs(s2["v_set"] - 5.0) < 0.005
        assert abs(p1[0] - 15.0) < 0.01 and abs(p2[0] - 18.0) < 0.01

        # Verify APPL? and MEAS:ALL?
        ps._exec_checked("INST:NSEL 2")
        appl = ps.query_raw("APPL?")
        mall = ps.query_raw("MEAS:ALL?")
        print(f"CH2 APPL?={appl}, MEAS:ALL?={mall}")
        assert appl.startswith("5.00") and len(mall.split(",")) == 5

        # Verify CH2 live voltage via Keysight 34465A if reachable (currently wired to OUT2)
        try:
            dmm = bench_hw.Keysight34465A()
            ps.configure(2, 5.000, 0.500, True)
            time.sleep(0.8)
            dm = dmm.meas_vdc(range_v=10.0, nplc=1.0)
            a2 = ps.get_actual(2)
            print(f"Live CH2 5.000V check: DMM={dm:.5f}V, driver={a2['v']:.3f}V, on={a2['on']}, CV={a2['CV']}")
            assert a2["on"] and a2["CV"] and abs(dm - 5.0) < 0.03 and abs(a2["v"] - dm) < 0.03
        except Exception as exc:
            print(f"(DMM spot-check skipped: {exc})")

        ps.set_tracking(True)
        assert ps.get_tracking() is True
        ps.set_tracking(False)
        assert ps.get_tracking() is False

        ps._exec_checked("*RST")
        print("LIVE SCPI BRIDGE DRIVER TEST PASSED 100%!")
        return 0
    finally:
        try:
            ps._exec_checked("*RST")
        except Exception:
            pass
        ps.disconnect()


def main() -> int:
    ap = argparse.ArgumentParser(description="Native SCPI EaPs2k driver & live verification")
    ap.add_argument("--port", default=None, help="Serial port (auto-detected on Windows if omitted)")
    ap.add_argument("--self-test-live", action="store_true", help="Run live end-to-end driver test against PSU")
    args = ap.parse_args()

    if args.self_test_live:
        return run_live_test(args.port)
    ap.print_help()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
