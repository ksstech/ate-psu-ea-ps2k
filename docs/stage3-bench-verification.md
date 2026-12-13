# Stage 3 Implementation & Live Bench Verification Report

**Target Unit:** EA Elektro-Automatik `PS 2342-06B` (Art. `39200120`, S/N `2818700657`, Dual `0–42 V / 6 A / 100 W`)  
**Firmware Version:** `EA-Open,PS 2342-06B,2818700657,0.4.1-ate` (Front `LPC1752`) + `OpenRiser v5.01` (`fw=501`, RAM-booted on both `LPC1315` risers)  
**Bench Instruments Used:** Keysight `34465A` 6.5-digit DMM (`192.168.1.51:5025`, S/N `MY64017316`, wired to `OUT1`) and Shelly PowerStrip 4 Gen4 (`192.168.1.61`, `switch:3`, FW `2.2.0`)

---

## 1. Architecture & Flash Memory Map

All three MCUs remain 100% reversible to stock (`V3.02` + `V4.06`): factory bootloader (`0x0000..0x1FFF`), `FLASH_CAL` (`0xE000..0xEFFF`), and both risers' internal Flash and EEPROM are **never erased or written**.

| MCU / Region | Address | Size | Used | Free | Role |
|---|---|---:|---:|---:|---|
| Front `LPC1752` Bootloader (S0–S1) | `0x0000..0x1FFF` | `8,192` B | `7,776` B | — | **Stock `PS2000T` USB MSC (untouched, read-only)** |
| Front `LPC1752` Application (S2–S10) | `0x2000..0xAFFF` | `36,864` B | **`30,528` B** | **`6,336` B** | Bare-metal SCPI-99 + ATE fast queries + embedded `riser_open.bin` |
| Front `LPC1752` Resident Updater (S11–S13) | `0xB000..0xDFFF` | `12,288` B | `9,764` B | `2,524` B | Hands-free USB CDC IAP updater (`UPD1` magic, S2–S10 only) |
| Front `LPC1752` Factory Cal (S14) | `0xE000..0xEFFF` | `4,096` B | `288` B | — | **Stock `FLASH_CAL` (untouched, read-only)** |
| Front `LPC1752` User NVM (S15) | `0xF000..0xFFFF` | `4,096` B | `16 × 256` B | wear-leveled | CRC-32 user settings (`*SAV`/`*RCL`) + `CAL` overlays |
| Riser `LPC1315` RAM-Boot (`CH1` & `CH2`) | `0x10000300..0x10001FDF` | `7,392` B | **`4,004` B** | `3,388` B | Custom `OpenRiser v5.01` loaded at boot via UART ISP |

### Safety & Recovery Guarantees
- **Front-panel Watchdog & Crash Auto-Recovery:** `4.0 s` `LPC_WWDT` + `HardFault`/boot-fail counter automatically drops into the `0xB000` Resident Updater if an application ever faults or fails to run `>= 2 s`.
- **Riser ISP Auto-Fallback:** If UART ISP RAM-boot fails on either channel (`err_stage != 0`), the front MCU automatically falls back to booting stock `V4.06` from internal riser Flash.
- **Preserved Stock Power-Stage Protections (`firmware/riser/main.c`):** OVP (including output-OFF back-feed), OCP, `500 ms` OPP (`120 W`), hysteresis OTP (`< 0x3300` trip / `> 0x3A00` clear), **`PIO0_13` piecewise-linear thermal PWM curve (`0x1C50`)**, `PIO0_8` aux PWM (`OBJ 0F`), `V_set == 0` hardware output disable (`PIO0_17`), live-condition alarm-ack gate, and `1.5 s` comms watchdog.
- **1-Step Stock Rollback:** Hold `CH1 ON/OFF` + `CH1 PRESET` during power-on to enter stock `PS2000T` USB MSC and copy `backups/ps2342-06b_v3.02_stock.bin` as `firmware.bin`, or run `python tools/flash_front.py backups/ps2342-06b_v3.02_stock.bin`.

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

---

## 4. Native SCPI-99 Command Quick Reference (`115200 8N1` / USB CDC)

- **IEEE 488.2:** `*IDN?`, `*RST`, `*CLS`, `*ESR?`, `*STB?`, `*OPC`, `*OPC?`, `*SAV 0`, `*RCL 0`
- **System:** `SYST:ERR?`, `SYST:VERS?`, `SYST:REM`, `SYST:LOC`, `SYST:RWL`, `SYST:NVM:SAVE`, `SYST:NVM:INFO?`, `SYST:REBOOT`, `SYST:FWUP:ENTER A55A1234`
- **Channel & Output:** `INST:NSEL <1|2>`, `INST:NSEL?`, `INST:SEL <OUT1|OUT2>`, `OUTP <ON|OFF|1|0>`, `OUTP?`, `OUTP:TRAC <ON|OFF>`, `OUTP:TRAC?`, `OUTP:PROT:CLE`
- **Setpoints & Protections:** `VOLT <V>`, `VOLT?`, `CURR <A>`, `CURR?`, `APPL <V>[,<A>]`, `APPL?`, `VOLT:PROT <V>`, `VOLT:PROT?`, `CURR:PROT <A>`, `CURR:PROT?`
- **Measurements & Fast ATE Snapshots:** `MEAS:VOLT?`, `MEAS:CURR?`, `MEAS:POW?`, `MEAS:ALL?`, `MEAS:STAT:BOTH?`, `SETP:BOTH?`, `PROT:BOTH?`, `STAT:QUES:COND?`
- **Guarded Calibration (`PIN = 2342`):**
  - `CAL:SEC:STAT?` / `CAL:SEC:STAT OFF,2342` / `CAL:SEC:STAT ON`
  - `CAL:RAW?` -> `v_os16,i_os16,v_act_raw,i_signed_raw,v_set_raw,i_set_raw`
  - `CAL:COEF? <VSET|ISET|VACT|IACT>` -> `gain,offset,<USER|FACT>`
  - `CAL:COEF <VSET|ISET|VACT|IACT>,<gain>,<offset>`
  - `CAL:SAVE` (persists to wear-leveled Sector 15 NVM)
  - `CAL:DEF` (resets selected channel to factory EEPROM coefficients and saves)
- **Diagnostics:** `DIAG:STATE?`, `DIAG:LCD?`, `DIAG:KEYS?`, `DIAG:RISER?`, `DIAG:RISER:PWM <10|12|13|14>`

---

## 5. ATE / RPi5 Bridge Cutover & Optional Enhancements
1. **Direct USB SCPI:** Connect any SCPI client directly to `COM17` (Windows) or `/dev/ate-psu-ps2k` (Linux) — no bridge required.
2. **RPi5 TCP Bridge (`192.168.1.6:5025`) for `ate-pdu-ext6ch`:** Copy `tools/psu_scpi_driver.py` into `eez-ea-ps2k` and swap `from psu_ps2k_driver import EaPs2k` → `from psu_scpi_driver import EaPs2kScpi as EaPs2k` in `psu_ps2k_bridge.py` to keep `ate-pdu-ext6ch` working over Wi-Fi/TCP with zero ESP32 changes (live-verified via `python tools/psu_scpi_driver.py --self-test-live`).
3. **Optional Future Enhancements (`6,336` B Front Flash Free):** Second-order quadratic bow trim (for `< 3 mV` voltage linearity across `0.5–42 V`), front-panel OVP/OCP edit menu, or optional `SYST:PON:REC` auto-recall on boot.
