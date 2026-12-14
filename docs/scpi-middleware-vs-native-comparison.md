# Comprehensive SCPI Comparison & Migration Report: RPi5 Middleware vs. Native PSU Firmware (`0.5.6`)

**Purpose:** Exhaustive, source-verified comparison between the emulated TCP/SCPI protocol implemented in the RPi5 middleware (`eez-ea-ps2k/psu_ps2k_bridge.py` v1.1.0) and the native USB CDC SCPI-style subset firmware running directly inside the EA-PS 2342-06B (`firmware/app/scpi.c` v`0.5.6`), detailing every syntactic, semantic, transport, and behavioral difference required to retire the RPi5 middleware and upgrade both **`ate-pdu-ext6ch`** and **`eez-ea-ps2k` (EEZ Studio)** to communicate directly with the PSU.

**Verified Source Baselines:**
- RPi5 Middleware (retired 2026-12-14): `z-repo/eez/eez-ea-ps2k/psu_ps2k_bridge.py` (`v1.1.0`), `psu-ps2k-monitor.py`, replaced by RPi5 `ser2net.yaml` (`tcp(nodelay=true),5025` ↔ `/dev/ate-psu-ps2k`) + VirtualHere Option B2
- EEZ Studio Extension: `z-repo/eez/eez-ea-ps2k/eezstudio/package.json` (`v1.0.38`), `psu_ps2k.idf`, `psu_ps2k.sdl`
- ATE PDU Firmware: `z-projects/ate-pdu-ext6ch/firmware/components/psu_ea/psu_ea.c`, `psu_ea.h`, `scpi-client/scpi_client.c`, `scl_usb.c` (`0.1.0.2` → `0.1.0.8`, migrated)
- Native PSU Firmware: `firmware/app/scpi.c` (`0.5.6`), `firmware/app/riser_link.c`, `firmware/app/usb_desc_app.c`, `firmware/app/main.c` (`32,900 / 36,864` B, `3,964` B free) + `OpenRiser v5.08` (`6,656 / 32,768` B)

---

## 1. Executive Summary & Architectural Implications

Retiring the RPi5 middleware (`psu_ps2k_bridge.py`) eliminates three layers of fragility (Linux udev/USB autosuspend, Python binary protocol translation, and RPi5 service uptime), **but introduces two fundamental shifts** that must be handled cleanly in both `ate-pdu-ext6ch` and `eez-ea-ps2k`:

### 1.1 Target Architecture: RPi5 Option B2 (`ser2net` Raw `:5025` + VirtualHere, Zero SCPI Middleware)
- The **EA-PS 2342-06B** (`VID=0x232E, PID=0x0018`, USB CDC-ACM IAD `0xEF/0x02/0x01`, `USB_CONFIG_SELF_POWERED`, Serial `"PS2342OPEN"`) connects to the RPi5 (`vh-rp5` / `192.168.1.6`) via USB. The legacy Python binary-protocol gateway stack (`ate-psu-ps2k-bridge.service`, `ate-psu-ps2k-monitor.*`, `/opt/ate-psu-ps2k/`) is **retired**.
- **RPi5 Option B2 (dual one-at-a-time raw transport):**
  - **TCP (`192.168.1.6:5025`):** `ser2net` (`tcp(nodelay=true),5025` ↔ `/dev/ate-psu-ps2k`, `115200n81,local`, `max-connections: 1`, `kickolduser: false`, `timeout: 30`, zero protocol translation). Opens `/dev/ate-psu-ps2k` only while a TCP client is connected (`ate-pdu-ext6ch` in `sclTR_TCP` mode or EEZ Studio TCP).
  - **USB (VirtualHere `vh-rp5:7575`):** `232e/18` is un-ignored so workstations can attach the PSU as a local COM/`ttyACM` port whenever `:5025` is idle (`PSU:LINK OFF`) for direct USB flashing/calibration or EEZ Studio Serial.
- Every client (**`eez-ea-ps2k` / EEZ Studio** and **`ate-pdu-ext6ch`**) speaks **pure native SCPI-99 directly to the PSU firmware (`0.5.6`)** without any middleware translation.

### 1.2 Protocol Paradigm Shift: Custom Request-Reply vs. Standard SCPI-99
The RPi5 middleware did **not** implement standard SCPI-99. It invented a custom line protocol with four major structural differences from standard IEEE 488.2 / SCPI-99 (which our native PSU firmware implements):

| Aspect | RPi5 Middleware (`psu_ps2k_bridge.py` v1.1.0) | Native PSU Firmware (`0.4.1-ate`) | Impact on Clients |
|---|---|---|---|
| **SET command replies** | **Always replies** `"0\n"` on success, `"ERR:<msg>\n"` on error | **Silent** on SET commands (standard SCPI-99); errors queued | **Breaking** for `ate-pdu-ext6ch` (`xIo` expects 1 reply per line) and EEZ `connection.query()` on SETs |
| **Error reporting** | Inline `"ERR:<text>"` on the failing command's reply | 8-deep FIFO queried via **`SYST:ERR?`** (`0,"No error"` / `-100` / `-200` / `-222`) + `*ESR?` / `*STB?` | Clients must query `SYST:ERR?` (or append `;SYST:ERR?` to SET lines!) |
| **Channel addressing** | Channel passed as **first argument** (`VOLT 1,12.5`, `MEAS:ALL? 1`, `OUTP 2,ON`) | Stateful **`INST:NSEL 1\|2`** (or `INST:SEL CH1\|CH2\|OUT1\|OUT2`), semicolon-chainable (`INST:NSEL 1;VOLT 12.5`) | **Breaking** for almost every single-channel command |
| **Command chaining** | **Not supported** (1 command per line) | **Supported** via `;` (up to `199` bytes per line, `s_cmd_line[200]`) | Enables atomic 1-round-trip `INST:NSEL 1;VOLT 12.0;SYST:ERR?`! |
| **Line terminator** | Input `\n` (or `100 ms` timeout); output `\n` | Input `\r`, `\n`, or `\r\n`; output **`\r\n`** | Compatible (`scpi_client.c` and EEZ `qts()` both strip `\r`) |
| **Numeric precision** | 4 decimals (`%.4f`, e.g., `12.0000`) | **3 decimals** (`put_milli`, e.g., `12.000`, `1 mV / 1 mA`) | Compatible with `sscanf("%f")` and `parseFloat()` |
| **`*IDN?` format** | `EA Elektro-Automatik,PS 2342-06B,2818700657,V3.02 ...` | **`EA-Open,PS 2342-06B,2818700657,0.5.2`** | EEZ `package.json` `"idn": "EA,PS 2"` must be updated |
| **`*RST` defaults** | `V=0 V`, **`I=0.0 A`**, `OUTP OFF`, `TRACK OFF` | `V=0 V`, **`I=0.600 A` (10% `Inom`)**, `OVP=46.2 V`, `OCP=6.6 A`, `OUTP OFF`, `TRACK OFF`, `s_sel_ch=0`, `CAL:SEC=ON` | Minor behavioral difference (`I=0.6 A` instead of `0.0 A`) |
| **Arbitration / Lock** | `LOCK <name>`, `UNLOCK`, `LOCK?`, `BRIDGE:VERS?`, `DEV?` | None (single-host USB CDC link; front panel lock via `SYST:RWL`) | Must be removed from `ate-pdu-ext6ch` `xUp()` handshake |
| **JSON & Server Logging** | `INFO?`, `STAT? <ch>`, `LOG:START/STOP/STATUS?` | Not present (no filesystem/JSON bloat on MCU) | Must be removed/replaced in EEZ Studio extension |

---

## 2. Complete Command-by-Command Syntax Comparison

Every single command implemented in `psu_ps2k_bridge.py` (`v1.1.0`) is compared below against `firmware/app/scpi.c` (`0.4.1-ate`).

### 2.1 Identification, Reset & Session Control

| RPi5 Middleware Command | Bridge Reply | Native PSU Equivalent (`0.4.1-ate`) | Native Reply | Status / Notes |
|---|---|---|---|---|
| `*IDN?` | `EA Elektro-Automatik,PS 2342-06B,2818700657,V3.02 ...` | `*IDN?` | `EA-Open,PS 2342-06B,2818700657,0.4.1-ate` | **Compatible** (manufacturer/version string differs) |
| `*RST` | `0` | `*RST` (or `*RST;SYST:ERR?`) | *(silent)* (or `0,"No error"`) | **Syntax same**, reply silent, sets `I=0.600 A` (not `0 A`) |
| `SYST:REM <ch>` | `0` | `SYST:REM` | *(silent)* | **Syntax change:** no `<ch>` arg (global); extra arg currently ignored if passed |
| `SYST:LOC <ch>` | `0` | `SYST:LOC` | *(silent)* | **Syntax change:** no `<ch>` arg (global); extra arg currently ignored if passed |
| `BRIDGE:VERS?` | `1.1.0` | **Removed** (use `*IDN?` / `SYST:VERS?` → `1999.0`) | `-100,"Command error"` | **Bridge-only** — remove from `ate-pdu-ext6ch` `xUp()` |
| `LOCK <name>` | `0` / `ERR:Locked by ...` | **Removed** (USB is single-host; use `SYST:RWL` for front panel) | `-100,"Command error"` | **Bridge-only** — remove from `ate-pdu-ext6ch` `xUp()` |
| `UNLOCK` | `0` | **Removed** | `-100,"Command error"` | **Bridge-only** |
| `LOCK?` | `<name>` / `NONE` | **Removed** | `-100,"Command error"` | **Bridge-only** |
| `DEV?` | `1` / `0` | **Removed** (use `*IDN?` or `DIAG:STATE?`) | `-100,"Command error"` | **Bridge-only** |
| `INFO?` | JSON `{"manufacturer", "type", "nom_voltage", ...}` | **`SYST:NOM?`** (`42.000,6.000,100.000`) + `*IDN?` | `42.000,6.000,100.000` | **Implemented in `0.4.2-ate`** (replaces JSON `INFO?` in EEZ `Configure` & `Diag`) |

### 2.2 Setpoints, Output & Tracking Control

| RPi5 Middleware Command | Bridge Reply | Native PSU Equivalent (`0.4.1-ate`) | Native Reply | Status / Notes |
|---|---|---|---|---|
| `VOLT <ch>,<v>` | `0` | `INST:NSEL <ch>;VOLT <v>` | *(silent)* | **Syntax change** (comma rejected by `VOLT`!) |
| `CURR <ch>,<a>` | `0` | `INST:NSEL <ch>;CURR <a>` | *(silent)* | **Syntax change** |
| `OUTP <ch>,<ON\|OFF\|1\|0>` | `0` | `INST:NSEL <ch>;OUTP <ON\|OFF\|1\|0>` | *(silent)* | **Syntax change** |
| `OUTP:BOTH <on1>,<on2>` | `0` | **`OUTP:ALL <ON\|OFF\|1\|0>`** (same state) or `INST:NSEL 1;OUTP <on1>;INST:NSEL 2;OUTP <on2>` (per-channel) | *(silent)* | **`OUTP:ALL` & `OUTP:ALL?` added in `0.5.1+`** for `Both On` / `Both Off` |
| `CONF <ch>,<v>,<a>` | `0` | `INST:NSEL <ch>;APPL <v>,<a>` | *(silent)* | **Syntax change** (`APPL` already in `0.4.1-ate`) |
| `CONF:OUTP <ch>,<v>,<a>,<on>` | `0` | `INST:NSEL <ch>;APPL <v>,<a>;OUTP <on>` | *(silent)* | **Used by EEZ `Configure` (tracking branch)** |
| `CONF:BOTH <v1>,<i1>,<o1>,<v2>,<i2>,<o2>` | `0` | `INST:NSEL 1;APPL <v1>,<i1>;OUTP <o1>;INST:NSEL 2;APPL <v2>,<i2>;OUTP <o2>` | *(silent)* | **Used by EEZ `Configure` (`~75` B, fits `199` B buffer)** |
| `CONF:SAFE <ch>,<ovp>,<ocp>,<v>,<a>,<on>` | `0` / `ERR:...` (aborts if `v > ovp` or any step fails) | 2-step safe sequence (see §3.2) OR optional native `CONF:SAFE` | See §3.2 | **CRITICAL — used by `ate-pdu-ext6ch` `xPsuEaSafe()`!** |
| `TRACK <ON\|OFF>` | `0` | `OUTP:TRAC <ON\|OFF\|1\|0>` | *(silent)* | **Syntax change** (also works reliably remotely now!) |
| `TRACK?` | `1` / `0` | `OUTP:TRAC?` | `1` / `0` | **Syntax change** (used as fallback in EEZ `Output`) |

### 2.3 Protections (OVP / OCP)

| RPi5 Middleware Command | Bridge Reply | Native PSU Equivalent (`0.4.1-ate`) | Native Reply | Status / Notes |
|---|---|---|---|---|
| `OVP <ch>,<v>` | `0` | `INST:NSEL <ch>;VOLT:PROT <v>` | *(silent)* | **Syntax change** (used by `ate-pdu-ext6ch` & EEZ `Configure`) |
| `OCP <ch>,<a>` | `0` | `INST:NSEL <ch>;CURR:PROT <a>` | *(silent)* | **Syntax change** (used by `ate-pdu-ext6ch` & EEZ `Configure`) |
| `OVP:BOTH <v1>,<v2>` | `0` | `INST:NSEL 1;VOLT:PROT <v1>;INST:NSEL 2;VOLT:PROT <v2>` | *(silent)* | **Used by EEZ `Configure`** |
| `OCP:BOTH <i1>,<i2>` | `0` | `INST:NSEL 1;CURR:PROT <i1>;INST:NSEL 2;CURR:PROT <i2>` | *(silent)* | **Used by EEZ `Configure`** |
| `OVP? <ch>` | `46.2000` | `INST:NSEL <ch>;VOLT:PROT?` | `46.200` | **Syntax change** + 3 decimals |
| `OCP? <ch>` | `6.6000` | `INST:NSEL <ch>;CURR:PROT?` | `6.600` | **Syntax change** + 3 decimals |
| `PROT:BOTH?` | `ovp1,ocp1\|ovp2,ocp2` (4 dec) | **`PROT:BOTH?`** | `ovp1,ocp1\|ovp2,ocp2` (3 dec) | **100% DROP-IN MATCH in `0.4.1-ate`!** |

### 2.4 Measurements & Setpoint Readbacks

| RPi5 Middleware Command | Bridge Reply | Native PSU Equivalent (`0.4.1-ate`) | Native Reply | Status / Notes |
|---|---|---|---|---|
| `MEAS:VOLT? <ch>` | `12.0010` | `INST:NSEL <ch>;MEAS:VOLT?` | `12.001` | **Syntax change** + 3 decimals |
| `MEAS:CURR? <ch>` | `0.5000` | `INST:NSEL <ch>;MEAS:CURR?` | `0.500` | **Syntax change** + 3 decimals |
| `MEAS:ALL? <ch>` | `v,i,on,CC\|CV,trk` | `INST:NSEL <ch>;MEAS:ALL?` | `v,i,on,CC\|CV,trk` | **Syntax change** (channel via `INST:NSEL`, not trailing arg!) |
| `MEAS:BOTH?` | `v1,i1,on1,m1,t1\|v2,i2,on2,m2,t2` | **`MEAS:BOTH?`** | `v1,i1,on1,m1,t1\|v2,i2,on2,m2,t2` (3 dec) | **100% DROP-IN MATCH in `0.4.2-ate`!** |
| `MEAS:STAT:BOTH?` | `v,i,on,m,trk,ovp,ocp,opp,otp,rem\|...` | **`MEAS:STAT:BOTH?`** | `v,i,on,m,trk,ovp,ocp,opp,otp,rem,comm_ok,reset_fault,comm_fault\|...` | **13-field superset in `0.5.6`** (`R7(a)`: backward-compatible with 10-field parsers; `ate-pdu-ext6ch` `0.1.0.5+` reads all 13) |
| `SETP:BOTH?` | `v1,i1,on1,trk\|v2,i2,on2,trk` | **`SETP:BOTH?`** | `v1,i1,on1,trk\|v2,i2,on2,trk` | **100% DROP-IN MATCH in `0.4.1-ate`!** |
| `SETP? <ch>` | `v,i,on,trk` | `INST:NSEL <ch>;APPL?` (or parse `SETP:BOTH?`) | `v,i` (2 fields) | **Different** (`APPL?` omits `on,trk`; `SETP:BOTH?` has all 4) |
| `VOLT:SET? <ch>` | `12.0000` | `INST:NSEL <ch>;VOLT?` | `12.000` | **Syntax change** |
| `CURR:SET? <ch>` | `1.0000` | `INST:NSEL <ch>;CURR?` | `1.000` | **Syntax change** |
| `STAT? <ch>` | JSON dict | **Removed** (use `MEAS:STAT:BOTH?` or `STAT:QUES:COND?`) | `-100,"Command error"` | **Bridge-only** |
| `LOG:START/STOP/STATUS?` | `0` / `1` | **Removed** (host-side CSV logging) | `-100,"Command error"` | **Used by EEZ `Logger` & `Log Stop` shortcuts** |

### 2.5 New Capabilities Available ONLY in Native PSU Firmware (`0.5.2` + `OpenRiser v5.07`)
These did not exist in the RPi5 bridge and are now directly available to both `ate-pdu-ext6ch` and EEZ Studio:
- **IEEE 488.2 / SCPI-style subset:** `*CLS`, `*WAI`, `*OPC`, `*OPC?` (real dirty-flush + riser `0x17` sync), `*ESR?`, `*STB?`, `*SAV` / `*RCL` (single-slot Sector 15, argument ignored), `SYST:ERR?` (8-deep FIFO with `-350` overflow & `-363` line overrun), `SYST:VERS?`, `SYST:FW:VER?` (`<front>,<ch1>,<ch2>,<updater>`), `SYST:RWL`, `SYST:NVM:SAVE`, `SYST:NVM:INFO?`, `MEAS:POW?`, `MEAS:TEMP?`, `MEAS:PEAK?`, `MEAS:VOLT:MIN?`, `MEAS:CURR:PEAK?`, `MEAS:PEAK:CLE`, `STAT:QUES:COND?`.
- **Output, Slew, Power Foldback & Zero Suppression:** `OUTP:ALL` / `OUTP:ALL?`, `VOLT:SLEW` / `VOLT:SLEW?`, `POW:LIM` / `POW:LIM?`, `OUTP:PROT:CLE`, and identical `< 20 mV` OFF-only zero suppression on CH1/CH2.
- **Guarded Calibration (`PIN = 2342`, `5 min` auto-relock):** `CAL:SEC:STAT`, `CAL:RAW?`, `CAL:COEF`, `CAL:COEF?`, `CAL:QUAD`, `CAL:QUAD?`, `CAL:SAVE`, `CAL:DEF`.
- **Diagnostics & Firmware Update:** `DIAG:STATE?`, `DIAG:LCD?`, `DIAG:KEYS?`, `DIAG:RISER?`, `DIAG:RISER:PWM <10|12|13|14>` (requires `CAL:SEC` + both outputs OFF), `DIAG:RISER:FAULT <OFF|OPP|OTP,<1..13055>|WDT>`, `DIAG:LINK:DROP <100..5000>`, `SYST:FWUP:ENTER A55A1234`, `SYST:REBOOT`.

---

## 3. Exact Changes Required in `ate-pdu-ext6ch`

Only **two components** in `ate-pdu-ext6ch` are affected: `components/psu_ea/psu_ea.c` (+ `.h`) and the transport underneath (`components/scpi-client/`).

### 3.1 Commands Actually Sent by `ate-pdu-ext6ch` (`psu_ea.c` Audit)
Every wire command in `psu_ea.c` was audited line-by-line:

| `psu_ea.c` Function (Line) | Current Command to Bridge | Required Direct Native SCPI Command | Expected Reply Check |
|---|---|---|---|
| `xUp()` (L102) | `BRIDGE:VERS?` (`>= 1.1.0`) | **Remove** (optionally check `SYST:VERS?` → `1999.0`) | `1999.0` |
| `xUp()` (L111) | `LOCK PDU-<mac>` | **Remove** (optionally send `*CLS;SYST:REM;SYST:ERR?`) | `0,"No error"` |
| `xUp()` (L119) | `*IDN?` | `*IDN?` (**unchanged**) | Verify starts with `EA-Open,` or `EA` |
| `xReadMeas()` (L69) | `MEAS:STAT:BOTH?` | **`MEAS:STAT:BOTH?` (100% UNCHANGED!)** | Exact 10-field `a\|b` parser works as-is |
| `xReadSet()` (L86) | `SETP:BOTH?` | **`SETP:BOTH?` (100% UNCHANGED!)** | Exact `v,i` parser works as-is |
| `xReadSet()` (L89) | `PROT:BOTH?` | **`PROT:BOTH?` (100% UNCHANGED!)** | Exact `ovp,ocp` parser works as-is |
| `xPsuEaVolt()` (L193) | `VOLT %d,%.3f` | `INST:NSEL %d;VOLT %.3f;SYST:ERR?` | `0,"No error"` (starts with `"0,"`) |
| `xPsuEaCurr()` (L194) | `CURR %d,%.4f` | `INST:NSEL %d;CURR %.3f;SYST:ERR?` | `0,"No error"` |
| `xPsuEaOvp()` (L195) | `OVP %d,%.3f` | `INST:NSEL %d;VOLT:PROT %.3f;SYST:ERR?` | `0,"No error"` |
| `xPsuEaOcp()` (L196) | `OCP %d,%.4f` | `INST:NSEL %d;CURR:PROT %.3f;SYST:ERR?` | `0,"No error"` |
| `xPsuEaOutp()` (L197) | `OUTP %d,%s` | `INST:NSEL %d;OUTP %s;SYST:ERR?` | `0,"No error"` |
| `xPsuEaLocal()` (L199) | `SYST:LOC %d` | `SYST:LOC;SYST:ERR?` | `0,"No error"` |
| `xPsuEaSafe()` (L204) | `CONF:SAFE %d,%.3f,%.4f,%.3f,%.4f,%s` | **See §3.2 below (2-step safe write!)** | `0,"No error"` on each step |

### 3.2 Critical Safety Detail for `xPsuEaSafe()`
In `psu_ps2k_bridge.py` (`L379–395`), `CONF:SAFE` checked `v > ovp` and aborted before `OUTP ON` if any earlier step failed. In `ate-pdu-ext6ch` talking directly to native SCPI:
1. Validate `if (V >= Ovp) return psuE_ARG;` right inside `xPsuEaSafe()` (matching the bridge guard).
2. Execute in **two checked SCPI transactions** (each atomic 1-in/1-out via `;SYST:ERR?`):
   - **Step 1 (Protections + Setpoints):** `INST:NSEL %d;VOLT:PROT %.3f;CURR:PROT %.3f;APPL %.3f,%.3f;SYST:ERR?`
   - **Step 2 (Output — ONLY if Step 1 returned `0,"No error"`):** `INST:NSEL %d;OUTP %s;SYST:ERR?`
   - *(Note: Even better, check `SYST:ERR?` returns `"0,"` AND drain any extra error if a chained command pushed >1 error by sending `*CLS;` at the start of Step 1: `*CLS;INST:NSEL %d;VOLT:PROT %.3f;CURR:PROT %.3f;APPL %.3f,%.3f;SYST:ERR?`!)*
   - **Watch the `VOLT`/`CURR` precision:** Native `parse_milli()` reads up to 3 decimal places (`mV`/`mA`) and cleanly ignores trailing 4th digits (`%.4f` still parses safely, though `%.3f` is cleaner).
   - **OVP/OCP ordering guarantee (`0.5.2`):** `riser_link.c:418-421` blocks `RCTRL_OUT_ON` while `ovp_dirty || ocp_dirty`, and `*OPC?` / `*WAI` (`riser_link.c:505-525`) wait until both channels flush dirty flags and confirm a fresh `0x17` frame. Appending `;*OPC?` after Step 1 replaces the old `60 ms` fixed delay cleanly.

### 3.3 `xQ()` / `xWrite()` Error-Check Update in `psu_ea.c`
- **Before (Bridge):** `xWrite()` checked `strcmp(r, "0") == 0`; `xQ()` checked `strncmp(pcRep, "ERR", 3) == 0`.
- **After (Native SCPI):**
  - Every SET command ends with `;SYST:ERR?` so `scpi_client`'s strict *"1 line out → 1 line back"* contract stays **100% preserved**!
  - `xWrite()` succeeds iff `strncmp(r, "0,", 2) == 0` (`0,"No error"`); otherwise stores `r` (e.g. `-222,"Data out of range"`) in `sE.caErr` and returns `psuE_BRIDGE` (renamed e.g. `psuE_SCPI`).
  - `psuST_OLD` and `psuST_HELD` states in `psu_ea.h` become unused (no bridge version or multi-client lock).

### 3.4 Transport Layer Note (`scpi-client` / VirtualHere)
- `psu_ea.c` communicates line-by-line via `xSclQuery()` (`1` line out → `1` line back).
- Because VirtualHere handles exclusive USB device ownership at the USB-over-IP layer, `BRIDGE:VERS?` and `LOCK` / `UNLOCK` are no longer needed at the SCPI layer; `psu_ea.c` simply validates `*IDN?` on connect and uses `;SYST:ERR?` on every write so the strict 1-line-out / 1-line-back contract remains unchanged across VirtualHere.

---

## 4. Exact Changes Required in `eez-ea-ps2k` (EEZ Studio Extension)

### 4.1 Extension Metadata & Connection (`eezstudio/package.json` & `psu_ps2k.idf`)
1. **`package.json` `properties.idn`:** Change `"EA,PS 2"` → `"EA-Open,PS 2"` (matches `EA-Open,PS 2342-06B,2818700657,0.4.1-ate`).
2. **`package.json` `properties.connection`:** Replace (or augment) `ethernet: { port: 5025 }` with native Serial CDC:
   ```json
   "serial": {
     "defaultBaudRate": 115200,
     "defaultDataBits": 8,
     "defaultStopBits": 1,
     "defaultParity": "none"
   }
   ```
3. **`psu_ps2k.idf` `<ErrorQuery>`:** Change `<ErrorQuery command="*IDN?"/>` → **`<ErrorQuery command="SYST:ERR?"/>`** (now that real SCPI error queueing exists!).

### 4.2 Shortcut-by-Shortcut Migration Audit (`eezstudio/package.json` — All 11 Shortcuts)

| # | Shortcut Name | Commands Currently Used | Required Changes for Direct Native SCPI |
|---|---|---|---|
| 1 | **`Configure`** | `INFO?`, `SETP:BOTH?`, `PROT:BOTH?`, `CONF:BOTH`, `CONF:OUTP`, `OVP:BOTH`, `OVP 1,x`, `OCP:BOTH`, `OCP 1,x`, `MEAS:BOTH?` | • Remove `INFO?` (or use `*IDN?` / optional `SYST:NOM?`; fallback `42 V / 6 A` already works).<br>• Keep `SETP:BOTH?` & `PROT:BOTH?` **unchanged**!<br>• Replace `CONF:BOTH` with `INST:NSEL 1;APPL v1,i1;OUTP o1;INST:NSEL 2;APPL v2,i2;OUTP o2;SYST:ERR?`.<br>• Replace `CONF:OUTP 1,...` with `INST:NSEL 1;APPL v1,i1;OUTP o1;SYST:ERR?`.<br>• Replace `OVP`/`OCP`/`OVP:BOTH`/`OCP:BOTH` with `INST:NSEL ch;VOLT:PROT v;SYST:ERR?` (or chained).<br>• Check error reply with `r.indexOf("0,") !== 0` instead of `indexOf("ERR") === 0`.<br>• Replace `MEAS:BOTH?` with **`MEAS:STAT:BOTH?`** (fields `0..4` are identical!). |
| 2 | **`Live`** | `MEAS:BOTH?` (every 100 ms) | Change `"MEAS:BOTH?"` → **`"MEAS:STAT:BOTH?"`** (1-word change! Bonus: can also render `OVP`/`OCP`/`OPP`/`OTP` trip badges from fields `5..8`!). |
| 3 | **`Output`** | `SETP:BOTH?`, `TRACK?`, `OUTP:BOTH`, `OUTP 1,x`, `OUTP 2,x`, `MEAS:BOTH?` | • Keep `SETP:BOTH?` unchanged.<br>• Fallback `TRACK?` → `OUTP:TRAC?`.<br>• Replace `OUTP:BOTH o1,o2` → `INST:NSEL 1;OUTP o1;INST:NSEL 2;OUTP o2;SYST:ERR?`.<br>• Replace `OUTP 1,x` → `INST:NSEL 1;OUTP x` (`connection.command`).<br>• Replace `MEAS:BOTH?` → `MEAS:STAT:BOTH?`. |
| 4 | **`Logger`** | `LOG:STATUS?`, `LOG:START ...`, `LOG:STOP` | **Bridge-only server CSV logger.** Either remove (use EEZ Studio's built-in Datalogger/Chart) or rewrite as a client-side JS loop polling `MEAS:STAT:BOTH?` and writing CSV locally. |
| 5 | **`CH1 On`** | `OUTP 1,ON` | Change to `INST:NSEL 1;OUTP ON` |
| 6 | **`CH1 Off`** | `OUTP 1,OFF` | Change to `INST:NSEL 1;OUTP OFF` |
| 7 | **`CH2 On`** | `OUTP 2,ON`, `MEAS:BOTH?` | Change to `INST:NSEL 2;OUTP ON` + `MEAS:STAT:BOTH?` |
| 8 | **`CH2 Off`** | `OUTP 2,OFF`, `MEAS:BOTH?` | Change to `INST:NSEL 2;OUTP OFF` + `MEAS:STAT:BOTH?` |
| 9 | **`Both On`** | `OUTP:BOTH ON,ON`, `MEAS:BOTH?` | Change to `INST:NSEL 1;OUTP ON;INST:NSEL 2;OUTP ON;SYST:ERR?` (check `indexOf("0,") !== 0`) + `MEAS:STAT:BOTH?` |
| 10 | **`Both Off`** | `OUTP:BOTH OFF,OFF`, `MEAS:BOTH?` | Change to `INST:NSEL 1;OUTP OFF;INST:NSEL 2;OUTP OFF;SYST:ERR?` + `MEAS:STAT:BOTH?` |
| 11 | **`Log Stop`** | `LOG:STOP` | Remove (or stop client-side logger if rewritten). |
| 12 | **`Reset`** | `*RST` | **Unchanged** (note: sets `I=0.600 A` default instead of `0 A`). |
| 13 | **`Diag`** | `*IDN?`, `INFO?`, `SETP:BOTH?`, `MEAS:BOTH?` | Remove `INFO?` (parse `*IDN?` or use optional `SYST:NOM?` / `DIAG:RISER?`); change `MEAS:BOTH?` → `MEAS:STAT:BOTH?`. |
| — | **New Optional Shortcuts** | — | Add **`Clear Alarms`** (`INST:NSEL 1;OUTP:PROT:CLE;INST:NSEL 2;OUTP:PROT:CLE`) and **`Tracking Toggle`** (`OUTP:TRAC ON/OFF`) — both now work reliably! |

### 4.3 `eez-ea-ps2k` Repo Cleanup (Files Made Redundant)
Once migrated to direct native SCPI, the following files in `eez-ea-ps2k` become obsolete and can be archived/removed:
- `psu_ps2k_driver.py` (legacy EA binary protocol)
- `psu_ps2k_bridge.py` (TCP/SCPI translation server)
- `psu-ps2k-bridge.sh`, `psu-ps2k-bridge.bat`, `psu-ps2k-install.sh`, `psu-ps2k-rpi-deploy.sh`
- `ate-psu-ps2k-bridge.service`, `ate-psu-ps2k-monitor.service`, `ate-psu-ps2k-monitor.timer`, `psu-ps2k-monitor.py`
- *(Keep `99-ate-psu-ps2k.rules` if connecting the PSU to any Linux host — its `VID=232e, PID=0018` match still works verbatim with OpenFW!)*

---

## 5. PSU Firmware Polish Applied in `0.4.2-ate` (Completed & Verified Live)

The following improvements were implemented in `0.4.2-ate` (`30,656 / 36,864` B, `6,208` B free) and live-verified on `COM17`:
1. **Simultaneous OVP + OCP Flush (`firmware/app/riser_link.c` L239–245):** Changed `else if (c->ocp_dirty)` to two independent `if` checks so both OVP and OCP are pushed to the riser **before** the `0x16` `OUTP ON` frame in the exact same `25 ms` poll cycle.
2. **Added `SYST:NOM?` (`firmware/app/scpi.c`):** Returns `42.000,6.000,100.000` (`nom_v,nom_i,nom_p` from read-only `FLASH_CAL`), replacing JSON `INFO?` for EEZ Studio `Configure`/`Diag`.
3. **Added `MEAS:BOTH?` (`firmware/app/scpi.c`):** Returns `v1,i1,on1,CC|CV,trk|v2,i2,on2,CC|CV,trk` (5 fields/channel) as a direct drop-in alongside 10-field `MEAS:STAT:BOTH?`.

---

## 6. Migration Sequence (Kickoff Prompts Installed)

1. **PSU Firmware (`0.4.2-ate`, DONE):** Flashed, live-verified (`SYST:NOM?`, `MEAS:BOTH?`, simultaneous OVP+OCP push, 8/8 `USER` calibrations intact), and committed in `ate-psu-ea-ps2k`.
2. **Upgrade `eez-ea-ps2k` (EEZ Studio Extension):** Follow `z-repo/eez/eez-ea-ps2k/PROMPT_EA_NATIVE_SCPI.md`.
3. **Upgrade `ate-pdu-ext6ch` (`components/psu_ea/psu_ea.c` + VirtualHere client):** Follow `z-projects/ate-pdu-ext6ch/PROMPT_EA_NATIVE_SCPI.md`.
4. **Retire RPi5 Gateway & Configure `vh-rp5` VirtualHere:** Follow `z-projects/ate-esp-testbed/PROMPT_EA_NATIVE_SCPI.md`.
