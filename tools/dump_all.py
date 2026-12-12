#!/usr/bin/env python3
"""Host capture tool for EA-PS2342-06B Stage 1 read-only dumper firmware.

Zero external dependencies: uses pyserial if installed, otherwise uses a built-in
Win32 ctypes serial implementation (CreateFileW / DCB / COMMTIMEOUTS).
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import datetime
import hashlib
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path


def crc16_ccitt(data: bytes) -> int:
    """CRC-16-CCITT (init=0xFFFF, poly=0x1021), matching firmware/dumper/riser_if.c."""
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


HEX_LINE_RE = re.compile(r"^([0-9A-Fa-f]{8}):\s+([0-9A-Fa-f]+)\s+([0-9A-Fa-f]{4})$")


def parse_hex_line(line: str):
    """Parse 'AAAAAAAA: <hex> CCCC' and validate CRC-16-CCITT. Returns (addr, bytes)."""
    m = HEX_LINE_RE.match(line.strip())
    if not m:
        raise ValueError(f"Malformed hex line: {line!r}")
    addr = int(m.group(1), 16)
    raw = bytes.fromhex(m.group(2))
    rx_crc = int(m.group(3), 16)
    calc_crc = crc16_ccitt(raw)
    if rx_crc != calc_crc:
        raise ValueError(
            f"CRC mismatch at 0x{addr:08X}: got 0x{rx_crc:04X}, expected 0x{calc_crc:04X}"
        )
    return addr, raw


# --- Minimal zero-dependency Win32 serial port wrapper ---

class _DCB(ctypes.Structure):
    _fields_ = [
        ("DCBlength", wt.DWORD),
        ("BaudRate", wt.DWORD),
        ("flags", wt.DWORD),
        ("wReserved", wt.WORD),
        ("XonLim", wt.WORD),
        ("XoffLim", wt.WORD),
        ("ByteSize", wt.BYTE),
        ("Parity", wt.BYTE),
        ("StopBits", wt.BYTE),
        ("XonChar", ctypes.c_char),
        ("XoffChar", ctypes.c_char),
        ("ErrorChar", ctypes.c_char),
        ("EofChar", ctypes.c_char),
        ("EvtChar", ctypes.c_char),
        ("wReserved1", wt.WORD),
    ]


class _COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [
        ("ReadIntervalTimeout", wt.DWORD),
        ("ReadTotalTimeoutMultiplier", wt.DWORD),
        ("ReadTotalTimeoutConstant", wt.DWORD),
        ("WriteTotalTimeoutMultiplier", wt.DWORD),
        ("WriteTotalTimeoutConstant", wt.DWORD),
    ]


class Win32Serial:
    GENERIC_READ = 0x80000000
    GENERIC_WRITE = 0x40000000
    OPEN_EXISTING = 3
    INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
    PURGE_RXCLEAR = 0x0008
    PURGE_TXCLEAR = 0x0004

    def __init__(self, port: str, baud: int = 115200, timeout: float = 2.0):
        k32 = ctypes.windll.kernel32
        k32.CreateFileW.restype = wt.HANDLE
        k32.CreateFileW.argtypes = [
            wt.LPCWSTR, wt.DWORD, wt.DWORD, ctypes.c_void_p,
            wt.DWORD, wt.DWORD, wt.HANDLE,
        ]
        k32.GetCommState.argtypes = [wt.HANDLE, ctypes.POINTER(_DCB)]
        k32.SetCommState.argtypes = [wt.HANDLE, ctypes.POINTER(_DCB)]
        k32.SetCommTimeouts.argtypes = [wt.HANDLE, ctypes.POINTER(_COMMTIMEOUTS)]
        k32.PurgeComm.argtypes = [wt.HANDLE, wt.DWORD]
        k32.ReadFile.argtypes = [
            wt.HANDLE, ctypes.c_void_p, wt.DWORD,
            ctypes.POINTER(wt.DWORD), ctypes.c_void_p,
        ]
        k32.WriteFile.argtypes = [
            wt.HANDLE, ctypes.c_void_p, wt.DWORD,
            ctypes.POINTER(wt.DWORD), ctypes.c_void_p,
        ]
        k32.CloseHandle.argtypes = [wt.HANDLE]
        self._k32 = k32

        dev = port if port.startswith("\\\\.\\") else f"\\\\.\\{port}"
        h = k32.CreateFileW(
            dev, self.GENERIC_READ | self.GENERIC_WRITE,
            0, None, self.OPEN_EXISTING, 0, None,
        )
        if h in (None, 0, self.INVALID_HANDLE_VALUE):
            err = ctypes.get_last_error() or k32.GetLastError()
            raise OSError(f"Failed to open {port} (Win32 error {err})")
        self._h = h

        dcb = _DCB()
        dcb.DCBlength = ctypes.sizeof(_DCB)
        if not k32.GetCommState(h, ctypes.byref(dcb)):
            self.close()
            raise OSError("GetCommState failed")
        dcb.BaudRate = baud
        dcb.ByteSize = 8
        dcb.Parity = 0
        dcb.StopBits = 0
        # fBinary=1 (bit 0), fDtrControl=1 (bit 4), fRtsControl=1 (bit 12)
        dcb.flags = 0x0001 | (1 << 4) | (1 << 12)
        if not k32.SetCommState(h, ctypes.byref(dcb)):
            self.close()
            raise OSError("SetCommState failed")

        to = _COMMTIMEOUTS()
        to.ReadIntervalTimeout = 50
        to.ReadTotalTimeoutMultiplier = 0
        to.ReadTotalTimeoutConstant = max(100, int(timeout * 1000))
        to.WriteTotalTimeoutMultiplier = 0
        to.WriteTotalTimeoutConstant = 2000
        if not k32.SetCommTimeouts(h, ctypes.byref(to)):
            self.close()
            raise OSError("SetCommTimeouts failed")

        k32.PurgeComm(h, self.PURGE_RXCLEAR | self.PURGE_TXCLEAR)
        self._rxbuf = bytearray()

    def write(self, data: bytes) -> int:
        written = wt.DWORD(0)
        if not self._k32.WriteFile(
            self._h, data, len(data), ctypes.byref(written), None
        ):
            raise OSError("WriteFile failed")
        return written.value

    def readline(self, timeout: float = 3.0) -> str:
        deadline = time.monotonic() + timeout
        buf = ctypes.create_string_buffer(256)
        while time.monotonic() < deadline:
            nl = self._rxbuf.find(b"\n")
            if nl >= 0:
                raw = bytes(self._rxbuf[: nl + 1])
                del self._rxbuf[: nl + 1]
                return raw.decode("ascii", errors="replace").rstrip("\r\n")
            nread = wt.DWORD(0)
            ok = self._k32.ReadFile(self._h, buf, 256, ctypes.byref(nread), None)
            if not ok:
                raise OSError("ReadFile failed")
            if nread.value > 0:
                self._rxbuf.extend(buf.raw[: nread.value])
        raise TimeoutError("Timed out waiting for line from dumper")

    def drain(self):
        self._rxbuf.clear()
        self._k32.PurgeComm(self._h, self.PURGE_RXCLEAR)

    def close(self):
        if getattr(self, "_h", None):
            self._k32.CloseHandle(self._h)
            self._h = None


def open_serial(port: str):
    """Open serial port via pyserial if available, else Win32Serial."""
    try:
        import serial  # type: ignore

        ser = serial.Serial(port, 115200, timeout=2.0, write_timeout=2.0)
        ser.dtr = True
        ser.rts = True
        time.sleep(0.1)
        ser.reset_input_buffer()

        class _PySerialAdapter:
            def write(self, data: bytes):
                ser.write(data)
                ser.flush()

            def readline(self, timeout: float = 3.0) -> str:
                ser.timeout = timeout
                raw = ser.readline()
                if not raw:
                    raise TimeoutError("Timed out waiting for line from dumper")
                return raw.decode("ascii", errors="replace").rstrip("\r\n")

            def drain(self):
                ser.reset_input_buffer()

            def close(self):
                ser.close()

        return _PySerialAdapter()
    except ImportError:
        if sys.platform != "win32":
            raise RuntimeError("pyserial is required on non-Windows platforms")
        s = Win32Serial(port, 115200, timeout=1.0)
        time.sleep(0.1)
        s.drain()
        return s


def autodetect_port() -> str | None:
    """Find EA VID_232E&PID_0018 COM port on Windows via PnP query."""
    if sys.platform != "win32":
        return None
    ps = (
        "Get-CimInstance Win32_PnPEntity | "
        "Where-Object { $_.PNPDeviceID -like '*VID_232E*PID_0018*' -and $_.Name -match 'COM\\d+' } | "
        "Select-Object -ExpandProperty Name"
    )
    try:
        out = subprocess.check_output(
            ["powershell", "-NoProfile", "-Command", ps],
            text=True,
            timeout=5,
        )
        m = re.search(r"(COM\d+)", out)
        return m.group(1) if m else None
    except Exception:
        return None


# --- Dumper command helpers ---

class DumperClient:
    def __init__(self, ser):
        self.ser = ser

    def send_single(self, cmd: str, timeout: float = 3.0) -> str:
        self.ser.write((cmd + "\r\n").encode("ascii"))
        return self.ser.readline(timeout=timeout)

    def send_block(self, cmd: str, timeout: float = 5.0):
        """Send command and collect lines until 'OK' or 'ERR:*'."""
        self.ser.write((cmd + "\r\n").encode("ascii"))
        lines = []
        while True:
            line = self.ser.readline(timeout=timeout)
            if line == "OK":
                return True, lines, None
            if line.startswith("ERR:"):
                return False, lines, line
            lines.append(line)

    def read_region(self, cmd_prefix: str, start: int, total_len: int, chunk_sz: int = 0x1000):
        """Read a Flash region in chunk_sz blocks, validating address & CRC16 per line."""
        out = bytearray()
        addr = start
        end = start + total_len
        while addr < end:
            n = min(chunk_sz, end - addr)
            last_err = None
            for attempt in range(3):
                ok, lines, err = self.send_block(
                    f"{cmd_prefix} {addr:X} {n:X}", timeout=10.0
                )
                if not ok:
                    if err == "ERR:CRP_ENABLED":
                        return None, "CRP_ENABLED"
                    last_err = f"{err} at 0x{addr:08X}"
                    time.sleep(0.1)
                    continue
                try:
                    chunk = bytearray()
                    expected = addr
                    for ln in lines:
                        laddr, lbytes = parse_hex_line(ln)
                        if laddr != expected:
                            raise ValueError(
                                f"Address discontinuity: got 0x{laddr:08X}, want 0x{expected:08X}"
                            )
                        chunk.extend(lbytes)
                        expected += len(lbytes)
                    if len(chunk) != n:
                        raise ValueError(f"Short chunk: got {len(chunk)}, want {n}")
                    out.extend(chunk)
                    last_err = None
                    break
                except ValueError as e:
                    last_err = str(e)
                    time.sleep(0.1)
            if last_err is not None:
                raise RuntimeError(f"{cmd_prefix} failed after retries: {last_err}")
            addr += n
            pct = (len(out) * 100) // total_len
            print(f"  {cmd_prefix}: 0x{addr:05X} / 0x{end:05X} ({pct}%)", flush=True)
        return bytes(out), "OK"


RISER_OBJ_NAMES = {
    0x00: "Model/Type",
    0x01: "FW Version",
    0x02: "HW Revision",
    0x03: "Serial/ID",
    0x04: "Aux String",
    0x05: "Nominal/Config",
    0x08: "Limits/OVP-OCP",
    0x09: "V_set",
    0x0A: "I_set",
    0x0C: "OVP Threshold",
    0x0D: "OCP Threshold",
    0x0E: "Cal Record 0x0E",
    0x0F: "Cal Record 0x0F",
    0x10: "Cal Record 0x10",
    0x11: "Cal Record 0x11",
    0x12: "Cal Record 0x12",
    0x13: "Cal Record 0x13",
    0x14: "Cal Record 0x14",
    0x15: "Cal Record 0x15",
    0x16: "Max Power / Cal 0x16",
}


def annotate_riser_norm(lines: list[str]) -> str:
    """Append human-readable ASCII / uint16 / float decodes to raw OBJ lines."""
    out = []
    for ln in lines:
        m = re.match(r"^OBJ\s+([0-9A-Fa-f]{2}):\s+([0-9A-Fa-f]+|TMO)$", ln.strip())
        if not m:
            out.append(ln)
            continue
        obj = int(m.group(1), 16)
        val = m.group(2)
        name = RISER_OBJ_NAMES.get(obj, f"Obj 0x{obj:02X}")
        if val == "TMO":
            out.append(f"{ln:<40} # {name} (timeout)")
            continue
        raw = bytes.fromhex(val)
        notes = [name, f"{len(raw)}B"]
        printable = raw.rstrip(b"\x00")
        if printable and all(0x20 <= b <= 0x7E for b in printable):
            notes.append(f"ascii={printable.decode('ascii')!r}")
        if len(raw) == 2:
            notes.append(f"u16be={struct.unpack('>H', raw)[0]}")
        elif len(raw) == 4:
            u1, u2 = struct.unpack(">HH", raw)
            f_be = struct.unpack(">f", raw)[0]
            notes.append(f"u16be=({u1}, {u2}) f32be={f_be:.6g}")
        out.append(f"{ln:<40} # {' | '.join(notes)}")
    return "\n".join(out) + "\n"


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


def run_self_test() -> int:
    assert ctypes.sizeof(_DCB) == 28, f"DCB size {ctypes.sizeof(_DCB)} != 28"
    assert ctypes.sizeof(_COMMTIMEOUTS) == 20, f"COMMTIMEOUTS size != 20"
    assert crc16_ccitt(b"123456789") == 0x29B1, f"CRC mismatch: {crc16_ccitt(b'123456789'):04X}"
    sample = bytes(range(16))
    c = crc16_ccitt(sample)
    line = f"0000E000: {sample.hex().upper()} {c:04X}"
    addr, data = parse_hex_line(line)
    assert addr == 0xE000 and data == sample
    try:
        parse_hex_line(f"0000E000: {sample.hex().upper()} {(c ^ 1):04X}")
        raise AssertionError("Bad CRC should have failed")
    except ValueError:
        pass
    ann = annotate_riser_norm(["OBJ 00: 50533230303000", "OBJ 09: 0000", "OBJ 0E: 3F800000"])
    assert "ascii='PS2000'" in ann and "u16be=0" in ann and "f32be=1" in ann
    print("SELF-TEST OK: DCB=28B, COMMTIMEOUTS=20B, CRC16-CCITT=0x29B1, parser & annotator verified.")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Capture EA-PS2342-06B Stage 1 read-only backups")
    ap.add_argument("--port", help="COM port (e.g. COM5); auto-detects VID_232E&PID_0018 if omitted")
    ap.add_argument("--out", default="backups", help="Output directory (default: backups)")
    ap.add_argument("--self-test", action="store_true", help="Run offline unit tests and exit")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    port = args.port or autodetect_port()
    if not port:
        print("ERROR: Could not auto-detect VID_232E&PID_0018 COM port. Pass --port COMx.", file=sys.stderr)
        return 2

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    manifest_entries = []

    print(f"Opening {port}...")
    ser = open_serial(port)
    client = DumperClient(ser)
    riser_status = {}

    try:
        # 1. Verify dumper identity
        idn = client.send_single("*IDN?", timeout=3.0)
        print(f"*IDN? -> {idn}")
        if "RO-DUMPER" not in idn:
            raise RuntimeError(f"Unexpected *IDN? response: {idn!r}")

        # 2. Front MCU INFO?
        ok, info_lines, err = client.send_block("INFO?", timeout=5.0)
        if not ok:
            raise RuntimeError(f"INFO? failed: {err}")
        info_path = out_dir / "stage1_info.txt"
        info_path.write_text(f"IDN: {idn}\n" + "\n".join(info_lines) + "\n", encoding="utf-8")
        manifest_entries.append(info_path)
        print("Front MCU INFO?:")
        front_flash_bytes = 0x10000
        for ln in info_lines:
            print(f"  {ln}")
            if ln.startswith("FRONT_FLASH_BYTES:"):
                front_flash_bytes = int(ln.split(":", 1)[1].strip())

        # 3. Front MCU Flash regions (excluding 0x2000..0xAFFF already backed up)
        front_regions = [
            ("front_bootloader_0x0000_0x1FFF.bin", 0x0000, 0x2000),
            ("front_upper_0xB000_0xDFFF.bin", 0xB000, 0x3000),
            ("front_flash_cal_0xE000_0xEFFF.bin", 0xE000, 0x1000),
            ("front_top_0xF000_0xFFFF.bin", 0xF000, 0x1000),
        ]
        if front_flash_bytes > 0x10000:
            front_regions.append(
                (f"front_extra_0x10000_0x{front_flash_bytes - 1:X}.bin", 0x10000, front_flash_bytes - 0x10000)
            )

        for fname, start, length in front_regions:
            print(f"Dumping front Flash 0x{start:05X}..0x{start + length - 1:05X} ({length} B)...")
            data, status = client.read_region("FLASH:READ", start, length)
            assert status == "OK" and data is not None
            p = out_dir / fname
            p.write_bytes(data)
            manifest_entries.append(p)

        # 4. Riser normal-mode object dump + UART ISP Flash dump (CH1 & CH2)
        riser_bins = {}
        for ch in (1, 2):
            print(f"\n--- Riser CH{ch}: Normal-mode 500 kbps read-only object dump ---")
            ok, nlines, err = client.send_block(f"RISER:NORM {ch}", timeout=10.0)
            norm_path = out_dir / f"riser_ch{ch}_norm_objs.txt"
            if ok:
                norm_path.write_text(annotate_riser_norm(nlines), encoding="utf-8")
                manifest_entries.append(norm_path)
                for ln in nlines:
                    print(f"  {ln}")
            else:
                norm_path.write_text(f"ERROR: {err}\n" + "\n".join(nlines) + "\n", encoding="utf-8")
                manifest_entries.append(norm_path)
                print(f"  RISER:NORM {ch} failed: {err}")

            print(f"--- Riser CH{ch}: UART ISP entry & identity ---")
            ok, ilines, err = client.send_block(f"RISER:ISP {ch}", timeout=8.0)
            isp_info_path = out_dir / f"riser_ch{ch}_isp_info.txt"
            if not ok:
                isp_info_path.write_text(f"ISP_ENTER_ERROR: {err}\n", encoding="utf-8")
                manifest_entries.append(isp_info_path)
                riser_status[ch] = f"ISP_ENTER_ERROR ({err})"
                print(f"  RISER:ISP {ch} failed: {err}")
                continue

            for ln in ilines:
                print(f"  {ln}")

            print(f"--- Riser CH{ch}: UART ISP Flash read (32 KB, 0x0000..0x7FFF) ---")
            data, status = client.read_region(f"RISER:READ {ch}", 0x0000, 0x8000)
            if status == "CRP_ENABLED":
                print(f"  CH{ch} Flash read stopped cleanly: CRP_ENABLED (code 19).")
                isp_info_path.write_text(
                    "\n".join(ilines) + "\nFLASH_READ: CRP_ENABLED\n", encoding="utf-8"
                )
                manifest_entries.append(isp_info_path)
                riser_status[ch] = "CRP_ENABLED"
            else:
                assert data is not None
                isp_info_path.write_text(
                    "\n".join(ilines) + "\nFLASH_READ: OK (32768 bytes)\n", encoding="utf-8"
                )
                manifest_entries.append(isp_info_path)
                rpath = out_dir / f"riser_ch{ch}_flash_32k.bin"
                rpath.write_bytes(data)
                manifest_entries.append(rpath)
                riser_bins[ch] = data
                riser_status[ch] = "OK (32768 bytes)"

            client.send_block("RISER:HOLD", timeout=3.0)

        # 5. Compare CH1 vs CH2 riser Flash images if both succeeded
        parity_note = "N/A (not both dumped)"
        if 1 in riser_bins and 2 in riser_bins:
            b1, b2 = riser_bins[1], riser_bins[2]
            if b1 == b2:
                parity_note = "IDENTICAL (32768/32768 bytes match 100%)"
            else:
                diffs = [i for i in range(len(b1)) if b1[i] != b2[i]]
                first = ", ".join(f"0x{i:04X}" for i in diffs[:16])
                parity_note = f"DIFFERENT ({len(diffs)} bytes differ; first offsets: {first})"
        print(f"\nRiser CH1 vs CH2 Flash parity: {parity_note}")

        # 6. Write manifest with SHA-256 hashes
        ts = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        mlines = [
            f"Stage 1 Read-Only Backup Manifest ({ts})",
            f"Port: {port}",
            f"Dumper IDN: {idn}",
            f"Front Flash Size Detected: {front_flash_bytes} bytes",
            f"Riser CH1 Flash Status: {riser_status.get(1, 'UNKNOWN')}",
            f"Riser CH2 Flash Status: {riser_status.get(2, 'UNKNOWN')}",
            f"Riser CH1 vs CH2 Parity: {parity_note}",
            "",
            "Files (SHA-256, Size):",
        ]
        for p in manifest_entries:
            mlines.append(f"  {sha256_file(p)}  {p.stat().st_size:7d}  {p.name}")
        manifest_path = out_dir / "stage1_manifest.txt"
        manifest_path.write_text("\n".join(mlines) + "\n", encoding="utf-8")
        print(f"\nManifest written to {manifest_path}")
        print("\n".join(mlines[7:]))
        return 0
    finally:
        try:
            client.send_block("RISER:HOLD", timeout=2.0)
        except Exception:
            pass
        ser.close()


if __name__ == "__main__":
    raise SystemExit(main())
