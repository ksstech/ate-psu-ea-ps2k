# ate-psu-ea-ps2k — Native SCPI-99 Open-Source Firmware for EA Elektro-Automatik PS 2000 B Triple

[![Build & Release Firmware](https://github.com/ksstech/ate-psu-ea-ps2k/actions/workflows/build-release.yml/badge.svg)](https://github.com/ksstech/ate-psu-ea-ps2k/actions/workflows/build-release.yml)
[![Latest Release](https://img.shields.io/github/v/release/ksstech/ate-psu-ea-ps2k?sort=semver)](https://github.com/ksstech/ate-psu-ea-ps2k/releases)
[![License: AGPLv3 / Commercial](https://img.shields.io/badge/license-AGPLv3%20%2F%20Commercial-blue.svg)](LICENSE)
[![Target: EA-PS 2000 B Triple](https://img.shields.io/badge/hardware-EA--PS%202000%20B%20Triple-0ea5e9.svg)](#supported-hardware-models)

Custom bare-metal open-source firmware, hardware reverse-engineering documentation, and automated DMM calibration / HIL verification tools for the **EA Elektro-Automatik PS 2000 B Triple** laboratory DC power supply series (`LPC1752` front MCU + dual `LPC1315` isolated riser MCUs).

Verified end-to-end on bench unit **EA-PS 2342-06B** (`0–42 V / 6 A / 100 W × 2`, Article `39200120`, stock `V3.02` + `V4.06`). **100% reversible to stock firmware at any time** — factory bootloader (`PS2000T`), factory `FLASH_CAL`, and both risers' internal factory EEPROM are never erased or modified.

---

## Why Replace Stock Firmware? (Stock `V3.02`/`V4.06` vs. OpenFW `0.5.6`/`v5.08`)

| Capability | Stock EA Firmware (`V3.02` + `V4.06`) | OpenFW (`0.5.6` + `OpenRiser v5.08`) |
|---|---|---|
| **Remote Protocol** | Proprietary EA binary telegrams (requires PC/RPi5 middleware for SCPI) | **Native IEEE 488.2 / SCPI-99 subset directly over USB CDC** (`115200 8N1`, semicolon chaining, `SYST:ERR?`, `*OPC?`/`*WAI`, `MEAS:STAT:BOTH?`) |
| **Voltage DAC Resolution** | `10-bit` PWM (`46.5 mV` staircase steps — cannot resolve `10 mV`!) | **`13-bit` PWM (`8.79 kHz`, `5.9 mV` LSB)**, runtime configurable `10/12/13/14-bit` while OFF |
| **Voltage Accuracy (`0.5–42 V`)** | Factory linear cal (`±30–60 mV` mid-scale bow) | **DMM quadratic bow calibration (`CAL:QUAD`)**: **`4.04 mV` max set error (`0.0096% FS`)**, `8.03 mV` max meas error on CH1 (Keysight `34465A`) |
| **Current Accuracy (`20 mA–5 A`)** | Factory linear cal | **`2.34 / 2.85 mA` max set error**, `3.34 / 3.03 mA` max meas error (CH1/CH2) |
| **Cold Boot Time** | `~4.0 s` (ISP RAM upload to risers on every power-on) | **`< 360 ms`** (permanent `LPC1315` internal Flash boot, 4-layer `NO CRP` guard) |
| **Front Panel Encoders** | Skipped / erratic detents | Crisp **Gray-code quadrature** decoding + `20 mV` OFF-only zero suppression |
| **Programmable Slew & Power Cap** | None | **Zeroed-ref soft-start slew (`VOLT:SLEW`)** + critically damped **constant-power foldback (`POW:LIM`)** |
| **Transient Capture** | None | Pre-median `32×`-oversampled **`V_min` / `I_peak` latch** (`MEAS:PEAK?`, `~1 ms` window per `~5.5 ms` pass) |
| **Safety & Watchdogs** | Stock OVP/OCP/OPP/OTP | All stock protections preserved + **`4 s` front WWDT**, **`250 ms` riser WWDT**, **`1.5 s` comm-loss latch**, NTC open/short fault, safe tracking contract, 13-field `MEAS:STAT:BOTH?` |
| **Firmware Updates** | Manual front-panel button combo (`PS2000T` USB MSC) | **Hands-free resident `0xB000` USB CDC updater** (`flash_front.py`, `flash_riser.py` on Windows & Linux; `1.27 s` on RPi5) |

---

## Current Production Release (`SYST:FW:VER?` → `0.5.6,5.08,5.08,0.2.1`)

| MCU / Region | Firmware | Flash Used / Capacity | Free | Notes |
|---|---|---:|---:|---|
| Front `LPC1752` App (`0x2000..0xAFFF`) | **`0.5.6`** | `32,900 / 36,864` B *(CI: `34,160` B)* | `3,964` B *(CI: `2,704` B)* | RAM `.data + .bss = 2,928 B` (`9,360 B` stack headroom below `0x10003000`); line-atomic USB TX + `USB_Reset_Event`, ACK-aware `*OPC?`, 13-field `MEAS:STAT:BOTH?`, Sector 15 wear-leveled NVM |
| Front `LPC1752` Resident Updater (`0xB000..0xDFFF`) | **`0.2.1`** | `11,168 / 12,288` B *(CI: `11,892` B)* | `1,120` B *(CI: `396` B)* | Combined hands-free USB CDC IAP updater for Front (`0x2000..0xAFFF`) and selective CH1/CH2 `LPC1315` UART ISP flashing (`L3` + `L6` + `-flto`, `NO CRP` `0x02FC = 0xFFFFFFFF` enforced) |
| CH1 & CH2 `LPC1315` Risers (`0x0000..0x7FFF`) | **`OpenRiser v5.08`** | `6,656 / 32,768` B *(CI: `6,912` B)* | `26,112` B *(CI: `25,856` B)* | Direct Flash boot (`< 360 ms`), `13-bit` PWM, `1.0 MHz` `32×` ADC + median + IIR, `CAL:QUAD`, `VOLT:SLEW`, `POW:LIM`, `250 ms` WWDT, `MEAS:PEAK?`, NTC plausibility |

### Supported Hardware Models
Nominal voltage, current, and power ratings are read directly from the unit's untouched factory `FLASH_CAL` and riser EEPROM at boot (nothing is hardcoded to 42 V / 6 A):

| Model | Ratings | Status |
|---|---|---|
| **EA-PS 2342-06B** | `0–42 V / 0–6 A / 100 W × 2` + `5 V` aux | **Live bench-verified & ATE signed off** |
| EA-PS 2342-10B / 2384-05B / 2384-20B | Same `PS2000B Triple` (`LPC1752` + 2× `LPC1315`) platform | Architecture-compatible *(untested on hardware — back up stock flash first & [submit a compatibility report](https://github.com/ksstech/ate-psu-ea-ps2k/issues/new?template=compatibility-report.md))* |

### DMM Accuracy & Oscilloscope Verification (`Keysight 34465A` + `Rigol MHO98` on `OUT1`)

![Stock V4.06 vs OpenFW 0.5.6 Bench Accuracy](docs/figures/cal_accuracy_comparison.png)

| PWM `13→12` Reconfig While OFF → `OUTP ON @ 5.0 V` (`20 ms/div`) | Slew Soft-Start `10 V @ 5 V/s` (`5 ms/div`) |
|---|---|
| ![H2 clean turn-on](docs/figures/scope_h2_pwm12_turnon.png) | ![M7 slew soft-start](docs/figures/scope_m7_slew_5msdiv.png) |

---

## Quick Start: Build, Flash & Stock Rollback

### 1. Build From Source
Requires `arm-none-eabi-gcc`, `cmake`, `ninja`, and `python3`:
```bash
# Front LPC1752 app (ps2342_open.bin) & resident updater
cmake -S firmware -B build/dumper -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
cmake --build build/dumper --target ps2342_open.elf

# Riser LPC1315 permanent Flash image (riser_open_flash.bin, hard-pinned NO CRP)
cmake -S firmware/riser -B build/riser -G Ninja -DCMAKE_TOOLCHAIN_FILE=../cmake/arm-none-eabi.cmake
cmake --build build/riser --target riser_open_flash.elf
```

### 2. Hands-Free Flashing (Windows & Linux)
Once the resident `0xB000` updater (`updater_installer.bin`) is installed via the stock `PS2000T` USB MSC bootloader, all subsequent updates are hands-free over USB CDC:
```bash
# Flash Front LPC1752 app (page 0 written last, CRC-16 + CRC-32 verified)
python3 tools/flash_front.py build/dumper/ps2342_open.bin

# Flash CH1 & CH2 LPC1315 risers (4-layer NO CRP guard, EEPROM untouched)
python3 tools/flash_riser.py --ch 1 --no-reboot build/riser/riser_open_flash.bin
python3 tools/flash_riser.py --ch 2 build/riser/riser_open_flash.bin
```

### 3. 100% Reversible 1-Step Stock Rollback
Always dump your factory flash & risers first (`dumper.bin` + `tools/dump_all.py`). To return to stock EA `V3.02` + `V4.06` at any time:
```bash
python3 tools/flash_riser.py --ch 2 --no-reboot backups/riser_ch2_flash_32k.bin
python3 tools/flash_riser.py --ch 1 --no-reboot backups/riser_ch1_flash_32k.bin
python3 tools/flash_front.py backups/ps2342-06b_v3.02_stock.bin
```
*(Or hold `CH1 ON/OFF` + `CH1 PRESET` while powering on to enter the untouched factory `PS2000T` USB MSC bootloader.)*

---

## Repository Layout

| Path | Description |
|---|---|
| `firmware/app/` | Bare-metal `LPC1752` front-panel application (`0.5.6`, native SCPI-style subset, HMI, Sector 15 NVM). |
| `firmware/dumper/` | Stage 1 flash dumper (`dumper.elf`) plus shared front-MCU files: `sysinit.c` (`ps2342_open.elf`, `updater.elf`, `updater_installer.elf`), `startup_lpc1752.c` & `lcd_status.c` (`updater_installer.elf`), and shared headers (`board_pins.h`, `usb_cdc.h`, `app_usbd_cfg.h`, `seg7_font.h`). |
| `firmware/riser/` | Bare-metal `LPC1315` riser firmware (`OpenRiser v5.08`, Flash-linked with hard-pinned `NO CRP` and clean-room `riser_ee.h`). |
| `firmware/updater/` & `firmware/updater_installer/` | Combined resident `0xB000` Front + Riser Mini-Updater (`0.2.1`) and hands-free installer. |
| `third_party/lpcopen/` | NXP Semiconductors LPCOpen HAL (`lpc_chip_175x_6x`, `lpc_chip_13xx`); see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). |
| `tools/` | Cross-platform page-0-last flashers (`flash_front.py`, `flash_riser.py`), `NO CRP` image auditor (`patch_lpc1315_flash.py`), DMM calibration (`cal_voltage_dmm.py`, `cal_current_dmm.py`), and HIL/scope suites (`hil_test.py`, `test_inc1_safety.py`, `test_inc2_ate.py`, `test_inc3_scope.py`, `test_n16_usb_reset.py`, `test_riser_r3.py`, `test_release_051.py`, `test_front_panel.py`). |
| [docs/stage3-bench-verification.md](docs/stage3-bench-verification.md) | Complete Flash memory map, SCPI-99 quick reference, calibration data, RPi5 Option B2 (`ser2net` + VirtualHere) deployment, and open items. |
| [docs/scpi-middleware-vs-native-comparison.md](docs/scpi-middleware-vs-native-comparison.md) | Command-by-command diff between legacy RPi5 gateway and native SCPI (`0.5.6`). |
| [docs/stage2-bootloader-and-riser-analysis.md](docs/stage2-bootloader-and-riser-analysis.md) | Full disassembly and analysis of stock `PS2000T` bootloader (`0x0000..0x1FFF`) and stock riser `V4.06`. |
| [docs/ea-ps2000-firmware-background.md](docs/ea-ps2000-firmware-background.md) | Hardware architecture, firmware lineage, and reverse-engineering reference. |
| [CHANGELOG.md](CHANGELOG.md) & [TODO.md](TODO.md) | Complete engineering history and public launch / backlog tracker. |

---

## Acknowledgements, Copyright & Licensing

- **Acknowledgement:** Thanks to Unified Engineering for publishing their earlier notes on the EA-PS 2000B hardware architecture, which were studied during initial research. All firmware in this repository is an independent bare-metal implementation linking only NXP Semiconductors' LPCOpen drivers (`third_party/lpcopen/`).
- **Copyright 2026 Andre M. Maree / KSS Technologies (Pty) Ltd.**
- **Dual License:** Released under the **GNU Affero General Public License v3.0** ([LICENSE](LICENSE)). For commercial use without AGPLv3 copyleft obligations, prior written approval and a commercial license are required — see [COMMERCIAL_LICENSE.md](COMMERCIAL_LICENSE.md). Third-party NXP LPCOpen notices are in [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).
