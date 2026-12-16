# Stage 3 Implementation & Live Bench Verification Report

**Target Unit:** EA Elektro-Automatik `PS 2342-06B` (Art. `39200120`, S/N `2818700657`, Dual `0–42 V / 6 A / 100 W`)  
**Firmware Versions (`SYST:FW:VER?`):** `0.5.6,5.08,5.08,0.2.1` — Front `0.5.6` (`LPC1752`), CH1 & CH2 `OpenRiser v5.08` (permanent `LPC1315` internal Flash), Resident Mini-Updater `0.2.1` (`0xB000`, `L3` + `L6` + `-flto`, live bench-verified)  
**Bench Instruments Used:** Keysight `34465A` 6.5-digit DMM (`<dmm-ip>:5025`, S/N `MY64017316`), Rigol `MHO98` oscilloscope (`<scope-ip>:5555`, S/N `MHO9A27AM00026`), and Shelly PowerStrip 4 Gen4 (`<rpi-host>1`, `switch:3`, FW `2.2.0`)

---

## 1. Architecture & Flash Memory Map

All three MCUs remain 100% reversible to stock (`V3.02` + `V4.06`): factory front bootloader (`0x0000..0x1FFF`), front `FLASH_CAL` (`0xE000..0xEFFF`), and both risers' internal EEPROM (`0x00..0x7F`) are **never erased or written**. Every riser Flash image enforces **`NO CRP` (`0x02FC = 0xFFFFFFFF`)** at four independent layers (linker script, post-build patcher, host flasher, and `0xB000` updater firmware).

| MCU / Region | Address | Size | Used | Free | Role |
|---|---|---:|---:|---:|---|
| Front `LPC1752` Bootloader (S0–S1) | `0x0000..0x1FFF` | `8,192` B | `7,776` B | — | **Stock `PS2000T` USB MSC (untouched, read-only)** |
| Front `LPC1752` Application (S2–S10) | `0x2000..0xAFFF` | `36,864` B | **`32,900` B** | **`3,964` B** | Native SCPI-style subset + 13-field `MEAS:STAT:BOTH?` + line-atomic USB TX + `USB_Reset_Event` + ACK-aware `*OPC?` + HMI (`0.5.6`; RAM `.data+.bss = 2,928 B`, `9,360 B` stack headroom) |
| Front `LPC1752` Resident Updater (S11–S13) | `0xB000..0xDFFF` | `12,288` B | **`11,168` B** *(CI: `11,892` B)* | **`1,120` B** *(CI: `396` B)* | Combined Front + selective CH1/CH2 Riser ISP updater (`0.2.1`, `UPD1`, `L3` Flash timing + `L6` `GPREG` clear + `-flto`, bench-verified live) |
| Front `LPC1752` Factory Cal (S14) | `0xE000..0xEFFF` | `4,096` B | `288` B | — | **Stock `FLASH_CAL` (untouched, read-only)** |
| Front `LPC1752` User NVM (S15) | `0xF000..0xFFFF` | `4,096` B | `16 × 256` B | wear-leveled | CRC-32 persistent settings (`*SAV`/`*RCL`, long-press `PRESET`) + committed `CAL`/`QUAD` overlays *(M12 accepted trade-off: single-sector ~100 ms wrap erase every 16 saves; power loss during erase falls back safely to factory cal + defaults)* |
| Riser `LPC1315` Flash (`CH1` & `CH2`, S0–S7) | `0x0000..0x7FFF` | `32,768` B | **`6,656` B** | **`26,112` B** | Permanent `OpenRiser v5.08` (`NO CRP`, `< 360 ms` cold boot) |

### Safety & Recovery Guarantees
- **Front-panel Watchdog & Crash Auto-Recovery:** `4.0 s` `LPC_WWDT` + `HardFault`/boot-fail counter automatically drops into the `0xB000` Resident Updater if an application ever faults or fails to run `>= 2 s`. Empirically verified (`L6`): any AC power-off `>= 1.0 s` clears `LPC_RTC->GPREG` and cold-boots the normal application cleanly.
- **Riser Hardware Watchdog (`250 ms` `LPC_WWDT`) & Boot/Comm-Loss Interlock (`H1`, `M1`):** On any riser reset or `> 1.5 s` comms loss (after link active), the riser forces `PIO0_17` HIGH (output OFF) and latches `REXTRA_SYNC_REQ` / `REXTRA_COMM_LOST` in `0x17` byte 6; OpenFront clears `out_req`, re-syncs all OVP/OCP/USER cal/QUAD/slew/power-limit state, raises `-310,"System error"`, and displays `"rIS rSt "` or `"COmm Err"` until `OUTP:PROT:CLE` / front `ON/OFF`.
- **Power-Stage Protections (`firmware/riser/main.c`):** Preserved stock protections: OVP (including output-OFF back-feed), OCP, hysteresis OTP (`< 0x3300` trip / `> 0x3A00` clear), **`PIO0_13` piecewise-linear thermal PWM curve (`0x1C50`)**, `PIO0_8` aux PWM (`OBJ 0F`), `V_set == 0` hardware output disable (`PIO0_17`), and live-condition alarm-ack gate. OpenRiser enhancements: deterministic `500 ms` OPP debounce (`120 W`, refining stock's 500-pass counter), `1.5 s` latched comms watchdog (`M1`), and `AD7` NTC open/short plausibility fault (`L1`: `512..64000`; cold-ambient `[I]` margin at `0 °C` rated minimum is `os16 ≈ 54,900–56,200` for `β = 3435–3950 K`, leaving `~7,800–9,100` counts / `~12–14%` FS below `64,000`, and `~3,530` counts even at `-10 °C` / `β = 4250 K`).
- **Oscilloscope Evidence (`Rigol MHO98` on `OUT1`, `docs/figures/`):**
  - `H2` (PWM `13→12` while OFF followed by `OUTP ON @ 5.0 V`, `20 ms/div` `STOP`): [scope_h2_pwm12_turnon.png](figures/scope_h2_pwm12_turnon.png) (`Vmin = -100.0 mV`, `Vmax = 4.8317 V`, smooth monotonic rise, zero spike/dropout).
  - `M7` (`VOLT 10.0; VOLT:SLEW 5.0; OUTP ON`, `5 ms/div` `STOP`): [scope_m7_slew_5msdiv.png](figures/scope_m7_slew_5msdiv.png) (`Vmin = 164.8 mV`, `Vmax = 692.7 mV` at 35 ms post-trigger, no step > 500 mV).
- **1-Step Stock Rollback:** Run `tools/flash_riser.py --ch 2 --no-reboot backups/riser_ch2_flash_32k.bin`, `--ch 1 --no-reboot backups/riser_ch1_flash_32k.bin`, and `tools/flash_front.py backups/ps2342-06b_v3.02_stock.bin` (or hold `CH1 ON/OFF` + `CH1 PRESET` on power-on for stock `PS2000T` USB MSC).

---

## 2. Live PWM Resolution & Noise Benchmark (`OUT1` on Keysight `34465A`)

Stock `V4.06` configures all 4 PWM timers as **10-bit (`35.16 kHz`)** while factory `OBJ 0C`/`0D` calibration coefficients are native **14-bit (`0..16383`)**, producing `46.5 mV` staircase jumps that cannot resolve `10 mV` steps.

| PWM Mode | Carrier | DAC LSB (`42 V`) | `5.00..5.05 V` (`10 mV` steps measured) | `10 V` Noise Std (`p2p`) | `30 V` Noise Std (`p2p`) | Notes |
|---|---:|---:|---|---:|---:|---|
| Stock `10-bit` | `35.16 kHz` | `46.5 mV` | `0.8, 0.4, 0.2, 0.3, 46.7 mV` | `2.12 mV` (`7.49 mV`) | `3.94 mV` (`15.29 mV`) | Coarse staircase |
| `12-bit` | `17.58 kHz` | `11.8 mV` | `13.4, 12.6, 12.5, 12.2, 12.1 mV` | `1.09 mV` (`3.92 mV`) | `3.66 mV` (`11.14 mV`) | 1 skipped step / 60 mV |
| **`13-bit` (Default)** | **`8.79 kHz`** | **`5.9 mV`** | **`11.2, 6.0, 11.6, 11.4, 6.0 mV`** | **`1.11 mV` (`4.41 mV`)** | **`2.70 mV` (`9.20 mV`)** | **Monotonic `10 mV` steps + lowest `30 V` noise + low mid-duty bow** |
| `14-bit` | `4.39 kHz` | `2.95 mV` | `11.6, 8.5, 8.5, 11.7, 8.9 mV` | `1.39 mV` (`4.45 mV`) | `2.91 mV` (`9.52 mV`) | Slight `-15 mV` mid-duty RC bow |

*(Live-selectable anytime via `DIAG:RISER:PWM <10|12|13|14>`.)*

---

## 3. Before vs. After Calibration Results (`OUT1` on Keysight `34465A`)

### 3.1 Voltage Setpoint & Readback (`CH1`, `0.5 V .. 42.0 V`)
5-point ordinary least-squares calibration (`2, 10, 20, 30, 40 V`) via `tools/cal_voltage_dmm.py`:
- `CH1 VSET`: `gain 36044 -> 36187`, `offset +461 -> +439`
- `CH1 VACT`: `gain 60017 -> 59723`, `offset -216 -> -197`

| Setpoint | Stock `V4.06` Set Err | Stock `V4.06` Meas Err | **Calibrated `0.4.0` DMM V** | **Calibrated Set Err** | **Calibrated Meas Err** | **LCD1** |
|---:|---:|---:|---:|---:|---:|---|
| `0.500 V` | — | — | `0.516833 V` | `+16.83 mV` | `-14.83 mV` | ` 0.50 0.000` |
| `1.000 V` | `+55.47 mV` | `-87.47 mV` | `1.014209 V` | **`+14.21 mV`** | **`-15.21 mV`** | ` 1.00 0.000` |
| `2.000 V` | — | — | `2.009201 V` | **`+9.20 mV`** | **`-11.20 mV`** | ` 2.00 0.000` |
| `5.000 V` | `+42.72 mV` | `-59.72 mV` | `5.001081 V` | **`+1.08 mV`** | **`-2.08 mV`** | ` 5.00 0.000` |
| `10.000 V` | `+33.62 mV` | `-25.62 mV` | `9.987422 V` | **`-12.58 mV`** | **`+7.58 mV`** | ` 9.99 0.000` |
| `15.000 V` | — | — | `14.986107 V` | **`-13.89 mV`** | **`+12.89 mV`** | `15.00 0.000` |
| `20.000 V` | `-19.47 mV` | `+3.47 mV` | `19.982530 V` | **`-17.47 mV`** | **`+5.47 mV`** | `19.99 0.000` |
| `30.000 V` | `-10.20 mV` | `+42.20 mV` | `29.988360 V` | **`-11.64 mV`** | **`+15.64 mV`** | `30.00 0.000` |
| `40.000 V` | — | — | `40.008054 V` | **`+8.05 mV`** | **`-8.05 mV`** | `40.00 0.000` |
| `42.000 V` | `-31.98 mV` | `+70.98 mV` | `42.019662 V` | **`+19.66 mV`** | **`-4.66 mV`** | `42.01 0.000` |
| **Max \|Err\|** | **`55.47 mV`** (`100.6 mV` uncal) | **`87.47 mV`** (`157.6 mV` uncal) | — | **`19.66 mV` (`0.047%` FS)** | **`15.64 mV` (`0.037%` FS)** | Exact half-up |

*(The remaining `±17 mV` (`0.04%` FS) U-shaped residual is the intrinsic second-order INL of the `LPC1315` 12-bit SAR ADC and analog PWM buffer — already **4×–5× tighter** than EA's `0.2%` / `±84 mV` specification while staying 100% compatible with linear `(gain, offset)` math.)*

### 3.2 Voltage Setpoint & Readback (`CH2`, `0.5 V .. 42.0 V`)
5-point ordinary least-squares calibration (`2, 10, 20, 30, 40 V`) via `tools/cal_voltage_dmm.py --channel 2 --zero-current --cold-verify`:
- `CH2 VSET`: `gain 35871 -> 36135`, `offset +442 -> +417`
- `CH2 VACT`: `gain 60245 -> 59749`, `offset -179 -> -166`
- Persisted alongside CH1 in Sector 15 NVM (`slot=7 seq=8 crc=0x7623FB10`), verified across Shelly cold power-cycle (`10.000 V` spot-check: `DMM = 9.998343 V` / `-1.66 mV`, `PSU = 10.001 V` / `+2.66 mV`).

| Setpoint | Pre-Cal Set Err | Pre-Cal Meas Err | **Calibrated `0.4.0` DMM V** | **Calibrated Set Err** | **Calibrated Meas Err** |
|---:|---:|---:|---:|---:|---:|
| `0.500 V` | — | — | `0.521854 V` | `+21.85 mV` | **`+0.15 mV`** |
| `1.000 V` | `+84.11 mV` | `-21.11 mV` | `1.019914 V` | **`+19.91 mV`** | **`-8.91 mV`** |
| `2.000 V` | — | — | `2.015769 V` | **`+15.77 mV`** | **`-7.77 mV`** |
| `5.000 V` | `+38.77 mV` | `+27.23 mV` | `5.004399 V` | **`+4.40 mV`** | **`+4.60 mV`** |
| `10.000 V` | `-8.51 mV` | `+73.51 mV` | `9.992675 V` | **`-7.33 mV`** | **`+8.33 mV`** |
| `15.000 V` | — | — | `14.986206 V` | **`-13.79 mV`** | **`-4.21 mV`** |
| `20.000 V` | `-91.30 mV` | `+136.30 mV` | `19.983403 V` | **`-16.60 mV`** | **`-10.40 mV`** |
| `30.000 V` | `-153.14 mV` | `+239.14 mV` | `29.991915 V` | **`-8.09 mV`** | **`+10.09 mV`** |
| `40.000 V` | — | — | `40.008669 V` | **`+8.67 mV`** | **`-6.67 mV`** |
| `42.000 V` | `-221.31 mV` | `+324.31 mV` | `42.017230 V` | **`+17.23 mV`** | **`-1.23 mV`** |
| **Max \|Err\|** | **`221.31 mV`** | **`324.31 mV`** | — | **`21.85 mV` (`0.052%` FS, 10× better)** | **`10.40 mV` (`0.025%` FS, 31× better)** |

### 3.3 Current Setpoint, Readback, CC Mode & OCP (`CH1` & `CH2`, `20 mA .. 5.000 A`)
5-point ordinary least-squares calibration (`0.10, 0.50, 1.50, 3.00, 5.00 A`, `2.0 V` compliance) via `tools/cal_current_dmm.py --terminal 10A --test-ocp --cold-verify`:
- **`CH1 ISET`:** `36446,+443` → **`36762,+427`** (`Max |Set Err| = 2.34 mA` / `0.039%` FS, down from `35.0 mA`)
- **`CH1 IACT`:** `60205,-897` → **`59644,-855`** (`Max |Meas Err| = 3.34 mA` / `0.056%` FS)
- **`CH2 ISET`:** `33551,+514` → **`33815,+482`** (`Max |Set Err| = 2.85 mA` / `0.047%` FS, down from `23.6 mA`)
- **`CH2 IACT`:** `65357,-1089` → **`64802,-1016`** (`Max |Meas Err| = 3.03 mA` / `0.050%` FS; eliminates `22.4 mA -> 0.000 A` zero-clamping)
- **Live Hardware OCP (`0.200 A`):** Verified on **both** CH1 (`STAT:QUES=0x020`, `0.11 mA`) and CH2 (`STAT:QUES=0x020`, `0.92 mA`) with clean `OUTP:PROT:CLE` recovery.
- **All 8/8 Calibration Slots Persisted:** Sector 15 NVM (`slot=9 seq=10 crc=0xBCD6763F`) verified across Shelly cold power-cycle.

| Set A | CH1 DMM A | CH1 PSU A | CH1 Set/Meas Err | CH2 DMM A | CH2 PSU A | CH2 Set/Meas Err | Mode |
|---:|---:|---:|---|---:|---:|---|---|
| `0.020 A` | `0.01859 A` | `0.021 A` | `-1.41 / +2.41 mA` | `0.01715 A` | `0.020 A` | `-2.85 / +2.85 mA` | `CC` |
| `0.050 A` | `0.04871 A` | `0.049 A` | `-1.29 / +0.29 mA` | `0.04801 A` | `0.050 A` | `-1.99 / +1.99 mA` | `CC` |
| `0.100 A` | `0.10005 A` | `0.101 A` | `+0.05 / +0.95 mA` | `0.09855 A` | `0.101 A` | `-1.45 / +2.45 mA` | `CC` |
| `0.500 A` | `0.49900 A` | `0.500 A` | `-1.00 / +1.00 mA` | `0.49897 A` | `0.502 A` | `-1.03 / +3.03 mA` | `CC` |
| `1.000 A` | `0.99892 A` | `1.000 A` | `-1.08 / +1.08 mA` | `0.99808 A` | `1.001 A` | `-1.92 / +2.92 mA` | `CC` |
| `2.000 A` | `1.99766 A` | `2.001 A` | `-2.34 / +3.34 mA` | `1.99770 A` | `1.999 A` | `-2.30 / +1.30 mA` | `CC` |
| `3.500 A` | `3.49817 A` | `3.500 A` | `-1.83 / +1.83 mA` | `3.49819 A` | `3.498 A` | `-1.81 / -0.19 mA` | `CC` |
| `5.000 A` | `5.00045 A` | `5.000 A` | **`+0.45 / -0.45 mA`** | `5.00019 A` | `5.001 A` | **`+0.19 / +0.81 mA`** | `CC` |

### 3.4 Physical Front-Panel HMI Qualification (`tools/test_front_panel.py`)
- Verified all 4 rotary encoders (16-entry Gray-code quadrature table: exact `1:1` CW/CCW detents, gentle 2-click velocity acceleration), all 9 buttons (`PRESET` latch/unlatch, `V-FINE`, `I-FINE`, `ON/OFF` live output, `TRACKING` LED + dual-LCD sync), and `SYST:RWL` remote lockout on physical hardware.

### 3.5 Riser Firmware Hardening & Features (Phases R1–R3: `OpenRiser v5.04` / Front `0.4.3-r3`)
- **Binary Budgets (RAM-booted before Phase R4/R5 Flash persistence):**
  - `build/riser/riser_open.bin`: **`4,784 / 7,392` B** (`2,608` B SRAM headroom free, zero warnings)
  - `build/dumper/ps2342_open.bin`: **`33,720 / 36,864` B** (`3,144` B Flash headroom free, `CRC32=0xE52DD9C3`)
- **Phase R1 (`OpenRiser v5.02` — Safety, Atomicity & `AD0`/`AD6` Characterization):**
  - Armed `LPC1315` `250 ms` hardware `WWDT` (`12 MHz IRC / 4`, `TC = 750,000`), atomic `UART_IRQHandler` ↔ main-loop handoff, and stock `V4.06` unused-GPIO EMI hardening (`DIR0 = 0x0032E3FC | (1<<1)`, `DIR1 = 0x018887A1`).
  - Verified live across `528 s` uptime + Shelly cold power-cycle + `20 s` soak (`80×` WDT timeout, `0` resets, `rxerr=0`), CH1 `10 A` CC (`<= 1.32 mA`) and `0.200 A` OCP (`0.12 mA`).
  - Exposed `OBJ 0x1D` (`AD0` `ref` & `AD6` `lp` in `DIAG:RISER?`): across `0–42 V` (CH2) and `0–3 A` (CH1), `AD0` held within `±34..68 ppm` (`CH1 58344`, `CH2 58268`, `~0.890 * VDDA`) and `AD6` (ratiometric PWM loopback) held within `±20 ppm` (`CH1 50291`, `CH2 50323`); during cold-boot warm-up (`0–20 s`), `AD6` remained flat (`±1` count) while `AD0` rose `+0.08%`.
- **Phase R2 (`OpenRiser v5.03` — Optional Quadratic Mid-Scale Voltage Bow Trim):**
  - Added signed symmetric bow term `quad_bow(x, k2)` (`0` at `0 V` and `42 V`, peaking at `21 V`: `~1.81 mV/LSB` `VSET`, `~1.00 mV/LSB` `VACT`) via `OBJ 0x1E`, backward-compatible Sector 15 NVM storage (`cal_k2[2][2]` carved from zero-filled `pad[]`, preserving all 8/8 existing `USER` slots), `CAL:QUAD` SCPI, and `tools/cal_voltage_dmm.py --quadratic` (`--self-test` recovers synthetic `(gain, offset, k2)` within `<= 1` LSB; preserves existing `USER` `ISET`/`IACT` coefficients).
  - Live CH2 physics verified: at `21 V`, `k2_vact=+100` shifted `+104.0 mV` (`exp +100 mV`) and `k2_vset=+100` shifted `+182.0 mV` (`exp +181 mV`); at `42 V`, shifts were `+3.0 mV / +0.0 mV`; survived Shelly cold power-cycle (`12,-8`) and restored cleanly to `0,0`.
  - **Full Dual-Channel Quadratic Calibration Verified on Keysight `34465A` (`0.500–42.000 V`, persisted in Sector 15 `slot=15 seq=16 crc=0xCCD85CFE`, cold-boot verified):**
    - **CH1:** `VSET=36215,+432`, `VACT=59672,-187`, `QUAD=+19,-27` → **`Max |Set Err| = 4.68 mV` (`0.011% FS`, down from `19.7 mV`)**, **`Max |Meas Err| = 9.98 mV` (`0.024% FS`)** (`30.000 V → 29.99952 V / -0.48 mV`; cold-boot `10 V`: `+1.56 mV`).
    - **CH2:** `VSET=36158,+409`, `VACT=59701,-163`, `QUAD=+19,-7` → **`Max |Set Err| = 8.94 mV` (`0.021% FS`, down from `21.9 mV`; `2–42 V` `<= 6.58 mV`)**, **`Max |Meas Err| = 13.58 mV` (`0.032% FS`)** (`10.000 V → 9.99961 V / -0.39 mV`, `40.000 V → 40.00061 V / +0.61 mV`; cold-boot `10 V`: `+5.67 mV`). Both boards converged to identical `VSET k2 = +19`.
- **Phase R3 (`OpenRiser v5.04` — Slew-Rate Soft-Start, Constant-Power Foldback & OPP/OTP Proof, `tools/test_riser_r3.py`):**
  - **Programmable voltage slew-rate (`OBJ 0x1F`, `VOLT:SLEW`):** Verified `5.001 V/s` ramp on open CH2 (`0 -> 10 V`: `t~0.65 s = 2.446 V`, `t~1.25 s = 5.685 V`, `t~2.5 s = 10.003 V`; `10 -> 2 V`: `t~0.65 s = 7.614 V`, `t~3.25 s = 2.015 V`), with instant `OUTP OFF` bypass.
  - **Critically damped constant-power foldback (`OBJ 0x20`, `POW:LIM`):** Verified live on CH1 `10 A` DCI (`<= 2.0 V`) with `Iset = 4.000 A`, `POW:LIM 0.500` (`0.504 W`): folded back smoothly to `DMM_I = 2.6941 A` (`p-p = 2.76 mA`), `PSU = 0.187 V / 2.694 A` → **`P = 0.504 W` exact**, and restored to `4.0001 A` (`+0.06 mA`) on `POW:LIM 0`.
  - **Guarded `500 ms` OPP debounce (`OBJ 0x21`, `DIAG:RISER:FAULT OPP`):** Rejected (`-200`) when locked; when unlocked on CH2, did NOT trip at `200 ms` (`QUES=0x101`), tripped cleanly by `650 ms` (`QUES=0x40`, `OUTP=0`), refused `OUTP:PROT:CLE` while active, and cleared cleanly (`0x00`) once fault removed.
  - **Guarded OTP hysteresis & `PIO0_13` thermal PWM curve (`DIAG:RISER:FAULT OTP,<raw>`):** `T=16000` (`0x3E80`) → no trip, exact `tpwm=26880`; `T=12800` (`< 0x3300`) → `QUES=0x80`, `OUTP=0`, exact `tpwm=45056`; `T=13824` (`0x3600`, inside `0x3300..0x3A00` band) + `OUTP:PROT:CLE` → stayed latched `0x80`; `T=15104` (`> 0x3A00`) → auto-cleared to `0x00`.
  - **Shelly cold power-cycle:** Both CH1 & CH2 cold-booted `fw=504 ram=1 err=0 rxerr=0` with all 8/8 `USER` calibrations intact and outputs OFF.

### 3.6 Permanent `LPC1315` Internal Flash Persistence & Combined `0xB000` Updater (Phases R4–R5: `0.5.0` / Flash-Boot `OpenRiser v5.04`)
- **Flash-Linked `OpenRiser v5.04` (`firmware/riser/lpc1315_flash.ld`, `tools/patch_lpc1315_flash.py`):**
  - Built `build/riser/riser_open_flash.bin`: **`5,376 / 32,768` B** (`21` pages, `2 / 8` sectors, **`27,392` B free**), `MSP=0x10001FE0`, `ResetISR=0x000000A5`, valid ARM vector checksum `0x001C = 0xEFFFD076`, hard-pinned **`NO CRP` `0x02FC = 0xFFFFFFFF`**, `CRC32=0xC9625BE3`.
  - Fixed Flash-boot startup in `firmware/riser/startup_riser.c`: `.data` Flash→SRAM copy (`_sidata -> _sdata.._edata`) and `SYSAHBCLKCTRL` bit-12 clock guard before `LPC_USART->LSR` polling.
- **Combined Resident Front + Riser Mini-Updater `v0.2.0` (`0xB000..0xDFFF`, `11,968 / 12,288` B, `320` B free):**
  - Extended `firmware/updater/main.c` with direct-register `115200` bps UART0/UART1 ISP flashing (`RISER:ENTER`, `RISER:ERASE`, `RISER:WRITE`, `RISER:VERIFY`, `RISER:EXIT`), enforcing Part ID `0x3A010523`, Sector `0..7` bounds, vector checksum `== 0`, and firmware-level **`NO CRP` `0x02FC = 0xFFFFFFFF`** gate on both write and CRC-32 readback.
  - Installed hands-free via `updater_installer.bin` (`14,468` B); verified 100% read-only ISP CRC-32 match (`0x569B0B82`) on both untouched stock CH1 and CH2 Flash images prior to any erase.
  - Added host programmer `tools/flash_riser.py` (`--ch 1|2`, `--dry-run`, `--no-reboot`).
- **Slim Flash-Boot Front App `0.5.0` (`27,552 / 36,864` B, `9,312` B free — `+6,168` B front Flash reclaimed, `CRC32=0x3A859C98`):**
  - Removed embedded RAM-boot riser blob and ISP loader from `ps2342_open.elf` (`-DRISER_FLASH_BOOT`); both risers now cold-boot directly from internal `LPC1315` Flash in `< 360 ms`.
- **Staged Flash, Rollback Drill & Live Verification:**
  - **CH2 first:** Flashed `riser_open_flash.bin` in `3.75 s` (`CRC32=0xC9625BE3`) → Shelly cold power-cycle confirmed CH2 `fw=504 ram=0 rxerr=0` alongside untouched stock CH1 `fw=406 ram=0`.
  - **1-command rollback drill:** Restored CH2 to `backups/riser_ch2_flash_32k.bin` (`128` pages, `18.70 s`, `CRC32=0x569B0B82`) → verified both risers back at `fw=406 ram=0` (`10.0315 V` live on Keysight `34465A`).
  - **Both risers permanent:** Re-flashed CH2 (`3.75 s`) and flashed CH1 (`3.75 s`) to `OpenRiser v5.04` (`CRC32=0xC9625BE3` on both); Shelly cold power-cycle verified `0.5.0` + both CH1 & CH2 `fw=504 ram=0 err=0 rxerr=0`.
  - **RAM-boot vs. Flash-boot `~0.15%` electrical shift finding:** Switching from ROM-ISP RAM-boot to direct internal Flash-boot shifted `VDD_MCU` by `~+0.15%` (`AD6 lp`: `50321 -> 50280`, matching stock `V4.06` Flash operating point; stable within `±1` count across Flash cold boots). Re-calibrated Flash-booted CH2 on Keysight `34465A` (`VSET=36080,+422,k2=+19`, `VACT=59798,-160,k2=-8`, Sector 15 wraparound `slot=1 seq=18 crc=0x7CEBE12C`): **`Max |Set Err| = 7.78 mV` (`10.000 V -> 9.999985 V` cold / `9.99899 V` warm, `30.000 V -> 30.00025 V`, `42.000 V -> 42.00302 V`)**, **`Max |Meas Err| = 16.77 mV`**.
  - Verified live `5 V/s` slew soft-start on Keysight `34465A` (`t~0.8 s = 3.716 V`, settled `9.99775 V`) and Flash-booted CH1 `500 ms` OPP debounce + OTP `0x3300`/`0x3A00` hysteresis + `tpwm = 45056` (`rxok=2156 rxerr=0`).
  - **Flash-Boot CH1 Quadratic Calibration Completed (`tools/cal_voltage_dmm.py --channel 1 --quadratic --cold-verify`):** `VSET=36153,+445,k2=+19`, `VACT=59738,-183,k2=-29` (`slot=3 seq=20`, `ISET`/`IACT` preserved): **`Max |Set Err| = 6.01 mV`** (`2–42 V` all within **`±2.13 mV` / `0.005% FS`**), **`Max |Meas Err| = 8.03 mV`** (`0.019% FS`), cold-boot `10.000 V` spot-check **`9.999850 V` (`-0.15 mV`)**.

### 3.7 Final Production Polish (`Front 0.5.1` + `OpenRiser v5.05`, `tools/test_release_051.py` & `tools/hil_test.py`)
- **Single-Session 3-MCU Flash (`25 s` total via `0xB000` `v0.2.0`):** CH2 `OpenRiser v5.05` (`4.05 s`, `5,888` B, `CRC32=0x21D5CC1B`), CH1 `OpenRiser v5.05` (`4.02 s`), Front `0.5.1` (`9.86 s`, `29,492` B, `CRC32=0x0D1BCBA2`).
- **Verified Live (`tools/test_release_051.py` 100% PASS + `tools/hil_test.py --allow-hv` 100% PASS):**
  - `SYST:FW:VER?` → **`0.5.1,5.05,5.05,0.2.0`** (all 3 MCUs + resident updater); `wdt=0`, `rxerr=0` on both risers.
  - **Option A Plain (`20 mV` OFF-only zero suppression, identical on CH1 & CH2):** Both channels read `0.000` (`MEAS:VOLT?`, `MEAS:BOTH?`) and `" 0.00 0.000"` on LCD when OFF & discharged, while `CAL:RAW?` remains raw (`v_act_raw=6` on CH2) and real capacitor discharge (`4.807 V` right after `5 V → OFF`) remains 100% visible.
  - **Stock-Compatible Sector 15 Persistence & Boot-Time Restore:** Fixed stale riser-EEPROM `1.300 A` OCP on cold boot; verified custom `V/I/OVP/OCP/VOLT:SLEW/POW:LIM` saved via `*SAV` (and front-panel long-press `PRESET >= 1.5 s` with `"SAUEd   "` banner) restored identically across a Shelly hard AC cold power-cycle with outputs strictly OFF (`OUTP:ALL? = 0,0`).
  - **`OUTP:ALL`, `MEAS:TEMP?`, `180 Hz` Non-Destructive `V_min`/`I_peak` Latch, `OPP trIP` LCD:** Verified `OUTP:ALL ON/OFF`, `MEAS:TEMP?` (`22070` / `22350`), `10 V → 3 V → 10 V` dip capture (`read1 = read2 = 3.142 V`, `ipk = 0.058 A`, `MEAS:PEAK:CLE → 9.998 V`), and `"OPP trIP"` on LCD2 during guarded OPP trip.
  - **Full Legacy Regression HIL (`tools/hil_test.py --allow-hv`, OUT1):** **`Max |Set Err| = 4.04 mV` (`0.0096% FS`, `20.000 V → 19.99982 V`)**, `Max |Meas Err| = 16.82 mV`, live `5.0 V` hardware OVP trip (`0x010`) & recovery 100% pass.

---

## 4. Native SCPI-Style Subset Command Quick Reference (`115200 8N1` / USB CDC)

*(IEEE 488.2 / SCPI-99 subset; `*ESE`, `*SRE`, and `*TST?` are not implemented.)*

- **IEEE 488.2:** `*IDN?`, `*RST`, `*CLS`, `*ESR?`, `*STB?`, `*WAI`, `*OPC`, `*OPC?`, `*SAV` / `*RCL` *(single-slot Sector 15; optional slot argument ignored)*
- **System:** `SYST:ERR?` (8-deep FIFO with `-350` overflow & `-363` line overrun), `SYST:VERS?`, `SYST:NOM?`, `SYST:FW:VER?` (`<front>,<ch1>,<ch2>,<updater>`), `SYST:REM`, `SYST:LOC`, `SYST:RWL`, `SYST:NVM:SAVE`, `SYST:NVM:INFO?`, `SYST:REBOOT`, `SYST:FWUP:ENTER A55A1234`
- **Channel & Output:** `INST:NSEL <1|2>`, `INST:NSEL?`, `INST:SEL <CH1|CH2|OUT1|OUT2|OUTP1|OUTP2>`, `INST?` / `INST:SEL?`, `OUTP <ON|OFF|1|0>` *(queues `-221,"Settings conflict"` if refused due to latched fault; use `OUTP:PROT:CLE;*OPC?;OUTP ON` to clear and re-enable)*, `OUTP?`, `OUTP:ALL <ON|OFF|1|0>`, `OUTP:ALL?`, `OUTP:TRAC <ON|OFF>`, `OUTP:TRAC?`, `OUTP:PROT:CLE`
- **Setpoints & Protections:** `VOLT <V>`, `VOLT?`, `VOLT:SLEW <V>` *(V/s; optional unit suffix `V` only, `V/s` rejected)*, `VOLT:SLEW?`, `CURR <A>`, `CURR?`, `POW:LIM <W>`, `POW:LIM?`, `APPL <V>[,<A>]`, `APPL?`, `VOLT:PROT <V>`, `VOLT:PROT?`, `CURR:PROT <A>`, `CURR:PROT?`
- **Measurements & Fast ATE Snapshots:** `MEAS:VOLT?`, `MEAS:CURR?`, `MEAS:POW?`, `MEAS:TEMP?` (raw calibrated NTC counts: `< 13056` OTP trip, `> 14848` clear), `MEAS:VOLT:MIN?`, `MEAS:CURR:PEAK?`, `MEAS:PEAK?` *(32×-oversampled pre-median latch, `~1 ms` window per `~5.5 ms` pass)*, `MEAS:PEAK:CLE`, `MEAS:ALL?`, `MEAS:BOTH?`, `MEAS:STAT:BOTH?`, `SETP:BOTH?`, `PROT:BOTH?`, `STAT:QUES:COND?`
- **Guarded Calibration (`PIN = 2342`):**
  - `CAL:SEC:STAT?` / `CAL:SEC:STAT OFF,2342` / `CAL:SEC:STAT ON`
  - `CAL:RAW?` -> `v_os16,i_os16,v_act_raw,i_signed_raw,v_set_raw,i_set_raw` (un-suppressed)
  - `CAL:COEF? <VSET|ISET|VACT|IACT>` -> `gain,offset,<USER|FACT>`
  - `CAL:COEF <VSET|ISET|VACT|IACT>,<gain>,<offset>`
  - `CAL:QUAD?` / `CAL:QUAD <k2_vset>,<k2_vact>` (`[-500..+500]` symmetric quadratic bow trim)
  - `CAL:SAVE` (persists to wear-leveled Sector 15 NVM)
  - `CAL:DEF` (resets selected channel to factory EEPROM coefficients and saves)
- **Diagnostics & Test Hooks:** `DIAG:STATE?`, `DIAG:LCD?`, `DIAG:KEYS?`, `DIAG:RISER?` (includes `wdt=0|1`, `vmin=`, `ipk=`, `ext=0x..`), `DIAG:RISER:PWM <10|12|13|14>` *(PIN-guarded, both outputs OFF)*, `DIAG:RISER:FAULT <OFF|OPP|OTP,<1..13055>|WDT>` *(PIN-guarded except `OFF`; `10 s` auto-expiry; `WDT` is a guarded bench test hook refused while the target channel is ON)*, `DIAG:LINK:DROP <100..5000>` *(PIN-guarded bench test hook that pauses front UART polling for `<ms>`)*

### 4.1 Tracking Contract & Remote-Mode Rule (`M3`, `A3`, `A2`)
- **Tracking Enable (`TRACKING` key or `OUTP:TRAC ON`):**
  - Always forces **both outputs OFF** (`out_req = false` on CH1 and CH2) — enabling tracking never implicitly energises an output.
  - Copies CH1 `v_set`, `i_set`, `ovp`, `ocp`, `v_slew_cps`, and `p_soft_raw` to CH2 so both channels start identically configured.
- **While Tracking Is Active:**
  - Any setpoint or limit change (`VOLT`, `CURR`, `APPL`, `VOLT:PROT`, `CURR:PROT`, `VOLT:SLEW`, `POW:LIM`, or front-panel encoders) mirrors across CH1 ↔ CH2.
  - `OUTP ON/OFF` mirrors across both channels (refused on both if either channel has an active fault/alarm); `OUTP:PROT:CLE` acknowledges both channels while tracking is active.
  - **Coupled Alarm Shutdown:** An alarm or fault trip (`OVP`, `OCP`, `OPP`, `OT`, riser reset, or comm loss) on either channel immediately clears `out_req` on **both** channels.
- **Boot / `*RCL` With `tracking == 1`:**
  - Both outputs start OFF and CH1's tracked parameters apply consistently to both channels.
- **Remote-Mode Rule (`A2`):**
  - Every remote state-mutating SCPI command (`OUTP`, `OUTP:ALL`, `OUTP:TRAC`, `OUTP:PROT:CLE`, `VOLT`, `CURR`, `APPL`, `VOLT:PROT`, `CURR:PROT`, `VOLT:SLEW`, `POW:LIM`, `*RCL`, `CAL:COEF`, `CAL:QUAD`, `CAL:DEF`, `DIAG:RISER:FAULT`, `DIAG:RISER:PWM`, `DIAG:LINK:DROP`) sets `g_remote = true` (illuminating `REM` on LCD and locking local rotary encoders until `SYST:LOC` or a local key press when not `RWL`).
  - Read-only queries (`MEAS:*?`, `CAL:*?`, `DIAG:*?`, `*IDN?`, `SYST:*?`) leave `g_remote` unchanged.

---

## 5. Direct Native SCPI Deployment (RPi5 Option B2: `ser2net` `:5025` + VirtualHere — Zero RPi5 Gateway)
The EA-PS 2342-06B connects to the RPi5 (`vh-rp5` / `<rpi-host>`) USB port with the legacy Python `psu_ps2k_bridge.py` / `psu_ps2k_driver.py` gateway stack **retired**. RPi5 runs **Option B2** (dual one-at-a-time raw transport, synced in `eez-ea-ps2k/ser2net.yaml` and `99-ate-psu-ps2k.rules`):
- **TCP (`<rpi-host>:5025`):** `ser2net` (`tcp(nodelay=true),5025` ↔ `/dev/ate-psu-ps2k`, `115200n81,local`, `max-connections: 1`, `kickolduser: false`, `timeout: 30`, zero protocol translation) serving `ate-pdu-ext6ch` (`0.1.0.6+`, live-verified `PSU:STAT? = UP`) and EEZ Studio TCP.
- **USB (VirtualHere `vh-rp5:7575`):** `232e/18` un-ignored for on-demand workstation COM access whenever `:5025` is idle (`PSU:LINK OFF`). `/dev/ate-psu-ps2k` is scoped to `ATTRS{serial}=="PS2342OPEN"` so `ser2net` never races with the `0xB000` updater (`Serial="UPDATER1"`).

Full SCPI diff and client migration notes are in [scpi-middleware-vs-native-comparison.md](scpi-middleware-vs-native-comparison.md).

### 5.1 Hands-Free Resident Updater & Front Firmware Upgrade Procedure (USB CDC)

Because `ser2net` binds `/dev/ate-psu-ps2k` strictly to `ATTRS{serial}=="PS2342OPEN"`, the `0xB000` resident updater (`Serial="UPDATER1"`) is intentionally isolated from `:5025` TCP passthrough. Firmware updates must therefore run over **direct USB CDC** on the USB host (e.g. RPi5 `/dev/ttyACM*` or VirtualHere workstation COM port) while no TCP client holds `:5025`:

1. **Quiesce downstream loads & release `:5025`:** Disconnect any upstream SCPI/TCP client holding `:5025` (for `ate-pdu-ext6ch`, open output taps and supply relays and send `PSU:LINK OFF` — see `ate-pdu-ext6ch/docs/firmware/psu-firmware-update-procedure.md`). `ser2net` releases `/dev/ttyACM*` immediately once the TCP socket closes; no `ser2net` or VirtualHere service restart is needed.
2. **Verify no HV bench loads remain attached:** Entering `UPDATER1` / `updater_installer.bin` holds both `LPC1315` risers in reset (`OUT1`/`OUT2` drop to `0 V`) and normal app boot always starts with outputs OFF (`OUTP:ALL? = 0,0`).
3. **Hands-free `0xB000` Resident Updater upgrade (only when upgrading the updater itself):**
   ```bash
   python3 tools/flash_front.py updater_installer.bin
   ```
   The existing resident updater flashes `updater_installer.bin` into `0x2000..0xAFFF` and reboots into it; `updater_installer.bin` verifies the `LPC1752` Part ID (`0x25001121`), erases/programs/byte-verifies Sectors 11–13 (`0xB000..0xDFFF`), shows `InStALL dOnE` on LCD, and automatically jumps into the newly installed `UPDATER1`.
4. **Flash Front application (`ps2342_open.bin`) via the active `UPDATER1`:**
   ```bash
   python3 tools/flash_front.py ps2342_open.bin
   ```
   Page 0 (`0x2000`) is written last with per-page CRC-16 readback + full-image CRC-32 verification, followed by soft reboot back to `PS2342OPEN`.
5. **Post-flash verification & cold power-cycle:**
   - Verify `*IDN?`, `SYST:FW:VER?`, `SYST:ERR?` (`0,"No error"`), `OUTP:ALL?` (`0,0`), `DIAG:RISER?` (`fw=508 ram=0 err=0 pwm=13 wdt=0 ext=0x00`), `DIAG:STATE?` (`ok=1 rxerr=0 txdrop=0`), and `CAL:QUAD?` preserved in Sector 15 NVM.
   - Run one AC cold power-cycle (`>= 4 s` off) and re-verify `SYST:FW:VER?`, `OUTP:ALL? == 0,0`, and `DIAG:RISER?` (confirming `L6` `GPREG` clear so the unit cold-boots cleanly into the application).
   - Re-attach the upstream TCP client (e.g. `PSU:LINK ON` on `ate-pdu-ext6ch`) and verify `PSU:STAT? == UP` and `PSU:VER?`.

**Live CI Artifact Verification Record (2026-12-16, GitHub Actions Run `49830609902`, Ubuntu `arm-none-eabi-gcc 14.2.1`):**
- `updater_installer.bin` (`14,752 B`, embedding `Updater 0.2.1` `11,892 / 12,288 B`, `396 B` free) flashed via `0.2.0` in **`1.07 s`** → re-enumerated as `EA-PS2342-06B,UPDATER,0.2.1,0xB000`.
- `ps2342_open.bin` (`34,160 B`, `2,704 B` free, `CRC32=0xD27DBEE4` padded) flashed via the new `Updater 0.2.1` + updated `tools/flash_front.py` in **`1.26 s`** → `SYST:FW:VER? = 0.5.6,5.08,5.08,0.2.1`, `SYST:ERR? = 0,"No error"`, both risers `fw=508 ram=0 err=0 wdt=0 rxerr=0`, Sector 15 `CAL:QUAD` intact (`CH1 19,-29`, `CH2 19,-8`).
- Survived a `4 s` Shelly AC cold power-cycle cleanly (`OUTP:ALL? = 0,0`, `0.5.6,5.08,5.08,0.2.1`, `err=0 rxerr=0`) and reconnected cleanly to `ate-pdu-ext6ch` (`0.1.0.10`: `PSU:STAT? = UP`, `PSU:VER? = 0.5.6,5.08,5.08,0.2.1`).

---

## 6. Open Items & Deferred Backlog (Non-Blocking)

The `0.5.6,5.08,5.08,0.2.1` release is signed off for both attended bench use and unattended ATE use. The non-blocking items below are tracked for future maintenance releases:

- **USB TX / Diagnostics (`NIT-1`..`NIT-5`):**
  - `NIT-1` (`usbrst` / `rstbusy` counters in `DIAG:STATE?`), `NIT-2` (exact overflow byte count), `NIT-3` (`usb_cdc_discard_partial()`), and `NIT-5` (`.data + .bss = 2,928 B`, `9,360 B` stack headroom) are implemented in **`0.5.6`**; only the discriminating immediate-close `rstbusy >= 1` `[V]` bench capture remains optional.
  - **`NIT-4` (Multi-line block replies under stall):** `DIAG:STATE?`, `DIAG:RISER?`, `DIAG:LCD?`, and `DIAG:KEYS?` are atomic per line, not per multi-line block; after a reported `txdrop` increase, clients must treat in-flight diagnostic block replies as incomplete.
- **Cold-Ambient NTC Verification (`N7`, when convenient):** Capture one cold-soak `DIAG:RISER?` reading (`temp` / `os16`) after standing at `<= 5 °C` to promote the `[I]` divider margin calculation to `[V]`.
- **Riser Vector Table Padding (`G1`, next Riser build `v5.09`):** `firmware/riser/startup_riser.c:49-57` ends at IRQ 24 (ADC); LPC1315 IRQs 25–31 are never enabled in NVIC. Leaving the table at IRQ 24 is accepted for `v5.08`; pad through IRQ 31 if/when `v5.09` is built.
- **Resident Updater (`0.2.1`, DONE — live bench-verified 2026-12-16):** Upgraded resident `0xB000` updater to **`0.2.1`** with Tier A size cleanup, `-flto`, `L3` (`sysinit.c` Flash wait-state order), and `L6` (`GPREG0`/`GPREG1` clear on entry); verified end-to-end flashing CI `ps2342_open.bin` (`1.26 s`) and across a `4 s` AC cold power-cycle (`SYST:FW:VER? = 0.5.6,5.08,5.08,0.2.1`).
