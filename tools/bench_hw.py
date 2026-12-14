#!/usr/bin/env python3
"""Bench automation helpers for Shelly PowerStrip 4, Keysight 34465A DMM, and EA USB ports."""

import os
import argparse
import json
import re
import socket
import subprocess
import sys
import time
import urllib.request

DEFAULT_SHELLY_IP = os.environ.get("BENCH_SHELLY_IP", "192.0.2.61")
DEFAULT_SHELLY_ID = 3
DEFAULT_DMM_IP    = os.environ.get("BENCH_DMM_IP", "192.0.2.51")
DEFAULT_DMM_PORT  = 5025


class ShellyOutlet:
    def __init__(self, ip: str = DEFAULT_SHELLY_IP, switch_id: int = DEFAULT_SHELLY_ID):
        self.ip = ip
        self.switch_id = switch_id

    def _rpc(self, path: str, timeout: float = 3.0) -> dict:
        with urllib.request.urlopen(f"http://{self.ip}{path}", timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8"))

    def status(self) -> dict:
        return self._rpc(f"/rpc/Switch.GetStatus?id={self.switch_id}")

    def set_state(self, on: bool, toggle_after: float | None = None) -> dict:
        url = f"/rpc/Switch.Set?id={self.switch_id}&on={'true' if on else 'false'}"
        if toggle_after is not None:
            url += f"&toggle_after={toggle_after:g}"
        return self._rpc(url)

    def power_cycle(self, off_sec: float = 4.0, settle_sec: float = 3.5) -> dict:
        """Hard power-cycle via Shelly hardware toggle_after so power is guaranteed to restore."""
        res = self.set_state(False, toggle_after=off_sec)
        time.sleep(off_sec + settle_sec)
        return {"rpc": res, "after": self.status()}


class Keysight34465A:
    def __init__(self, ip: str = DEFAULT_DMM_IP, port: int = DEFAULT_DMM_PORT, timeout: float = 3.0):
        self.ip = ip
        self.port = port
        self.timeout = timeout

    def query(self, cmd: str) -> str:
        with socket.create_connection((self.ip, self.port), timeout=self.timeout) as s:
            s.settimeout(self.timeout)
            s.sendall((cmd + "\n").encode("ascii"))
            return s.recv(1024).decode("ascii", errors="replace").strip()

    def write(self, cmd: str) -> None:
        with socket.create_connection((self.ip, self.port), timeout=self.timeout) as s:
            s.settimeout(self.timeout)
            s.sendall((cmd + "\n").encode("ascii"))

    def idn(self) -> str:
        return self.query("*IDN?")

    def syst_err(self) -> str:
        return self.query("SYST:ERR?")

    def meas_vdc(self, range_v: float | None = None, nplc: float = 1.0) -> float:
        with socket.create_connection((self.ip, self.port), timeout=self.timeout) as s:
            s.settimeout(max(self.timeout, 5.0))
            cmds = ["CONF:VOLT:DC AUTO" if range_v is None else f"CONF:VOLT:DC {range_v}"]
            cmds.append(f"VOLT:DC:NPLC {nplc}")
            cmds.append("READ?")
            s.sendall(("\n".join(cmds) + "\n").encode("ascii"))
            raw = s.recv(1024).decode("ascii", errors="replace").strip()
            return float(raw)


def find_ea_ports() -> list[tuple[str, str]]:
    """Return [(port, id_str)] for connected EA VID_232E&PID_0018 CDC ports (Windows & Linux)."""
    if sys.platform != "win32":
        from pathlib import Path
        found = []
        for tty in sorted(Path("/sys/class/tty").glob("ttyACM*")):
            dev_dir = (tty / "device").resolve()
            usb_dir = dev_dir.parent
            try:
                vid = (usb_dir / "idVendor").read_text().strip().lower()
                pid = (usb_dir / "idProduct").read_text().strip().lower()
                if vid == "232e" and pid == "0018":
                    ser = (usb_dir / "serial").read_text().strip() if (usb_dir / "serial").exists() else ""
                    found.append((f"/dev/{tty.name}", f"USB\\VID_232E&PID_0018\\{ser}"))
            except OSError:
                pass
        return found
    ps = (
        "Get-CimInstance Win32_PnPEntity | "
        "Where-Object { $_.PNPDeviceID -like '*VID_232E*PID_0018*' -and $_.Name -match 'COM\\d+' } | "
        "ForEach-Object { \"$($_.Name)|$($_.PNPDeviceID)\" }"
    )
    try:
        out = subprocess.check_output(["powershell", "-NoProfile", "-Command", ps], text=True, timeout=5)
    except Exception:
        return []
    found = []
    for ln in out.splitlines():
        m = re.search(r"(COM\d+).*\|(.+)$", ln.strip())
        if m:
            found.append((m.group(1), m.group(2).strip()))
    return found


def wait_for_ea_port(serial_substr: str | None = None, timeout: float = 15.0) -> tuple[str, str]:
    """Wait until an EA USB CDC port matching optional serial_substr appears."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for com, pnp in find_ea_ports():
            if serial_substr is None or serial_substr.upper() in pnp.upper():
                return com, pnp
        time.sleep(0.35)
    want = serial_substr or "VID_232E&PID_0018"
    raise TimeoutError(f"Timed out waiting for EA USB port ({want})")


def main() -> int:
    ap = argparse.ArgumentParser(description="Bench hardware control (Shelly .61:3 & Keysight 34465A)")
    ap.add_argument("--shelly-status", action="store_true", help="Print Shelly outlet status")
    ap.add_argument("--power-cycle", type=float, metavar="OFF_SEC", help="Power-cycle PSU via Shelly")
    ap.add_argument("--dmm-vdc", action="store_true", help="Measure OUT1 DC voltage on Keysight 34465A")
    ap.add_argument("--ports", action="store_true", help="List connected EA USB CDC ports")
    args = ap.parse_args()

    if args.shelly_status:
        st = ShellyOutlet().status()
        print(f"Shelly {DEFAULT_SHELLY_IP} switch:{DEFAULT_SHELLY_ID}: "
              f"output={st.get('output')} apower={st.get('apower')}W current={st.get('current')}A")
    if args.power_cycle is not None:
        print(f"Power-cycling PSU via Shelly ({args.power_cycle}s off)...")
        res = ShellyOutlet().power_cycle(off_sec=args.power_cycle)
        st = res["after"]
        print(f"Restored: output={st.get('output')} apower={st.get('apower')}W")
    if args.dmm_vdc:
        dmm = Keysight34465A()
        print(f"DMM: {dmm.idn()}")
        print(f"VDC: {dmm.meas_vdc():.7f} V")
    if args.ports:
        for com, pnp in find_ea_ports():
            print(f"{com}  {pnp}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
