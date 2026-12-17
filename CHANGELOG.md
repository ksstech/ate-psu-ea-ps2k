# ate-psu-ea-ps2k changelog

Commits happen at regular intervals once changes are agreed upon, tested, and verified; pushing is the owner's responsibility.  
**Version schemes (`G3`):** Entries in this file use repository milestone numbers (`0.0.x`), while on-device firmware versions (`SYST:FW:VER?`) follow independent component versions: Front `LPC1752` (`0.5.x`), Riser `LPC1315` (`v5.0x`), and Resident Updater (`0.2.x`).

## 0.0.31 - 2026-12-16 (CI Build Verified Live on Hardware: Updater 0.2.1 + Front 0.5.6 + Upgrade Procedure Docs)

- **CI & Live Bench Verification (`SYST:FW:VER? = 0.5.6,5.08,5.08,0.2.1`):**
  - Verified GitHub Actions `Build & Release Firmware` (Ubuntu 26.04, `arm-none-eabi-gcc 14.2.1`, run `49830609902`) building all 4 release images cleanly (`ps2342_open.bin` `34,160 B`, `riser_open_flash.bin` `6,912 B` `NO CRP`, `updater_installer.bin` `14,752 B` embedding `Updater 0.2.1` `11,892 B`, `dumper.bin` `14,064 B`).
  - Flashed CI-built `updater_installer.bin` (`0.2.1`) hands-free over USB CDC in `1.07 s` → re-enumerated as `EA-PS2342-06B,UPDATER,0.2.1,0xB000`.
  - Flashed CI-built `ps2342_open.bin` (`0.5.6`) via the new `Updater 0.2.1` and updated `tools/flash_front.py` in `1.26 s` → verified `0.5.6,5.08,5.08,0.2.1`, `SYST:ERR? = 0,"No error"`, both risers `fw=508 ram=0 err=0 wdt=0 rxerr=0`, and Sector 15 `CAL:QUAD` intact.
  - Verified `4 s` AC cold power-cycle recovery (`OUTP:ALL? = 0,0`, `0.5.6,5.08,5.08,0.2.1`, `L6` `GPREG` clear) and clean reconnect to `ate-pdu-ext6ch` (`PSU:STAT? = UP`, `PSU:VER? = 0.5.6,5.08,5.08,0.2.1`).
- **Documentation:**
  - Documented the hands-free USB CDC resident updater & front firmware upgrade procedure in `docs/stage3-bench-verification.md` §5.1; updated `README.md`, `TODO.md`, and `docs/public-launch-kit.md` to `0.5.6,5.08,5.08,0.2.1`.

## 0.0.30 - 2026-12-16 (CI/Release Pipeline, Cross-Platform CMake Fixes, Exposure Assets & Outreach Automation)

- **Cross-Platform Build & Tool Fixes:**
  - Removed hardcoded `.exe` suffixes in `firmware/cmake/arm-none-eabi.cmake` (using `CMAKE_HOST_WIN32` detection) and replaced bare `COMMAND python` with `${Python3_EXECUTABLE}` in `firmware/CMakeLists.txt`.
  - Fixed Quick Start toolchain path in `README.md` (`firmware/cmake/arm-none-eabi.cmake`).
  - Generalized stock-firmware detection in `tools/flash_front.py` to probe `*IDN?` generically instead of matching a single unit serial number.
- **Privacy Scrub:**
  - Removed internal `PROMPT.md` and scrubbed remaining private LAN IPs and hostnames from `CHANGELOG.md`.
- **CI/Release Workflow, Templates & Visuals:**
  - Added `.github/workflows/build-release.yml` (Ubuntu ARM GCC build of `ps2342_open.bin`, `riser_open_flash.bin`, `updater_installer.bin`, and `dumper.bin`, `verify_bin.py` + `NO CRP` `0x02FC == 0xFFFFFFFF` audit, `py_compile`, `SHA256SUMS.txt`, and automated GitHub Release publishing on `v*` tags).
  - Added `.github/ISSUE_TEMPLATE/` (`compatibility-report.md`, `bug-report.md`), README badges, verified Keysight `34465A` accuracy chart (`docs/figures/cal_accuracy_comparison.png`), and `1280×640` GitHub Social Preview banner (`docs/figures/social_preview.png`).
- **Launch & Outreach Automation:**
  - Added `tools/publish_github.py` (`--dry-run` / `--apply`, `--make-public`, 20 GitHub topics, `--check-release`, `--metrics`) and `tools/audit_outreach_targets.py` (read-only `gh api` audit of EA-PS 2000B driver repositories).
  - Added platform-tailored outreach drafts under `docs/outreach/` (EEVblog BBCode, EEZ/Envox Forum, Hackaday.io + blog tip, Reddit & Show HN) and updated `docs/public-launch-kit.md`.

## 0.0.29 - 2026-12-14 (Updater 0.2.1 Tier A Size Optimization + L3/L6 — Source Built & Verified, 1,120 B Free)

- **`Updater 0.2.1` (`firmware/updater/main.c`, `usb_cdc_upd.c`, `startup_updater.c`, `firmware/CMakeLists.txt`):**
  - Freed **`804 B`** (`11,972 B` → **`11,168 / 12,288 B`**, **`1,120 B` free**, 3.5× headroom; RAM `.data=76 B`, `.bss=1,924 B`, `10,288 B` stack headroom; zero compiler warnings) via Tier A cleanup:
    - Removed unused `StopWatch_Init()` (`-120 B`), replaced `SystemCoreClockUpdate()` with fixed `96 MHz` (`UPD_CCLK_HZ`) and direct `PCONP` UART0/1 clock enable (`-418 B`), unified all error replies through `err_reply()`.
    - Compacted `usb_cdc_put_hex32()` to a single 8-nibble loop, trimmed `startup_updater.c` vector table to `USB_IRQn` (IRQ 24, `-40 B`), and enabled `-flto` on `updater.elf`.
  - Added **`L6`** (`GPREG0`/`GPREG1` latched for `INFO?` and cleared immediately on updater entry), inherited **`L3`** (`sysinit.c` Flash wait-state order), and bumped version string to **`0.2.1`** (`N10`).
  - Rebuilt `updater_installer.bin` (`13,672 / 36,864 B`, `23,192 B` free). *(Source verified only; bench unit remains on resident `0.2.0` until next updater flash.)*

## 0.0.28 - 2026-12-14 (Public Release Preparation: Clean-Room Headers, LPCOpen Vendoring, AGPLv3 Dual License, Privacy Scrub & Launch Kit)

- **Clean-Room Decoupling & NXP LPCOpen Vendoring (`P2.2`, `P2.4.1`):**
  - Vendored NXP Semiconductors LPCOpen HAL (`lpc_chip_175x_6x`, `lpc_chip_13xx`) into `third_party/lpcopen/` with verbatim NXP license preserved in `THIRD_PARTY_LICENSES.md`.
  - Replaced `app_usbd_cfg.h`, `font7seg.h` → `seg7_font.h`, and `ee.h` → `riser_ee.h` with clean-room headers (`firmware/dumper/app_usbd_cfg.h`, `firmware/dumper/seg7_font.h`, `firmware/riser/riser_ee.h`).
  - Rebuilt all 5 targets (`ps2342_open.elf`, `dumper.elf`, `updater.elf`, `updater_installer.elf`, `riser_open_flash.elf`) cleanly (`ps2342_open.bin = 32,900 B`, `riser_open_flash.bin = 6,656 B`, bit-identical `CRC32=0x3AD7CD6A`).
  - Removed `reference/EA-PS2000B-open-firmware` git submodule and `.gitmodules`, keeping a single acknowledgement credit in `README.md`.
- **Dual Licensing & Copyright (`P2.1`, `P2.3`):**
  - Added GNU AGPLv3 (`LICENSE`), `COMMERCIAL_LICENSE.md`, and `THIRD_PARTY_LICENSES.md` (`Copyright 2026 Andre M. Maree / KSS Technologies (Pty) Ltd.`).
- **Privacy Scrub & Public Launch Kit (`P2.4.2`, `P2.4.3`, `P3.1`–`P3.3`):**
  - Removed temporary peer-review files (`to-antigravity.md`, `from-antigravity.md`); verified zero tracked files in `backups/`.
  - Replaced local LAN IPs, private hostnames, and personal Windows paths with environment variables (`BENCH_SHELLY_IP`, `BENCH_DMM_IP`, `BENCH_SCOPE_IP`) and placeholders across `tools/` and `docs/`.
  - Rewrote `README.md` for public discoverability (before/after table, embedded Rigol MHO98 scope figures, quick-start build/flash/rollback), added `docs/public-launch-kit.md` (GitHub SEO metadata + EEVblog & GitHub outreach drafts) and `TODO.md`.

## 0.0.27 - 2026-12-14 (Front 0.5.6: R7(a) 13-Field MEAS:STAT:BOTH?, NIT-1..NIT-3/NIT-5, Cross-Platform Linux Flasher & D16/D17 Docs)

- **`Front 0.5.6` (`32,900 / 36,864` B Flash, `3,964` B free; RAM `.data=92 B`, `.bss=2,836 B`, `2,928 B` total, `9,360 B` stack headroom below `MSP=0x10003000`; `CRC32=0x239B52B7`, zero warnings; `SYST:FW:VER? -> 0.5.6,5.08,5.08,0.2.0`):**
  - **`R7(a)` (`firmware/app/scpi.c`, `firmware/app/riser_link.c`):** Appended `,<comm_ok>,<reset_fault>,<comm_fault>` (fields 11–13) to each half of `MEAS:STAT:BOTH?` (backward-compatible with 10-field parsers; activates `xCheckCommOk()` in `ate-pdu-ext6ch` `0.1.0.5+`), and cleared `RSTAT_OUT_ON` when `comm_ok` drops to `false` (`> 500 ms` silence).
  - **`NIT-1` / `NIT-2` / `NIT-3` (`firmware/dumper/usb_cdc.h`, `firmware/app/usb_cdc_app.c`, `firmware/app/scpi.c`):** Added `usbrst=` and `rstbusy=` counters in `DIAG:STATE?`, exact overflow byte counting in `usb_cdc_commit_line()`, and `usb_cdc_discard_partial()` at end of `scpi_process_line()`.
  - **Linux RPi5 flashing (`tools/bench_hw.py`):** Added `/sys/class/tty/ttyACM*` discovery in `find_ea_ports()` so `tools/flash_front.py` and `tools/flash_riser.py` run natively on RPi5 Linux as well as Windows (`Front 0.5.6` flashed & verified on `vh-rp5` in **`1.27 s`**).
  - **Live Verification (`<rpi-host>:5025` + `ate-pdu-ext6ch` `<pdu-ip>`):** Confirmed 13-field `MEAS:STAT:BOTH?`, `DIAG:LINK:DROP 1200` → `comm_ok=0,on=0`, `SYS: usbrst=2 rstbusy=0`, and PDU `PSU:STAT? = UP` / `PSU:VER? = 0.5.6,5.08,5.08,0.2.0`.
- **`D16 / D17` (`docs/scpi-middleware-vs-native-comparison.md`, `docs/stage3-bench-verification.md`, `README.md`):** Reconciled docs with `0.5.6` (13-field `MEAS:STAT:BOTH?`) and live RPi5 Option B2 (`ser2net` `tcp(nodelay=true),5025`, `timeout: 30`, `kickolduser: false` + VirtualHere).
- **Files Updated:** `firmware/dumper/usb_cdc.h`, `firmware/app/usb_cdc_app.c`, `firmware/app/riser_link.c`, `firmware/app/scpi.c`, `tools/bench_hw.py`, `docs/scpi-middleware-vs-native-comparison.md`, `docs/stage3-bench-verification.md`, `README.md`, `CHANGELOG.md`.

## 0.0.26 - 2026-12-14 (Audit Close-Out Housekeeping: G1–G6)

- **`G1` (`docs/stage3-bench-verification.md` §6):** Recorded explicit decision that `firmware/riser/startup_riser.c:49-57` ends at IRQ 24 (ADC) because IRQs 25–31 are never enabled in NVIC; full 32-IRQ padding deferred to next riser build (`v5.09`).
- **`G2` (`README.md`):** Documented `firmware/dumper/` (`dumper.elf` plus shared `sysinit.c` across `ps2342_open.elf`/`updater.elf`/`updater_installer.elf`, `startup_lpc1752.c` + `lcd_status.c` in `updater_installer.elf`, and shared headers `board_pins.h`/`usb_cdc.h`).
- **`G3` (`CHANGELOG.md`):** Documented the two version schemes (`0.0.x` repo milestones vs `0.5.x` / `v5.0x` / `0.2.x` MCU firmware versions) at the top of `CHANGELOG.md`.
- **`G4` (`firmware/riser/main.c:389`):** Recorded the earlier riser PWM-bits comment fix (`10|12|13|14`) that had been applied in code without a changelog line.
- **`G5` (`tools/test_release_051.py`):** Updated hardcoded `0.5.1` / `fw=505` assertions to accept `0.5.x` and `fw >= 505` (matching `L10`/`D18` in `tools/test_riser_r3.py`).
- **`G6` (`docs/stage3-bench-verification.md` §6):** Recorded all remaining non-blocking open items (`NIT-1`..`NIT-5`, pending `N7` cold-soak `[I]→[V]` reading, `G1`, and future `Updater 0.2.1`) in the repository so the temporary peer-review files can be removed cleanly.
- **Files Updated:** `CHANGELOG.md`, `README.md`, `docs/stage3-bench-verification.md`, `tools/test_release_051.py`.

## 0.0.25 - 2026-12-14 (Audit Round 5 Release: Front 0.5.5 — N16 USB Bus-Reset Recovery, N4 Line-Atomic TX, N17 Tracking Clear)

- **`Front 0.5.5` (`32,564 / 36,864` B, `4,300` B free, `CRC32=0x9D8D16A6`, zero warnings; `SYST:FW:VER? -> 0.5.5,5.08,5.08,0.2.0`):**
  - **`N16` (`firmware/app/usb_cdc_app.c`):** Registered `usb_param.USB_Reset_Event = on_usb_reset` (ISR callback clearing `s_tx_busy`, `s_tx_head = s_tx_tail`, `s_rx_queued`, `s_prev_dtr`, and `s_connected`) so a USB bus reset with an armed IN packet never wedges USB TX. Live-verified **5/5 PASS** (`62.0..78.0 ms`) via `tools/test_n16_usb_reset.py` (`pnputil /restart-device` after closing COM17 with an unread `DIAG:STATE?`).
  - **`N4` (`firmware/app/usb_cdc_app.c`):** Added a `256 B` line staging buffer (`s_line_buf`, `usb_cdc_commit_line()`) that commits each complete `\n`-terminated SCPI response line atomically into `s_tx_ring` (or drops the entire line and counts its bytes in `s_tx_drop_cnt`). Live-verified without purging under real TX-ring overflow (`300 × 10` chained `MEAS:VOLT?`): **1,903 lines read, `0` malformed lines, `txdrop=0 -> 7,679` B** (`7,679 / 7 = 1,097` whole lines dropped; `1,903 + 1,097 = 3,000` exact).
  - **`N17` (`firmware/app/scpi.c`):** In tracking mode (`g_tracking`), `OUTP:PROT:CLE` now acknowledges both CH1 and CH2 (`psu_ack_alarms(0); psu_ack_alarms(1);`), matching `psu_set_output()`. Live-verified with CH2 tripped and CH1 selected (`OUTP:PROT:CLE;*OPC?;OUTP ON;SYST:ERR?` → `1`, `0,"No error"`, `OUTP:ALL?=1,1`).
  - **`N12` positive path & full regression (`tools/test_inc2_ate.py`):** **11/11 PASS** including 20/20 `N15`, `N4`, `N17`, and `N12` WDT-while-OFF (`wdt=1`, `-310,"System error"`, clean recovery).
- **Files Added / Updated:**
  - `firmware/app/usb_cdc_app.c`, `firmware/app/scpi.c`
  - `tools/test_inc2_ate.py`, `tools/test_n16_usb_reset.py`
  - `README.md`, `docs/stage3-bench-verification.md`, `CHANGELOG.md`

## 0.0.24 - 2026-12-13 (Audit Round 4 Maintenance Release: Front 0.5.4 + OpenRiser v5.08 — N15, N4, N5, N6, N12, N13 & Tool Polish)

- **`OpenRiser v5.08` (`N13`, `firmware/riser/main.c`):**
  - On OFF-only PWM timer reconfiguration (`do_reconf`), preloads `V_set` MR with `0` whenever `s_v_slew_cps > 0` (matching the `M7` main-loop `v_eff` rule).
  - Built (`6,656 / 32,768` B, `26,112` B free, `CRP@0x2FC=0xFFFFFFFF`, `CRC32=0x3AD7CD6A`, zero warnings) and flashed to CH1 (`4.47 s`) and CH2 (`4.45 s`).
- **`Front 0.5.4` (`N15`, `N4`, `N5`, `N6`, `N12`):**
  - **`N15` (`firmware/app/riser_link.{h,c}`):** Tracks `ack_poll_rx_cnt` / `ack_wait_fresh` when `RCTRL_ACK` is transmitted so `riser_wait_opc()` requires one additional post-ACK fresh `0x17` frame before returning, guaranteeing single-line `OUTP:PROT:CLE;*OPC?;OUTP ON;SYST:ERR?` never sees stale pre-ACK fault bits.
  - **`N4` & `N5` (`firmware/app/usb_cdc_app.c`):** `usb_cdc_write()` now checks `tx_ring_free()` for per-call enqueueing and counts dropped bytes in `s_tx_drop_cnt` *(upgraded to full line-level atomicity in `0.5.5`)*; `on_set_ctrl_line()` flushes queued TX only on a `1 -> 0` DTR edge and never clears an armed `s_tx_busy`; `on_set_line_code()` leaves queued TX and `s_tx_busy` intact.
  - **`N6` (`firmware/app/riser_link.c`, `firmware/app/scpi.c`):** `riser_wait_opc()` waits only for live `comm_ok` channels (returning `false` if both are offline), and `*OPC?` always returns `1` per IEEE 488.2 while queueing `-300` on timeout.
  - **`N12` (`firmware/app/scpi.c`):** `DIAG:RISER:FAULT WDT` now refuses execution (`-200`) while the target channel is ON.
  - Built (`32,332 / 36,864` B, `4,532` B free, `CRC32=0x80A1E143`, zero warnings) and flashed via page-0-last `tools/flash_front.py` (`10.69 s`).
- **Tooling & Live HIL Verification (`tools/cal_voltage_dmm.py`, `tools/test_inc2_ate.py`, `tools/test_inc3_scope.py`):**
  - `N1` follow-up: extracted shared `fit_voltage_cal()` used by both `main()` and `run_self_test()`, tested linear refit from active stale `k2_old` through the production fit path (`SELF-TEST PASS!`), and verified `CAL:QUAD?` in linear `--cold-verify`.
  - Fixed Rigol MHO98 `-108` command error toast in `tools/test_inc3_scope.py` (`:MEAS:CLE ALL` → `:MEAS:CLE`).
  - Live `tools/test_inc2_ate.py` **8/8 PASS** on `0.5.4,5.08,5.08,0.2.0` (`txdrop=0 -> 5433` bytes across 12.8 s USB read-stall with `OUT2 = 4.99867..5.00174 V`, **20/20** single-line `OUTP:PROT:CLE;*OPC?;OUTP ON;SYST:ERR?` across CH1 & CH2, `N12` WDT-while-ON `-200`), plus live `N13` PWM12+slew turn-on check (`0.825 V` at `350 ms`).
- **Files Updated:**
  - `firmware/riser/main.c`, `firmware/app/usb_cdc_app.c`, `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`
  - `tools/cal_voltage_dmm.py`, `tools/test_inc2_ate.py`, `tools/test_inc3_scope.py`
  - `README.md`, `docs/stage3-bench-verification.md`, `CHANGELOG.md`

## 0.0.23 - 2026-12-13 (Audit Round 3 Sign-Off Polish: Front 0.5.3 — N1/N2/N3 fixes, N7 cold-ambient analysis, N9/N11 versioned scope figures, N10/N8/N12/N14 docs)

- **`N1` (`tools/cal_voltage_dmm.py`):** Linear calibration mode now explicitly writes `CAL:QUAD 0,0` so previously active quadratic bow coefficients are never double-applied; added `N1` regression case to `--self-test` (`VSET err=0 vs stale-k2 24`, `VACT err=1.0 vs stale-k2 24.0`, `SELF-TEST PASS!`).
- **`N2` (`firmware/app/nvm_store.{h,c}`, `firmware/app/scpi.c`):** Added `nvm_commit_cal_ch(ch)` and scoped `CAL:DEF` to commit only `s_sel_ch`, preventing `CAL:DEF` on one channel from persisting uncommitted trial calibration on the other.
- **`N3` (`firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`):** Changed `psu_set_output()` to return `bool`; `OUTP` / `OUTP:ALL` now queue `-221,"Settings conflict"` when refused due to a latched fault. Live-verified on `Front 0.5.3` (`32,144 / 36,864` B, `4,720` B free, `CRC32=0x48EFDDE5`, zero warnings): refused `OUTP ON` while OPP latched returned `-221,"Settings conflict"`, followed by `OUTP:PROT:CLE;*OPC?;OUTP ON` → `0,"No error"` & `OUTP?=1`.
- **`N7` / `N9` / `N10` / `N11` / `N8` / `N12` / `N14` (`docs/stage3-bench-verification.md`, `docs/figures/`, `README.md`):**
  - Re-captured clean `STOP` `20 ms/div` `H2` turn-on trace on Rigol MHO98 (`Vmin = -100.0 mV`, `Vmax = 4.8317 V`, smooth monotonic rise) and committed both `docs/figures/scope_h2_pwm12_turnon.png` and `docs/figures/scope_m7_slew_5msdiv.png` under version control.
  - Documented `N7` cold-ambient NTC margin (`0 °C` `[I]`: `os16 ≈ 54,900–56,200`, `~7,800–9,100` counts below `64,000`), `N10` resident `updater 0.2.0` provenance (`98d1d69`), `N8` peak-latch sampling window, `N12` guarded test hooks, and `N14` `VOLT:SLEW` suffix.
- **Files Added / Updated:**
  - `firmware/app/nvm_store.{h,c}`, `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`
  - `tools/cal_voltage_dmm.py`, `docs/figures/scope_h2_pwm12_turnon.png`, `docs/figures/scope_m7_slew_5msdiv.png`
  - `docs/stage3-bench-verification.md`, `README.md`, `CHANGELOG.md`

## 0.0.22 - 2026-12-13 (Audit Increment 4: Final Release Front 0.5.2 + OpenRiser v5.07, D1–D18 doc reconciliation & NIT cleanup)

- **Final Production Release (`SYST:FW:VER? -> 0.5.2,5.07,5.07,0.2.0`):**
  - Bumped `FW_VERSION_STR` to `"0.5.2"` (`build/dumper/ps2342_open.bin`: `32,032 / 36,864` B, `4,832` B free, `CRC32=0x9D811A2D`, zero compiler warnings).
  - Flashed via updated page-0-last `tools/flash_front.py` (`10.61 s`, `0x02100` written last, `CRC32=0x9D811A2D`) — live-verifying `L7`.
  - Passed 7/7 live checks in `tools/test_inc2_ate.py` against Keysight `34465A` on OUT2 (`txdrop=0 -> 1169` across 12.7 s USB read-stall with `OUT2 = 4.99863..5.00178 V`).
- **Documentation Correlation Reconciliation (`D1–D18`, `L5`, `M12`, NITs):**
  - `docs/stage2-bootloader-and-riser-analysis.md`: Corrected stock riser clock to internal `12 MHz` IRC (`SYSPLLCLKSEL = 0` at `0x0560`, `D1`).
  - `docs/hardware-and-firmware-reference.md`: Reconciled riser IRC (`D2`), live LPC1752 PID `0x25001121` (`D3`), stock 10-bit PWM (`D4`), Phase R4/R5 Flash-boot & rollback via `flash_riser.py` (`D5`), and unverified riser package (`D16`).
  - `docs/phase1-static-analysis.md` & `docs/phase1b-mcu-v306-and-openfw-audit.md`: Reconciled 10-bit stock PWM (`D4`), live LPC1752 PID (`D3`), and retired RAM-boot note (`D15`).
  - `docs/ea-ps2000-firmware-background.md`: Reconciled R4/R5 Flash-boot rollback (`D5`), fixed `ate-pdu-ext6ch` paths (`D13`), and corrected `UM10524` [I] reference (`D14`).
  - `docs/scpi-middleware-vs-native-comparison.md`: Updated to `0.5.2` / `v5.07` (`OUTP:ALL`, `SYST:FW:VER?`, `MEAS:TEMP?`, `MEAS:PEAK*`, `VOLT:SLEW`, `POW:LIM`, `CAL:QUAD`, `*OPC?`/`*WAI`, `D10–D11`).
  - `docs/stage3-bench-verification.md` & `README.md`: Updated to `0.5.2,5.07,5.07,0.2.0`, clarified SCPI-style subset (`L5`), documented accepted `M12` single-sector wrap erase window, distinguished stock vs OpenRiser protections (`D6–D9`, `D12`, `D18`).
  - Removed untracked `firmware/firmware.bin` NIT from source tree.
- **Files Updated:**
  - `firmware/app/scpi.c`, `tools/test_inc1_safety.py`, `tools/test_inc2_ate.py`
  - `README.md`, `CHANGELOG.md`, `docs/stage2-bootloader-and-riser-analysis.md`, `docs/hardware-and-firmware-reference.md`, `docs/phase1-static-analysis.md`, `docs/phase1b-mcu-v306-and-openfw-audit.md`, `docs/ea-ps2000-firmware-background.md`, `docs/scpi-middleware-vs-native-comparison.md`, `docs/stage3-bench-verification.md`

## 0.0.21 - 2026-12-13 (Audit Increment 3: OpenRiser v5.07 M6/M7, Rigol MHO98 scope captures for H2/M7, L6 Shelly AC-cut proof, M8 & L7–L13 tooling)

- **`OpenRiser v5.07` (`firmware/riser/main.c`, `6,656 / 32,768` B, `26,112` B free, `CRP@0x2FC=0xFFFFFFFF`, `CRC32=0xE4D27FFF`):**
  - **M6 (True 180 Hz Pre-Median Peak Latch):** Exposed unfiltered 32× oversampled `raw16` from `adc_sample_oversampled16()` and routed calibrated `v_fast`/`i_fast` directly into the `V_min`/`I_peak` latch (`OBJ 0x23`), eliminating the `~44 ms` shift-3 IIR smearing on fast transients.
  - **M7 (Zeroed-Reference Slew Soft-Start):** Held `V_set` PWM at `0` while OFF whenever `v_slew_cps > 0` and added a 3-pass (`~16.5 ms`) `PIO0_17` enable holdoff on `OFF->ON` so the analog RC reference starts completely discharged.
- **Rigol MHO98 Oscilloscope Verification (`<scope-ip>:5555` on OUT1, `tools/test_inc3_scope.py`):**
  - **H2:** Captured `PWM 13->12` while OFF followed by `OUTP ON @ 5.0 V` (`20 ms/div`, `Vmin = -46.1 mV`, `Vmax = 4.7914 V`; `50 ms/div`, `Vmax = 5.2133 V`, zero spike, zero dropout; `backups/scope_h2_pwm12_turnon.png`).
  - **M7:** Captured `VOLT 10.0; VOLT:SLEW 5.0; OUTP ON` at `5 ms/div` (`10 MSa/s`, `1 Mpts`, `backups/scope_m7_slew_5msdiv.png`): ruler-linear `5 V/s` ramp from `0.225 V` residual (`Vmin = 164.8 mV`, `Vmax = 692.7 mV` across the 35 ms post-trigger window; settled `10.000 V`) with zero pre-charged step.
  - **M6:** Verified `80 ms` setpoint dip (`10 -> 3 -> 10 V`) captured by pre-median `MEAS:PEAK?` (`V_min = 8.530 V`).
- **`L6` Timed Shelly AC-Cut Verification (from `SYST:FWUP:ENTER A55A1234` → `0xB000` Updater `0.2.0`):**
  - `0.3 s` AC cut: PSU bulk caps rode through (`COM10` updater stayed active).
  - `1.0 s` AC cut: `GPREG` lost → cold-booted cleanly into `COM17` (`0.5.2-rc2` app).
  - `4.0 s` AC cut: `GPREG` lost → cold-booted cleanly into `COM17` (`0.5.2-rc2` app).
  - Confirms `LPC_RTC->GPREG` is not coin-cell battery-backed on PS 2342-06B; resident `updater 0.2.0` kept untouched (no manual `PS2000T` re-install needed).
- **Tooling & Legacy Cleanup (`M8`, `L7`, `L8`, `L9`, `L10`, `L11`, `L13`):**
  - `tools/cal_voltage_dmm.py`: Removed destructive pre-measurement `CAL:DEF` (`M8`, measures using active `VSET` + `quad_bow_c`, saves only on success), scoped `--zero-current` to `--channel` with `USER` guard (`--force-zero-current` override), added `[0, 1]` column scaling & production `fit_vact_quad()` self-test (`L11`, `max_err = 1.00 raw`), replaced safety `assert` with explicit `raise` (`L8`).
  - `tools/cal_current_dmm.py`: Replaced OFF-current and fuse-cap `assert` checks with explicit `raise` (`L8`).
  - `tools/flash_riser.py` & `tools/flash_front.py`: Write vector table page 0 **last** (`L7`); aligned `flash_riser.py` MSP bound to `0x10001FE0`.
  - `tools/psu_scpi_driver.py`: Narrowed DMM spot-check catch to `(OSError, TimeoutError)` and removed unimplemented TCP bridge docstring (`L9`, `D17`).
  - `tools/test_riser_r3.py`: Accept `fw >= 504` (`L10`, `D18`).
  - `firmware/riser/CMakeLists.txt` & `firmware/app/riser_link.c`: Retired obsolete RAM-boot target and `#ifndef RISER_FLASH_BOOT` branch (`L13`).
- **Files Added / Updated:**
  - `firmware/riser/main.c`, `firmware/riser/CMakeLists.txt`, `firmware/app/riser_link.c`
  - `tools/cal_voltage_dmm.py`, `tools/cal_current_dmm.py`, `tools/flash_riser.py`, `tools/flash_front.py`, `tools/psu_scpi_driver.py`, `tools/test_riser_r3.py`, `tools/test_inc3_scope.py`, `CHANGELOG.md`

## 0.0.20 - 2026-12-13 (Audit Increment 2: Front 0.5.2-rc2 — H3/A1 non-blocking USB TX, M3/A3 tracking, A2 remote, M4 shadow cal, M5/M9/L4 parsers, M10 OPC, L3 FLASHCFG, A4 debounce)

- **Non-Blocking USB CDC TX & Line Overrun Guard (`firmware/app/usb_cdc_app.c`, `firmware/dumper/usb_cdc.h`, `firmware/app/main.c`):**
  - **H3 / A1:** Replaced `500 ms` busy-wait `usb_send_chunk()` with an interrupt-driven `1024 B` TX ring buffer (`usb_tx_kick_locked()` drained from `bulk_in_hdlr()`; drops & counts `txdrop=` on full, never calls `WriteEP` while `s_tx_busy`, verifies `cdc_param.mem_size >= 64`). Main loop never stalls on USB read freezes.
  - **M9:** Added line-buffer overflow latch in `usb_cdc_poll_line()` returning `-2`; discards over-long (`>= 200 B`) lines cleanly without executing truncated fragments and queues `-363,"Input buffer overrun"`.
- **Tracking Contract, Remote Rule & Shadow Calibration (`firmware/app/{nvm_store.{h,c},riser_link.{h,c},scpi.c}`, `docs/stage3-bench-verification.md`):**
  - **M3 / A3:** Documented Tracking Contract (§4.1) before coding. `OUTP:TRAC ON` / `TRACKING` key always forces both outputs OFF and mirrors CH1 `v_set`, `i_set`, `ovp`, `ocp`, `v_slew_cps`, and `p_soft_raw` to CH2; any alarm or fault trip on either channel immediately clears `out_req` on both channels.
  - **A2:** Applied consistent `g_remote = true` across all remote state-mutating SCPI commands (`*RCL`, `OUTP:PROT:CLE`, `VOLT:SLEW`, `POW:LIM`, `CAL:COEF`, `CAL:QUAD`, `CAL:DEF`), leaving read-only queries untouched.
  - **M4:** Separated working RAM calibration (`g_cal_work`) from committed NVM calibration (`g_nvm`); `*SAV` / `SYST:NVM:SAVE` / long-press `PRESET` persist only committed calibration, while `CAL:SAVE` / `CAL:DEF` promote working cal.
- **Parsers, Error Queue, Real `*OPC?`/`*WAI`, `FLASHCFG` & Debounce (`firmware/app/{scpi.c,keypad.{h,c},riser_link.c}`, `firmware/dumper/sysinit.c`):**
  - **M5 / L4:** Rewrote `parse_i32_dec()` and `parse_milli()` in `int64_t` with overflow rejection (`-222`), command-matched unit suffix validation (`V`/`A`/`W`), half-up 4th-decimal rounding, full 8-entry error queue with `-350,"Queue overflow"`, and table-driven `SYST:ERR?`.
  - **M10 / R3:** Added timeout-bounded `riser_wait_opc(400 ms)` (pumps `wdt_feed()`, `keypad_poll_ms()`, `riser_link_poll()`) backing `*OPC?`, `*OPC`, and `*WAI`; blocked `RCTRL_OUT_ON` in `0x16` while `ovp_dirty || ocp_dirty`.
  - **L3 / A4:** Swapped `firmware/dumper/sysinit.c:22-23` so `Chip_SYSCTL_SetFLASHAccess(FLASHTIM_100MHZ_CPU)` executes before `Chip_SetupXtalClocking()` (`48 -> 96 MHz`); replaced fixed 1-tick key debounce with elapsed-ms `keypad_poll_ms(dt_ms)`.
- **Build & Live Bench Verification (`Front 0.5.2-rc2`, `32,040 / 36,864` B, `4,824` B free, `CRC32=0xEC07D894`, zero compiler warnings):**
  - Passed 7/7 checks in `tools/test_inc2_ate.py` with Keysight `34465A` on OUT2: `12.6 s` USB read-stall (`OUT2 = 5.00157 V`, `DMM_min = 4.99847 V`, zero WWDT reset), tracking safe-OFF/mirroring/coupled CH1→CH2 OTP shutdown, `A2` remote rule, `-222` overflow & unit validation, `-363` >199 B line overrun, 8-entry `-350` queue, `109.0 ms` real `*OPC?`, and `M4` uncommitted cal isolation across `*SAV` + `SYST:REBOOT`.
- **Files Added / Updated:**
  - `firmware/app/usb_cdc_app.c`, `firmware/dumper/usb_cdc.h`, `firmware/dumper/sysinit.c`
  - `firmware/app/nvm_store.{h,c}`, `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`, `firmware/app/keypad.{h,c}`, `firmware/app/main.c`
  - `docs/stage3-bench-verification.md`, `tools/test_inc2_ate.py`, `CHANGELOG.md`

## 0.0.19 - 2026-12-13 (Audit Increment 1: OpenRiser v5.06 + Front 0.5.2-rc1 — H1/H2/M1/M2/M11/L1/L2/L12/L14/A5)

- **`OpenRiser v5.06` (`firmware/riser/main.c`, `6,656 / 32,768` B, `26,112` B free, `CRP@0x2FC=0xFFFFFFFF`, `CRC32=0x7EBE836E`):**
  - **H1 / M1 / R1 / R2 (Boot-Sync & Comm-Loss Interlock):** Added `0x16` `RCTRL_OPEN_FRONT` (`0x80`) capability bit and `0x17` byte 6 status flags (`REXTRA_SYNC_REQ`, `REXTRA_WDT_BOOT`, `REXTRA_COMM_LOST`, `REXTRA_FAULT_INJ`, `REXTRA_NTC_FAULT`; verified unused by stock `V3.02` at `0x8348..0x8386`). Refuses `out_req` after any reset until OpenFront completes full re-sync (`OBJ 0x22 = 1` acks sync while keeping `wdt=1` readable; `OBJ 0x22 = 0` clears both). Latches comm loss only after `s_comm_seen == true` (`R2`); falls back cleanly on legacy stock front (`ctrl bit 7 == 0`, `R1`) without silent deadlock.
  - **H2 / R4 (Safe PWM Reconfiguration):** Separated `s_pwm_req` (ISR) from `s_pwm_bits` (main loop), rejected `OBJ 0x1A` with echo `0xFFFF` whenever `RSTAT_OUT_ON`, and preloaded calibrated MRs before `Chip_TIMER_Enable()`.
  - **M2 / L1 / L2 / L12 / L14 / A5 Hardening:** Restricted `OBJ 0x21` OTP injection to hot values (`1..13055`), forced max cooling PWM (`45056`) during OTP injection or NTC fault, added `10 s` fault-injection auto-expiry and guarded WDT test trigger (`flag=4`), added `AD7` NTC open/short plausibility window (`512..64000`), replaced CTI-only RX resync with `2 ms` SysTick inter-byte timeout, clamped `pmax <= 4762`, restricted RAM cal writes to indices `0, 1, 4, 5`, and published all five `s_adc_os16[]` channels coherently under `__disable_irq()`.
- **`Front 0.5.2-rc1` (`firmware/app/{riser_link.{h,c},scpi.{h,c},main.c}`, `30,688 / 36,864` B, `6,176` B free, `CRC32=0xF7B99508`):**
  - **H1 / M1 / M11:** Added unified `riser_sync_channel()` with echo validation in `riser_set_*`, boot-id retry when `riser_fw == 0`, automatic mid-run reset detection (`out_req = false`, `-310,"System error"`, `"rIS rSt "` LCD banner, full OVP/OCP/USER cal/QUAD/slew/p_soft re-sync), and latched `"COmm Err"` handling cleared on `OUTP:PROT:CLE` / front `ON/OFF`.
  - **H2 / M2:** Gated `DIAG:RISER:PWM` behind `CAL:SEC` + both outputs OFF; added `5 min` `CAL:SEC` inactivity auto-relock, hot-only OTP guard (`-222`), `"InJ tESt"` LCD banner, `ext=0x..` in `DIAG:RISER?`, and guarded bench test hooks (`DIAG:RISER:FAULT WDT`, `DIAG:LINK:DROP <ms>`).
- **Live Bench Verification (`tools/test_inc1_safety.py` — 100% PASS):**
  - Verified `SYST:FW:VER? -> 0.5.2-rc1,5.06,5.06,0.2.0`, forced `250 ms` WWDT reset while CH1 ON (`OUTP=0`, `-310`, `wdt=1`, `"rIS rSt "`, physical `OVP=4.0 V` trip survival, full `USER`/`QUAD`/`SLEW`/`POW:LIM` re-sync), `DIAG:RISER:PWM` lock/ON rejection & OFF switch, `2.0 s` UART drop latch (`"COmm Err"`, `ext=0x04`) & `OUTP:PROT:CLE` recovery, cold OTP rejection (`-222`) + hot OTP max fan (`45056`) + `"InJ tESt"` + `10 s` auto-expiry, and Shelly `4.0 s` cold AC power-cycle (`ext=0x00`, immediate `OUTP ON`).
- **Files Added / Updated:**
  - `firmware/riser/main.c`, `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.{h,c}`, `firmware/app/main.c`
  - `tools/test_inc1_safety.py`, `CHANGELOG.md`

## 0.0.18 - 2026-12-13 (Production release: Front 0.5.1 + OpenRiser v5.05, Option A zero suppression, NVM boot restore, SYST:FW:VER?, 180 Hz peak latch & Flash-boot CH1 cal)

- **`OpenRiser v5.05` (`firmware/riser/main.c`, `5,888 / 32,768` B, `26,880` B free, `CRP@0x2FC=0xFFFFFFFF`, `CRC32=0x21D5CC1B`):**
  - **T2.7 (`OBJ 0x22`):** Captured prior `LPC_WWDT` timeout flag (`WWDT_WDMOD_WDTOF` | `SYSRSTSTAT` bit 2) at boot before arming WWDT (`wdt=0|1` in `DIAG:RISER?`, clearable via `SET 0x22 = 0`).
  - **T2.8 (`OBJ 0x23`):** Added `180 Hz` (`5.5 ms`) race-free `V_min` / `I_peak` latch (arms fresh on `OFF->ON`, remains latched after `OFF`/fault trip, non-destructive `GET 0x23`, explicit clear via `SET 0x23 = 0` guarded against mid-pass ISR races).
- **`Front 0.5.1` (`firmware/app/{nvm_store.h,riser_link.{h,c},scpi.c,main.c}`, `29,492 / 36,864` B, `7,372` B free, `CRC32=0x0D1BCBA2`):**
  - **T1.1 (Option A Plain):** Added shared `psu_meas_v_raw()` applying identical `< 20 mV` OFF-only zero suppression to CH1 & CH2 across LCD, `MEAS:VOLT?`, `MEAS:POW?`, `MEAS:ALL?`, `MEAS:BOTH?`, and `MEAS:STAT:BOTH?`, while leaving `CAL:RAW?` and `>= 20 mV` real discharge/back-feed voltages un-suppressed.
  - **T1.2 / T1.5 / T1.6 (Stock-Compatible Sector 15 Persistence):** Carved `v_slew_cps[2]` and `p_soft_raw[2]` out of zero-filled `nvm_record_t.pad[]` (100% backward-compatible `sizeof == 256`), auto-restored saved settings at boot inside `riser_link_init()` (always outputs OFF; fixes stale riser-EEPROM `1.300 A` OCP on cold boot), and added front-panel long-press `PRESET >= 1.5 s` save (`psu_nvm_save_settings()`, `"SAUEd   "` LCD banner, restores pre-hold `PRESET` state, guarded against power-on held-key triggers).
  - **T1.3 & Multi-MCU Version Query:** Added `SYST:FW:VER?` (`0.5.1,5.05,5.05,0.2.0` covering Front, CH1, CH2, and `0xB000` updater), `OUTP:ALL` / `OUTP:ALL?`, `MEAS:TEMP?`, `MEAS:VOLT:MIN?`, `MEAS:CURR:PEAK?`, `MEAS:PEAK?`, and `MEAS:PEAK:CLE`.
  - **T1.4 (HMI Polish):** Updated boot splash to `"OPEn 0-5"` / `"rEAdY   "` and added `"OPP trIP"` LCD text when `RSTAT_OPP` is latched.
- **Flash-Boot CH1 Quadratic Calibration & Full Release Verification (`tools/test_release_051.py`, `tools/hil_test.py`):**
  - Re-calibrated Flash-booted CH1 on Keysight `34465A`: `VSET=36153,+445,k2=+19`, `VACT=59738,-183,k2=-29` (`Max |Set Err| = 6.01 mV`, `2–42 V <= 2.13 mV`, `Max |Meas Err| = 8.03 mV`, cold-boot `10 V = 9.999850 V`).
  - Flashed all 3 MCUs in one `0xB000` `v0.2.0` session (`25 s` total) and passed 100% of `tools/test_release_051.py` (including Shelly cold-boot NVM restore) and legacy `tools/hil_test.py --allow-hv` (`Max |Set Err| = 4.04 mV`, live `5.0 V` OVP trip/clear).
- **Files Added / Updated:**
  - `firmware/riser/main.c`, `firmware/app/nvm_store.h`, `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`, `firmware/app/main.c`
  - `tools/test_release_051.py`, `README.md`, `docs/stage3-bench-verification.md`

## 0.0.17 - 2026-12-13 (Phases R4–R5: permanent LPC1315 Flash persistence, combined 0xB000 updater v0.2.0 & slim front 0.5.0)

- **Flash-Linked `OpenRiser v5.04` (`firmware/riser/lpc1315_flash.ld`, `startup_riser.c`, `CMakeLists.txt`, `tools/patch_lpc1315_flash.py`):**
  - Added Flash target `riser_open_flash.bin` (`5,376 / 32,768` B, `21` pages / `2` of `8` sectors, `27,392` B free, `CRC32=0xC9625BE3`) with valid ARM vector checksum (`0x001C = 0xEFFFD076`) and link-time + post-build enforced **`NO CRP` (`0x02FC = 0xFFFFFFFF`)**.
  - Added `.data` Flash→SRAM copy and `SYSAHBCLKCTRL` bit-12 clock guard before `LPC_USART->LSR` polling in `firmware/riser/startup_riser.c` for clean cold Flash boot.
- **Combined Front + Riser Resident Mini-Updater `v0.2.0` (`firmware/updater/main.c`, `tools/flash_riser.py`):**
  - Extended `0xB000..0xDFFF` resident updater to **`11,968 / 12,288` B** (`320` B free, direct-register `115200` bps UART0/UART1 ISP) supporting selective CH1/CH2 Flash erase/write/CRC-32 verify (`RISER:ENTER`, `RISER:ERASE`, `RISER:WRITE`, `RISER:VERIFY`, `RISER:EXIT`) with Part ID (`0x3A010523`), vector checksum, and hard firmware `NO CRP` (`0x02FC = 0xFFFFFFFF`) gates.
  - Installed hands-free via `updater_installer.bin` (`14,468` B); passed 100% read-only ISP CRC-32 verification (`0x569B0B82`) on both untouched stock CH1 and CH2 Flash images prior to any erase.
- **Slim Flash-Boot Front App `0.5.0` (`firmware/app/riser_link.c`, `scpi.c`, `firmware/CMakeLists.txt`):**
  - Removed embedded RAM-boot riser blob and ISP loader (`-DRISER_FLASH_BOOT`), reclaiming **`6,168` B** of front Flash (`27,552 / 36,864` B, **`9,312` B free**, `CRC32=0x3A859C98`) and cutting riser cold boot to `< 360 ms`.
- **Staged Flash, Rollback Drill & Live Verification:**
  - Flashed CH2 (`3.75 s`, `CRC32=0xC9625BE3`) → cold-boot verified `fw=504 ram=0` alongside stock CH1 `fw=406 ram=0` → completed 1-command rollback drill to `backups/riser_ch2_flash_32k.bin` (`18.70 s`, `CRC32=0x569B0B82`, `fw=406 ram=0`) → flashed both CH2 and CH1 permanently to `OpenRiser v5.04` (`3.75 s` each, `CRC32=0xC9625BE3`).
  - Documented fixed `~0.15%` `VDD_MCU` shift between ROM-ISP RAM-boot and direct Flash-boot; re-calibrated Flash-booted CH2 on Keysight `34465A` (`VSET=36080,+422,k2=+19`, `VACT=59798,-160,k2=-8`, `Max |Set Err| = 7.78 mV`, `Max |Meas Err| = 16.77 mV`, cold-boot `10 V = 9.999985 V`), verified live `5 V/s` slew on DMM, CH1 OPP `500 ms` debounce + OTP hysteresis, and Shelly cold power-cycle (`fw=504 ram=0 rxerr=0`).
- **Files Added / Updated:**
  - `firmware/riser/lpc1315_flash.ld`, `firmware/riser/lpc1315_ram.ld`, `firmware/riser/startup_riser.c`, `firmware/riser/CMakeLists.txt`
  - `firmware/updater/main.c`, `firmware/app/riser_link.c`, `firmware/app/scpi.c`, `firmware/CMakeLists.txt`
  - `tools/patch_lpc1315_flash.py`, `tools/flash_riser.py`, `tools/test_riser_r3.py`, `docs/stage3-bench-verification.md`

## 0.0.16 - 2026-12-13 (Phase R3 OpenRiser v5.04 / 0.4.3-r3: slew-rate soft-start, constant-power foldback & OPP/OTP verification)

- **`OpenRiser v5.04` (`firmware/riser/main.c`, `4,784 / 7,392` B RAM image; front `0.4.3-r3` `33,720 / 36,864` B, `3,144` B free, `CRC32=0xE52DD9C3`):**
  - Added programmable voltage slew-rate soft-start (`OBJ 0x1F`, `0` = instant, `1..65535` raw counts/s) using exact `dt_ms` milli-count integration; bypassed immediately on `OUTP OFF` or any alarm trip for fail-safe shutoff.
  - Added critically damped (`shift-3` IIR, `tau ~ 44 ms`) soft constant-power foldback (`OBJ 0x20`, `0` = off, `1..4762` raw power counts; `3968` = `100 W`) with turn-on pre-seed from `v_set` and full `0..42 V` tracking without low-voltage dead-zone lockup.
  - Added guarded fault-injection test object (`OBJ 0x21`: bit 0 = synthetic OPP, bit 1 = synthetic `temp_cal`, auto-cleared on comm timeout or `*RST`) to verify `500 ms` OPP debounce, `0x3300`/`0x3A00` OTP hysteresis, and `PIO0_13` thermal PWM ramp non-destructively.
- **Front-Panel SCPI & Link (`firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`):**
  - Factored shared 4-byte `riser_set_2u16_obj()` helper and exposed `riser_get_u16_obj()` / `riser_set_fault_inj()`.
  - Added `VOLT:SLEW` / `VOLT:SLEW?`, `POW:LIM` / `POW:LIM?`, and PIN-guarded `DIAG:RISER:FAULT <OFF|OPP|OTP,<raw>>`; cleared all three in `*RST`.
- **Automated Phase R3 Verification Suite (`tools/test_riser_r3.py`, `docs/stage3-bench-verification.md`):**
  - Passed 100% live on bench: `5.0 V/s` up/down slew + instant OFF bypass on open CH2, closed-loop `0.504 W` foldback on CH1 `10 A` DCI (`DMM_I = 2.6941 A`, `p-p = 2.76 mA`, `P = 0.504 W`, restoring to `4.0001 A` / `+0.06 mA` on `POW:LIM 0`), exact `500 ms` OPP debounce & live clear gate, exact OTP `0x3300`/`0x3A00` hysteresis & `tpwm` (`26880` / `45056`), and Shelly cold power-cycle (`fw=504`, `rxerr=0`, 8/8 `USER` calibrations intact).
- **Dual-Channel Quadratic Voltage Calibration (`tools/cal_voltage_dmm.py`):**
  - Updated `tools/cal_voltage_dmm.py` to preserve existing `USER` `ISET`/`IACT` coefficients across `CAL:DEF` baseline reset and verify `CAL:QUAD` + preserved current coefficients after Shelly cold boot.
  - Calibrated both channels on Keysight `34465A` (`0.5–42 V`, persisted in Sector 15 `slot=15 seq=16 crc=0xCCD85CFE`, cold-boot verified):
    - **CH1:** `VSET=36215,+432`, `VACT=59672,-187`, `QUAD=+19,-27` → `Max |Set Err| = 4.68 mV` (`0.011% FS`, down from `19.7 mV`), `Max |Meas Err| = 9.98 mV`.
    - **CH2:** `VSET=36158,+409`, `VACT=59701,-163`, `QUAD=+19,-7` → `Max |Set Err| = 8.94 mV` (`0.021% FS`, down from `21.9 mV`), `Max |Meas Err| = 13.58 mV`.
- **Files Added / Updated:**
  - `firmware/riser/main.c`, `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`
  - `tools/test_riser_r3.py`, `tools/cal_voltage_dmm.py`, `docs/stage3-bench-verification.md`

## 0.0.15 - 2026-12-13 (Phase R2 OpenRiser v5.03: quadratic mid-scale voltage bow trim, NVM persistence & --quadratic solver)

- **`OpenRiser v5.03` (`firmware/riser/main.c`, `4,368 / 7,392` B RAM image; front image `31,784 / 36,864` B, `5,080` B free, `CRC32=0x7F9956AB`):**
  - Added optional signed symmetric quadratic mid-scale voltage bow trim (`quad_bow(x, k2)`, peaking at `x = 12800` / `21 V`, strictly `0` at `0 V` and `42 V`) to both `cal_pwm14(CAL_VOLT_SET)` (`~1.81 mV/LSB` at `21 V`) and `cal_adc_signed(CAL_VOLT_READ)` (`~1.00 mV/LSB` at `21 V`), atomically snapshotted per control pass alongside `s_cal_work`.
  - Exposed via `OBJ 0x1E` (`GET` 4 B `[k2_vset, k2_vact]`, `SET` 4 B bounded `[-500..+500]`; cleared to `0,0` by `OBJ 0x1C` factory reset).
- **Front-Panel NVM & SCPI Integration (`firmware/app/nvm_store.h`, `riser_link.{h,c}`, `scpi.c`):**
  - Carved `int16_t cal_k2[2][2]` (`8` B) out of zero-filled `nvm_record_t.pad[]` (retaining `sizeof == 256` and 100% binary compatibility with existing Sector 15 slots; legacy slots naturally read `k2 = 0`).
  - Added PIN-guarded `CAL:QUAD <k2_vset>,<k2_vact>` / `CAL:QUAD?`, boot-time push inside `riser_apply_nvm_cal()`, and zeroing in `CAL:DEF`.
- **Quadratic Calibration Solver (`tools/cal_voltage_dmm.py`):**
  - Added `--quadratic` (7-point 3×3 OLS solver with partial pivoting + 1-pass `VACT` refinement) and offline `--self-test` (recovers synthetic `(gain, offset, k2)` within `<= 1` LSB).
- **Live Bench Verification:**
  - Verified `fw=503` on both CH1 & CH2 with all 8/8 legacy `USER` calibrations intact and `CAL:QUAD? -> 0,0`.
  - Verified PIN lock (`-200`) and bounds (`-222`), live CH2 midpoint vs. endpoint physics (`21 V`: `k2_vact=+100 -> +104.0 mV`, `k2_vset=+100 -> +182.0 mV`; `42 V`: `+3.0 mV / +0.0 mV`), and Shelly cold-boot NVM persistence (`12,-8` persisted and restored to `0,0`).
- **Files Updated:**
  - `firmware/riser/main.c`, `firmware/app/nvm_store.h`, `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`, `tools/cal_voltage_dmm.py`

## 0.0.14 - 2026-12-13 (Phase R1 OpenRiser v5.02: 250 ms WWDT, atomic ISR handoff, GPIO EMI hardening & AD0/AD6 telemetry)

- **`OpenRiser v5.02` (`firmware/riser/main.c`, `4,152 / 7,392` B RAM image; front image `30,900 / 36,864` B, `5,964` B free, `CRC32=0xAFC73B0D`):**
  - Armed the `LPC1315` hardware windowed watchdog (`LPC_WWDT`, `12 MHz IRC / 4 = 3 MHz`, `TC = 750,000` = `250 ms` reset timeout) fed once per `~5.5 ms` control pass, ensuring fail-safe reset (`PIO0_17` HIGH / output OFF) on any firmware lockup.
  - Added atomic `UART_IRQHandler` ↔ main-loop handoff: IRQ-guarded snapshot of `s_cal` (`s_cal_work`), control inputs (`s_v_set`, `s_i_set`, `s_ovp`, `s_ocp`, `s_out_req`, `s_ack_req`, `s_comm_seen`, `s_last_rx_ms`), and coherent telemetry publish (`s_status`, `s_v_act`, `s_i_act`, `s_i_signed`, `s_temp_cal`, `s_therm_pwm`) to eliminate torn 32-bit/multi-field reads.
  - Added unused-GPIO EMI hardening matching stock `V4.06` (`PIN[0]=(1<<17)`, `DIR[0]=0x0032E3FC|(1<<1)`, `PIN[1]=0`, `DIR[1]=0x018887A1`) so floating inputs cannot pick up switching noise.
  - Added `OBJ 0x1D` returning raw 16-bit oversampled `AD0` (`ref`) and `AD6` (`lp`, `CT16B0_MAT0` PWM loopback) readings; wired through `firmware/app/riser_link.{h,c}` into `DIAG:RISER?` (`ref=`, `lp=`).
  - Corrected stale `64x` oversampling comment to `32x`.
- **Live Bench Verification (CH1 on `34465A` `10A` DCI, CH2 open circuit):**
  - Both CH1 and CH2 booted `fw=502` (`ram=1 err=0`, `rxerr=0`) with all 8/8 Sector 15 `USER` calibrations intact.
  - CH1 `10A` CC verified at `0.100 / 1.000 / 3.000 A` (`SetErr <= 1.32 mA`, `MeasErr <= 1.32 mA`) plus live `0.200 A` OCP trip (`QUES=0x020`, `DMM=0.12 mA`) and clean `OUTP:PROT:CLE`.
  - Characterized `AD0`/`AD6`: across `0..42 V` (CH2) and `0..3 A` (CH1), `AD0` stayed flat within `±34..68 ppm` (`CH1 ref=58344`, `CH2 ref=58268`, `~0.890 * VDDA`) and `AD6` stayed flat within `±20 ppm` (`CH1 lp=50291`, `CH2 lp=50323`, `~0.768 * VDDA`). During cold-boot warm-up (`0..20 s`), `AD6` remained ratiometric (`±1` count) while `AD0` rose `+0.08%` (`58296 -> 58334`) as `VDDA` warmed.
  - Passed Shelly cold power-cycle + `20 s` WWDT soak (`80×` WDT timeout, `0` resets, `rxerr=0`).
- **Files Updated:**
  - `firmware/riser/main.c`, `firmware/app/riser_link.h`, `firmware/app/riser_link.c`, `firmware/app/scpi.c`

## 0.0.13 - 2026-12-13 (0.4.2-ate OVP+OCP flush fix, SYST:NOM?, MEAS:BOTH? & SCPI migration report)

- **Firmware `0.4.2-ate` (`30,656 / 36,864` B, `6,208` B free, zero warnings, flashed & live-verified `CRC32=0x4734B95A`):**
  - Fixed OVP/OCP push ordering in `firmware/app/riser_link.c` (`else if (c->ocp_dirty)` → independent `if`) so setting both `VOLT:PROT` and `CURR:PROT` alongside `OUTP ON` guarantees both protection limits reach the riser before the `0x16` frame in the same `25 ms` poll cycle.
  - Added `SYST:NOM?` (returns `42.000,6.000,100.000` from read-only `FLASH_CAL`) and `MEAS:BOTH?` (5-field per-channel drop-in alongside 10-field `MEAS:STAT:BOTH?`) in `firmware/app/scpi.c`.
  - Verified live on `COM17` (`SYST:NOM?`, `MEAS:BOTH?`, `MEAS:STAT:BOTH?`, chained `*CLS;INST:NSEL 1;VOLT:PROT 13.000;CURR:PROT 1.100;APPL 12.000,1.000;SYST:ERR?`, and all 8/8 `USER` calibrations surviving flash upgrade).
- **Middleware vs. Native SCPI Comparison Report & Cross-Repo Migration Prompts:**
  - Authored `docs/scpi-middleware-vs-native-comparison.md` comparing every command in `eez-ea-ps2k/psu_ps2k_bridge.py` (`v1.1.0`), `eezstudio/package.json` (`v1.0.38`), and `ate-pdu-ext6ch/psu_ea.c` against native PSU firmware `0.4.2-ate` under VirtualHere USB sharing (retiring the RPi5 gateway stack).
  - Placed tailored `PROMPT_EA_NATIVE_SCPI.md` kickoff prompts in the roots of `eez-ea-ps2k`, `ate-pdu-ext6ch`, and `ate-esp-testbed`.
- **Files Added / Updated:**
  - `firmware/app/riser_link.c`, `firmware/app/scpi.c`
  - `docs/scpi-middleware-vs-native-comparison.md`, `docs/stage3-bench-verification.md`

## 0.0.12 - 2026-12-13 (0.4.1-ate fast ATE SCPI queries, physical HMI fixes & full CH1/CH2 current calibration)

- **Firmware `0.4.1-ate` (`30,528 / 36,864` B, `6,336` B free, zero warnings):**
  - Added single-round-trip ATE SCPI commands matching `ate-pdu-ext6ch` / `eez-ea-ps2k` wire format (`firmware/app/scpi.c`): `APPL`/`APPL?`, `MEAS:ALL?`, `MEAS:STAT:BOTH?`, `SETP:BOTH?`, `PROT:BOTH?`, and `DIAG:KEYS?`.
  - Fixed rotary encoder direction-reversal bug found during physical front-panel testing (`firmware/app/keypad.{h,c}`): replaced bit-2 parity decoder with a bounce-immune 16-entry Gray-code quadrature table (`k_qtab[16]`), drain loop in `EINT3_IRQHandler`, and gentler 2-click velocity acceleration (`2x`/`5x`).
  - Refined front-panel HMI (`firmware/app/main.c`): separated permanent `PRESET`-button latch from 10 s temporary knob preview, and synced `PRESET` preview across both LCDs when adjusting setpoints in Tracking mode.
- **Physical Front-Panel Qualification (`tools/test_front_panel.py`):**
  - Built structured phased HMI qualification tool coordinating physical knob/button actions with live SCPI verification and user visual confirmation.
  - Verified all 4 rotary encoders (exact `1:1` CW/CCW detents on CH1 & CH2), all 9 buttons (`PRESET`, `V-FINE`, `I-FINE`, `ON/OFF`, `TRACKING`), and `SYST:RWL` remote lockout on physical hardware.
- **Full Loaded Current Calibration, CC Mode & Hardware OCP Verification (`tools/cal_current_dmm.py`):**
  - Calibrated `ISET` and `IACT` across `0.10..5.00 A` on both CH1 and CH2 using Keysight `34465A` `10A` DCI (`2.0 V` compliance), verified across `20 mA..5.000 A` in live CC mode, tested live `0.200 A` hardware OCP trip & alarm clear, and verified persistence across Shelly cold power-cycles:
    - **CH1:** `ISET 36446,+443 -> 36762,+427` (`Max |Set Err| = 2.34 mA` / `0.039%` FS), `IACT 60205,-897 -> 59644,-855` (`Max |Meas Err| = 3.34 mA` / `0.056%` FS); OCP tripped cleanly (`0.11 mA`).
    - **CH2:** `ISET 33551,+514 -> 33815,+482` (`Max |Set Err| = 2.85 mA` / `0.047%` FS), `IACT 65357,-1089 -> 64802,-1016` (`Max |Meas Err| = 3.03 mA` / `0.050%` FS; `20 mA` zero-clamping eliminated); OCP tripped cleanly (`0.92 mA`).
    - All **8/8** calibration slots (`CH1` & `CH2` `VSET`/`ISET`/`VACT`/`IACT`) persisted in Sector 15 NVM (`slot=9 seq=10 crc=0xBCD6763F`).
- **RPi5 SCPI Drop-In Driver (`tools/psu_scpi_driver.py`):**
  - Added `EaPs2k`-compatible native SCPI adapter for `eez-ea-ps2k/psu_ps2k_bridge.py` (`ate-pdu-ext6ch` LAN cutover) and live-verified all methods against `0.4.1-ate` + Keysight `34465A`.
- **Files Added / Updated:**
  - `firmware/app/keypad.{h,c}`, `firmware/app/main.c`, `firmware/app/scpi.c`
  - `tools/test_front_panel.py`, `tools/cal_current_dmm.py`, `tools/psu_scpi_driver.py`
  - `docs/stage3-bench-verification.md`

## 0.0.11 - 2026-12-12 (Stage 3.4 guarded user calibration, automated Keysight 34465A calibration & full HIL verification)

- **Guarded Per-Channel Calibration Engine (`0.4.0-s3.4`, `29,216 / 36,864` B, `7,648` B free, zero warnings):**
  - Added PIN-guarded SCPI calibration subsystem (`firmware/app/scpi.c`): `CAL:SEC:STAT` (default locked, PIN `2342`, auto-relocked on `*RST`), `CAL:RAW?`, `CAL:COEF? <VSET|ISET|VACT|IACT>`, `CAL:COEF`, `CAL:SAVE` (wear-leveled Sector 15 NVM), and `CAL:DEF` (instant rollback to untouched factory riser EEPROM via `OBJ 0x1C`).
  - Added boot-time user calibration overlay in `firmware/app/riser_link.{h,c}` (`riser_apply_nvm_cal()`, `riser_reset_factory_cal()`) so Sector 15 user calibrations automatically apply to RAM-booted risers on every cold boot without ever writing riser EEPROM or front `FLASH_CAL`.
  - Refined `firmware/riser/main.c` default PWM to `13-bit` (`8.79 kHz`, `5.9 mV` LSB — monotonic `10 mV` steps, lowest `30 V` noise `2.70 mV`, minimal mid-duty bow) and tightened ADC IIR from `shift-4` to `shift-3` (`tau ~ 44 ms`) for 2× faster step settling.
- **Automated Keysight `34465A` Calibration & Verification (`tools/cal_voltage_dmm.py`, `docs/stage3-bench-verification.md`):**
  - Executed automated 5-point OLS voltage calibration (`2..40 V`) on both CH1 and CH2 + zero-load `IACT` offset trim on both channels, verified across 10-point `0.5..42 V` sweeps and Shelly cold power-cycles:
    - CH1 `VSET` (`36044,+461` -> `36187,+439`), `VACT` (`60017,-216` -> `59723,-197`): `Max |Set Err|` reduced from `55.47 mV` stock (`100.62 mV` uncal) to **`19.66 mV` (`0.047%` FS)**; `Max |Meas Err|` reduced from `87.47 mV` stock (`157.62 mV` uncal) to **`15.64 mV` (`0.037%` FS)** (`5.000 V` -> `5.0011 V` DMM / `4.999 V` PSU).
    - CH2 `VSET` (`35871,+442` -> `36135,+417`), `VACT` (`60245,-179` -> `59749,-166`): `Max |Set Err|` reduced from **`221.31 mV`** to **`21.85 mV` (`0.052%` FS, 10× better)**; `Max |Meas Err|` reduced from **`324.31 mV`** to **`10.40 mV` (`0.025%` FS, 31× better)** (`42.000 V` -> `42.0172 V` DMM / `42.016 V` PSU; cold-boot `10.000 V` -> `9.9983 V` DMM / `10.001 V` PSU).
    - CH1 `IACT` (`-897 -> -858`) and CH2 `IACT` (`-1089 -> -1021`) zero-load readbacks trimmed from `-8.9 mA` / `-16.4 mA` to **`+0.00 mA`**, eliminating CH2's low-current zero-clamping dead-zone.
    - Verified cold-boot persistence across Shelly AC power-cycle and passed **6/6** checks in the final `tools/hil_test.py --allow-hv --cold-nvm` regression run (`Max |Meas Err| = 13.84 mV`, live `5.0 V` OVP trip/recovery, Sector 15 `*SAV`/`*RCL` preserving user cal).
- **Files Added / Updated:**
  - `firmware/app/riser_link.{h,c}`, `firmware/app/scpi.c`, `firmware/app/main.c`, `firmware/riser/main.c`
  - `tools/cal_voltage_dmm.py`, `docs/stage3-bench-verification.md`

## 0.0.10 - 2026-12-12 (Stage 3.3 custom RAM-booted LPC1315 OpenRiser v5.01 & live PWM/ADC benchmark)

- **Custom RAM-Bootable `LPC1315` Riser Firmware (`firmware/riser/` -> `riser_open.bin`, `4,004 / 7,392` B):**
  - Linked at `0x10000300..0x10001FE0` (respecting NXP ROM ISP scratch RAM and IAP top 32 B), running 72 MHz from internal 12 MHz IRC (matching stock `V4.06` `0x0538` `SYSPLLCLKSEL=0`), waiting on `UART_LSR_TEMT` in `ResetISR_C` so ROM ISP's `G` reply `"0\r\n"` completes cleanly at 115,200 bps before PLL/UART reconfiguration.
  - Preserves all 8 verified stock `V4.06` power-stage safety mechanisms: OVP including output-OFF back-feed, OCP, 500 ms OPP, hysteresis OTP (`< 0x3300` trip / `> 0x3A00` clear), `PIO0_13` piecewise-linear thermal PWM ramp (`0x1C50`), `PIO0_8` aux PWM (`OBJ 0F`), `V_set==0` hardware disable (`PIO0_17`), alarm-clear live gate, `1.5 s` comms watchdog, and read-only EEPROM loading (zero EEPROM writes).
  - Upgraded ADC to `1.0 MHz` with 100-cycle MUX settling, `32×` oversampling (`16-bit` effective `0..65,520`), 3-sample median, and shift-4 IIR; upgraded PWM to native `14-bit` (`4.39 kHz`, `2.95 mV` LSB, live-selectable `10`/`12`/`13`/`14`-bit via `OBJ 0x1A`).
  - Added extended telemetry & RAM calibration objects (`OBJ 0x0C..0x13` 8-byte RAM cal write with sanity bounds, `0x18` raw `os16` V/I ADC, `0x19` signed unclamped `I_act`, `0x1A` PWM bits, `0x1B` thermal `temp_cal`/`therm_pwm`, `0x1C` reset to factory EEPROM cal; `OBJ 0x01 = 501`).
- **Front-Panel UART ISP RAM-Boot Loader (`firmware/app/riser_isp_boot.{h,c}`, `riser_blob.S`):**
  - Embeds `riser_open.bin` inside `ps2342_open.bin` (`27,548 / 36,864` B, `9,316` B free, zero warnings), RAM-boots both risers simultaneously via NXP UART ISP (`?`/`Synchronized`/`U 23130`/`W`/`G T`) with WDT feeding and strict 500 ms timeouts, and automatically falls back to stock Flash boot on any error.
  - Added `DIAG:RISER?` and `DIAG:RISER:PWM <10|12|13|14>` SCPI commands in `firmware/app/scpi.c` (`0.3.0-s3.3`).
- **Live Bench & Keysight `34465A` Verification:**
  - Verified both CH1 and CH2 RAM-boot `fw=501` (`ram=1`, `err=0`, `0` RX errors), live `PIO0_13` thermal PWM (`CH1 temp=21967 tpwm=7266`, `CH2 temp=22294 tpwm=6612`), and live unclamped current zero offsets (`CH1 isgn=-39` = `-9.1 mA`, `CH2 isgn=-71` = `-16.6 mA`, directly confirming the Stage 2 root cause of stock CH2 low-current zero-clamping).
  - Benchmarked `10/12/13/14-bit` PWM on Keysight `34465A`: stock `10-bit` exhibits `46.7 mV` staircase jumps (`std = 2.12 mV @ 10 V, 3.94 mV @ 30 V`), while `14-bit` (`4.39 kHz`) achieves strictly monotonic `10 mV` steps (`2.95 mV` LSB) with lower noise (`std = 1.39 mV @ 10 V, 2.91 mV @ 30 V`).
  - Passed full closed-loop HIL suite (`tools/hil_test.py --allow-hv --cold-nvm`) including `0..42 V` sweep, live `5.0 V` hardware OVP trip/recovery, and Shelly cold power-cycle survival.
- **Files Added / Updated:**
  - `firmware/riser/CMakeLists.txt`, `lpc1315_ram.ld`, `startup_riser.c`, `main.c`
  - `firmware/app/riser_blob.S`, `riser_isp_boot.{h,c}`, `riser_link.{h,c}`, `scpi.c`, `main.c`, `firmware/CMakeLists.txt`

## 0.0.9 - 2026-12-12 (Stage 3.2 native SCPI-99 engine, Sector 15 NVM & closed-loop Keysight 34465A HIL)

- **Native SCPI-99 / IEEE 488.2 Engine (`firmware/app/scpi.{h,c}`):**
  - Implemented case-insensitive, semicolon-chainable SCPI parser directly over USB CDC (`21,312 / 36,864` B, `15,552` B free, zero compiler warnings): `*IDN?`, `*RST`, `*CLS`, `*ESR?`, `*STB?`, `*OPC`/`*OPC?`, `*SAV`/`*RCL`, `SYST:ERR?` (8-deep queue), `SYST:VERS?`, `SYST:REM`/`LOC`/`RWL`, `SYST:NVM:SAVE`/`INFO?`, `SYST:FWUP:ENTER`, `SYST:REBOOT`, `INST:NSEL`/`SEL`, `OUTP`, `OUTP:TRAC`, `OUTP:PROT:CLE`, `VOLT`, `CURR`, `VOLT:PROT`, `CURR:PROT`, `MEAS:VOLT?`/`CURR?`/`POW?`, `STAT:QUES:COND?`, `DIAG:STATE?`, `DIAG:LCD?`.
- **Wear-Leveled Sector 15 NVM (`firmware/app/nvm_store.{h,c}`):**
  - Implemented 16-slot × 256 B CRC-32 wear-leveled storage in blank Sector 15 (`0xF000..0xFFFF`) for user settings and Stage 3.4 per-channel calibration overlays while keeping `FLASH_CAL` (`0xE000`) strictly read-only.
- **Automated Closed-Loop Bench HIL Suite (`tools/hil_test.py`) — 6/6 Checks Passed Live:**
  - Verified IEEE 488.2, 6 negative SCPI checks (`-100`/`-222`), channel select, semicolon chaining, and Tracking.
  - Captured 6.5-digit Keysight `34465A` (`<dmm-ip>:5025`) baseline on CH1 with stock `V4.06` riser (`0..42 V`): `Max |Set Err| = 55.47 mV` (`+55.5 mV` at `1 V` to `-32.0 mV` at `42 V`), `Max |Meas Err| = 87.47 mV` (`-87.5 mV` at `1 V` to `+71.0 mV` at `42 V`), and confirmed exact half-up LCD rounding.
  - Verified live `5.0 V` hardware OVP trip (`STAT:QUES:COND? = 0x010`, output cut off) and clean alarm clear.
  - Verified Sector 15 NVM `*SAV 0` (`slot=0 seq=1 crc=0xA80D2083`) persistence across a full Shelly cold power-cycle (`<shelly-ip>` `switch:3`) and `*RCL 0`.
- **Files Added / Updated:**
  - `firmware/app/nvm_store.{h,c}`, `firmware/app/scpi.{h,c}`, `firmware/app/main.c`, `firmware/CMakeLists.txt`
  - `tools/hil_test.py`

## 0.0.8 - 2026-12-12 (Stage 3.1 bare-metal front-panel core & stock V4.06 riser bridge)

- **Stage 3.1 Bare-Metal Front-Panel Firmware (`firmware/app/` -> `ps2342_open.bin`):**
  - Built standalone bare-metal `LPC1752` application (`15,268 / 36,864` B, `21,596` B free, `data=84`, `bss=988`, zero compiler warnings).
  - Implemented `startup_app.c` with `PS2000T` boot slide + `4.0 s` hardware watchdog (`LPC_WWDT`) + `HardFault`/`WDTOF`/boot-fail-counter auto-recovery to the `0xB000` resident Mini-Updater via `NVIC_SystemReset()`.
  - Implemented read-only `FLASH_CAL` (`0xE000`) identity loader (`PS 2342-06B`, S/N `2818700657`, `42 V / 6 A / 100 W`) and `500 kbps` `UART0`/`UART1` stock `V4.06` riser bridge (`riser_link.{h,c}`, `20 Hz` per-channel `0x16`/`0x17` polling, OVP/OCP `0x84` updates, safe output-OFF boot).
  - Implemented full dual-HT1621 7-segment + annunciator display driver (`display.{h,c}`) with exact half-up rounding (fixing `V3.02`'s trailing-digit truncation bug) and virtual LCD snapshot (`DIAG:LCD?`).
  - Implemented `EINT3` quadrature rotary encoder driver with velocity acceleration (`1x`/`4x`/`10x`) and 25 ms debounced keypad handler (`keypad.{h,c}`).
- **Live Bench Verification (7/7 Checks Passed):**
  - Flashed hands-free via `tools/flash_front.py` (`5.59 s`, CRC-32 `0x231C70E0`) and enumerated on `COM17`.
  - Verified CH1 & CH2 stock `V4.06` risers polling continuously at `20 Hz` (`808` frames, `0` RX errors), Keysight `34465A` confirming `OUT1 = +0.25 mV` (safely OFF), `4.0 s` WDT feeding stably across `4.5 s`, hands-free `SYST:FWUP:ENTER` -> `0xB000` Updater -> `REBOOT` round-trip, and clean Shelly cold power-cycle survival.
- **Files Added / Updated:**
  - `firmware/app/app_board.h`, `startup_app.c`, `usb_desc_app.c`, `usb_cdc_app.c`, `display.{h,c}`, `keypad.{h,c}`, `riser_link.{h,c}`, `main.c`
  - `firmware/CMakeLists.txt`

## 0.0.7 - 2026-12-12 (Stage 3.0 resident 0xB000 updater, installer & bench automation tools)

- **Bench Automation Hardware Verified Live:**
  - Discovered and verified Shelly PowerStrip 4 Gen4 (`<shelly-ip>`, `switch:3`, `S4PL-00416EU`, FW `2.2.0`): tested 4 s hardware `toggle_after` power-cycle confirming `COM8` (`USB\VID_232E&PID_0018\2818700657`) drops at `t=2 s` (`0.0 W`) and re-enumerates cleanly at `t=7.5 s` (`15.0 W`) with stock `V3.02 05.12.12`.
  - Discovered and verified Keysight `34465A` 6.5-digit DMM (`<dmm-ip>:5025`, S/N `MY64017316`) connected to PSU `OUT1` (`MEAS:VOLT:DC?` `+0.24 mV` with `OUT1` OFF, `+0,"No error"`).
- **Stage 3.0 Resident Mini-Updater (`firmware/updater/` -> `0xB000..0xDFFF`, Sectors 11..13):**
  - Built self-contained bare-metal USB-CDC IAP updater linked at `0xB000` (`9,764 / 12,288` B, `2,524` B free, zero compiler warnings, `UPD1` presence magic at `0xB01C`, verified via `arm-none-eabi-objdump` and `tools/verify_bin.py --updater`).
  - Enumerates as `PS2342-06B Updater` (`Serial: UPDATER1`), displays `UPdAtEr / rEAdY` on LCDs, blinks Tracking LED at `4 Hz`, holds both risers safely in `RESET=0`, and strictly restricts IAP erase/write to Sectors `2..10` (`0x2000..0xAFFF`) with per-256-byte-page CRC-16 + readback verify and full-image IEEE CRC-32 + header validation before `REBOOT`.
  - Added shared handoff ABI (`firmware/common/updater_abi.h`) using `LPC_RTC->GPREG[0..1]` for soft-entry and `WWDT`/`HardFault` crash auto-recovery.
- **One-Time Installer (`firmware/updater_installer/` -> `updater_installer.bin`):**
  - Embeds `updater.bin` via `.incbin` (`12,264 / 36,864` B), verifies `LPC1752` Part ID (`0x25001121`), installs `updater.bin` into blank Sectors `11..13` (`0xB000..0xDFFF`), verifies byte-for-byte, and immediately jumps into `0xB000`.
- **Host Bench & Flashing Tooling (`tools/`):**
  - `tools/bench_hw.py`: zero-dependency library & CLI for Shelly PowerStrip 4 (`<shelly-ip>` `switch:3`), Keysight `34465A` (`<dmm-ip>:5025`), and EA USB CDC port/serial detection.
  - `tools/flash_front.py`: hands-free front-MCU flasher supporting both soft `REBOOT` and optional `--power-cycle` via Shelly; validated offline with `--self-test`.
- **Files Added / Updated:**
  - `firmware/common/updater_abi.h`, `firmware/ld/lpc1752_updater.ld`
  - `firmware/updater/startup_updater.c`, `usb_desc_upd.c`, `usb_cdc_upd.c`, `main.c`
  - `firmware/updater_installer/updater_blob.S`, `main.c`
  - `firmware/CMakeLists.txt`, `tools/verify_bin.py`, `tools/bench_hw.py`, `tools/flash_front.py`

## 0.0.6 - 2026-12-12 (Stage 1 live hardware capture & Stage 2 full bootloader + riser analysis)

- **Stage 1 Live Hardware Capture & Rollback Verification:**
  - Booted `build/dumper/dumper.bin` on `EA-PS 2342-06B` (`COM9`, `14 s` capture) and archived all remaining Flash regions of all three MCUs into gitignored `backups/` with per-line CRC-16 and SHA-256 verification (`backups/stage1_manifest.txt`).
  - Confirmed front MCU `LPC1752` (`PID=0x25001121`, `64 KB` Flash, `NO CRP` `0xF10A0B03`, Boot ROM `4.2`), confirmed Sectors 11–13 (`0xB000..0xDFFF`, `12 KB`) and Sector 15 (`0xF000..0xFFFF`, `4 KB`) are 100% blank (`0xFF`), and archived `8 KB` bootloader + `4 KB` `FLASH_CAL` (`288` B used).
  - Confirmed both risers are `LPC1315` (`PID=0x3A010523`, Boot ROM `5.2`), **both `NO CRP` (`0x02FC = 0xFFFFFFFF`)**, and **100% byte-for-byte identical** (`32,768` B, SHA-256 `3C435AFB...4E0D01E8`), while archiving live per-channel EEPROM objects (`0x00..0x16`) for CH1 and CH2.
  - Restored stock `V3.02 05.12.12` via `PS2000T` and verified live USB enumeration (`COM8`, `2818700657`) and EA binary `OBJ 0x00`/`0x09`/`0x47` replies on CH1 & CH2.
- **Stage 2 In-Depth Disassembly & Comparison Against Initial Research (`docs/stage2-bootloader-and-riser-analysis.md`):**
  - **Front Bootloader (`0x0000..0x1FFF`, `7,776` B used):** Proved `0x13DE..0x13F2` sets `SCB->VTOR = 0x2000` and jumps directly to `0x2001` (`bx r0`) without loading MSP or `*(0x2004)`; proved `USER_START_SECTOR=2`..`USER_END_SECTOR=10` (`36 KB`) is hardcoded at `0x136E`, `0x1432`/`0x143C`, and `0x1540`; proved `P0.8==0 && P0.0==0` (`0x1418`) runs unconditionally before app boot; decoded all `288` B of `FLASH_CAL` (`0xE000..0xE11F`).
  - **Riser `V4.06 12.12.2014` (`10,980 / 32,768` B used, `21,788` B free):** Decompressed ARMCC LZ77 `.data`, mapped all 23 objects (`0x27DC`), full `LPC1315` pinout (`0x19DC`), and 4-block EEPROM layout (`0x00`, `0x01`, `0x26`, `0x6E`, 10 s wear-debounce).
  - **Key Surprises vs Phase 0–2 Research & `UnifiedEngineering`:**
    - `PIO0_13` (`CT32B1_MAT0`, marked `"unknown/unused"` and left at 0% in `UE`) is actively driven by a piecewise-linear thermal PWM curve (`0x1C50`) from NTC `AD7` — a critical thermal safety gap in `UE` that custom riser FW must preserve.
    - Stock `V4.06` runs all 4 PWMs at **10-bit (`35.16 kHz`)** while its factory `OBJ 0C`/`0D` calibration coefficients are **native 14-bit (`0..16383`)**, throwing away 4 bits of DAC precision (`<< 2` then `>> 6`).
    - Stock `V4.06` implements full OVP (including output-OFF back-fed overvoltage), OCP, 500-cycle debounced OPP (`120 W`), hysteresis OTP (`< 0x3300` / `> 0x3A00`), alarm-ack gating, `1%` CC/CV hysteresis, and `V_set==0` output-disable — most of which are missing in `UE`.
    - Mathematically proved the exact CH2 `22.4 mA -> 0.0000 A`, `-16 mA`, and `+102 mV` bench errors from `0x0A6C` (12-bit ADC) -> `0x190E` (3-sample median) -> `0x18E8` (15-bit IIR) -> `0x13A4` (`((acc * gain) >> 16) + offset`, zero-clamped at `0x13B8`) using our captured CH1/CH2 `OBJ 10`/`11` coefficients (`CH2 OBJ 11 offset = -1089`).
- **Files Added:**
  - `docs/stage2-bootloader-and-riser-analysis.md`: full Stage 2 disassembly report and comparison against initial research.

## 0.0.5 - 2026-12-12 (Stage 1 read-only diagnostic & backup dumper firmware + host tool)

- **Stage 1 Read-Only Dumper Firmware (`firmware/dumper/`):**
  - Built minimal bare-metal `LPC1752` diagnostic/backup `firmware.bin` via `CMake` + `Ninja` + `arm-none-eabi-gcc 14.2.1 -Os` (`13,336 / 36,864` bytes, `23,528` B free, `data=84`, `bss=304`, zero compiler warnings).
  - Verified `PS2000T` bootloader jump slide via disassembly (`0x2000 = 0x10003000`, `0x2004 = 0xF018F8DF` `ldr.w pc, [pc, #24]`, `0x2020 = 0x000020CD` naked `ResetISR` setting `MSP` and `SCB->VTOR` before entering C).
  - Fixed upstream `UE` `PORT1_DIR_MASK` parenthesization bug, kept HC244#2 enables (`P0.6`/`P0.7`) low, and held both risers safely in reset (`RESET=0`) when idle; never enables PSU outputs and contains zero Flash erase/write code.
  - Implemented USB CDC VCP (`VID=0x232E, PID=0x0018`, `PS2342-06B Dumper`) with short-packet termination to avoid 64-byte `usbser.sys` stalls, HT1621 LCD status banner (`dUMP  01` / `rEAdOnLy`), Tracking LED heartbeat, and line commands: `*IDN?`, `INFO?` (IAP Part ID, Boot Version, UID, `0x02FC` CRP word, blank checks on S11/S12/S13/S15, `FLASH_CAL` summary), `FLASH:READ` (CRC-16-CCITT per 16-byte line, bounded by IAP-detected Flash size), `RISER:NORM <1|2>` (500 kbps read-only `0x82` Get for objects `0x00..0x16`), `RISER:ISP <1|2>` (NXP UART ISP sync + `J`/`K`/`N`), `RISER:READ <1|2>` (documented `R` uuencode read in 256 B chunks, stopping cleanly with `ERR:CRP_ENABLED` on code `19`), and `RISER:HOLD`.
- **Host Verification & Capture Scripts (`tools/`):**
  - `tools/verify_bin.py`: post-build binary validator checking `<= 36,864` B window, MSP range, `0x2004` trampoline opcode, and valid Thumb `ResetISR`.
  - `tools/dump_all.py`: zero-dependency capture script (uses `pyserial` if installed, else built-in Win32 `ctypes` serial driver) that archives front Flash (`0x0000..0x1FFF`, `0xB000..0xDFFF`, `0xE000..0xEFFF`, `0xF000..0xFFFF`), both risers' normal-mode objects, and both risers' 32 KB Flash images (respecting CRP), checks CH1 vs CH2 byte-for-byte parity, and writes a SHA-256 manifest in `backups/` (gitignored). Verified offline with `--self-test`.
- **Files Added:**
  - `firmware/CMakeLists.txt`, `firmware/cmake/arm-none-eabi.cmake`, `firmware/ld/lpc1752_app.ld`
  - `firmware/dumper/board_pins.h`, `startup_lpc1752.c`, `sysinit.c`, `lcd_status.{h,c}`, `usb_desc.c`, `usb_cdc.{h,c}`, `riser_if.{h,c}`, `main.c`
  - `tools/verify_bin.py`, `tools/dump_all.py`

## 0.0.4 - 2026-12-12 (Complete hardware, riser, foundation & bootloader risk reference)

- **Detailed Research & Trade-Off Documentation (`docs/hardware-and-firmware-reference.md`):**
  - Documented full datasheet- and binary-verified comparison of the two MCU types (`1x LPC1752FBD80` 64 KB Flash / 16 KB SRAM / 0 B EEPROM vs `2x LPC1315FBD48` 32 KB Flash / 8 KB SRAM / 2 KB EEPROM; corrected `LPC1315` EEPROM size from 4 KB to 2 KB in `docs/phase1b-mcu-v306-and-openfw-audit.md`).
  - Verified stock `V3.02` USB Device Descriptor (`VID=0x232E, PID=0x0018` at `0x9F70`), `127` non-leaf functions, and 11-region Flash size breakdown (`34,304` B) against `UE` measured GCC 14.2.1 `-Os` sizes (`23,084` B with FreeRTOS / `~16.8 KB` bare-metal; `2,876` B riser).
  - Documented `UE` vs decompiled `V3.02` foundation comparison, FreeRTOS vs bare-metal superloop trade-offs, and Stock Flash Riser vs Custom RAM-Booted Riser functional comparison.
  - Recorded agreed direction: direct native SCPI-99 over USB CDC (dropping legacy EA binary protocol), retaining stock `0x232E:0x0018` VID/PID with modified version string, keeping factory NVM read-only initially, and starting with safest reversible Stage 3.1 proof-of-life.
  - Analyzed bootloader inspection & modification feasibility: read-only archival dump of `0x0000..0x1FFF` / `0xB000..0xFFFF` in Stage 3.1 is safe, while erasing/reflashing Sectors 0–1 carries high single-bank brick risk and is unnecessary because IAP access to Sectors 11–13 (`0xB000..0xDFFF`) safely unlocks the full 48 KB if ever needed.
- **Files Added / Updated:**
  - `docs/hardware-and-firmware-reference.md`: consolidated full-detail reference.
  - `docs/phase2-architecture-options.md`: updated Gate 2 decisions section.
  - `docs/phase1b-mcu-v306-and-openfw-audit.md`: corrected `LPC1315` EEPROM spec to `2 KB`.

## 0.0.3 - 2026-12-12 (MCU Flash audit, V3.06 search, open-firmware audit & Phase 2 architecture options)

- **MCU & Flash Capacity Verification:**
  - Confirmed front-panel MCU is NXP `LPC1752FBD80` (`64 KB` Flash, `16 KB` SRAM) from `front-mcu.jpg` silkscreen and `V3.02` vector/IAP/`FLASH_CAL` layout (`0x0000..0x1FFF` 8 KB bootloader, `0x2000..0xAFFF` 36 KB `REV_1.02` MSC window, `0xB000..0xDFFF` 12 KB unexposed Flash usable via IAP, `0xE000..0xEFFF` 4 KB `FLASH_CAL`, `0xF000..0xFFFF` 4 KB top sector).
- **Exhaustive `V3.06` Search:**
  - Audited GitHub (13 EA-PS2000B repos, `UnifiedEngineering` issues/forks — sole fork has 0 extra commits), Wayback Machine (`elektroautomatik.de` 2014/2018, `elektroautomatik.com` 2020), Tektronix/EA portals, EEVblog, Mikrocontroller.net, Elektrotanya, and Internet Archive. Confirmed no public Gen 1 blue-LCD `V3.06` binary exists (`firmware_updates.upd` is WinZip AES-256 encrypted and predates Dec 2018 `V3.06`), and `V3.06` still lacks SCPI/calibration and retains stock UX/truncation bugs.
- **Open-Firmware Source Audit & Measured Size Benchmarks:**
  - Audited all files in `reference/EA-PS2000B-open-firmware` (`4b29e41`); cross-verified EA's `PS2000T` bootloader jump-to-`0x2000` vector-table quirk against stock `V3.02` (`0x2000..0x20C3` harmless Thumb slide) and catalogued 9 upstream bugs/gaps (including `PORT1_DIR` parenthesis bug, missing `DISP_STATUS` `break`, unimplemented OVP/OCP/EEPROM, infinite ISP wait loops, and `10 KB` FreeRTOS heap).
  - Test-compiled `ps2k-riser` and `ps2k-front` with `arm-none-eabi-gcc 14.2.1 -Os`: measured `ps2k-riser.bin = 2,876 B` (`3,048 / 7,392 B` riser SRAM) and `ps2k-front.bin = 23,084 B` (`13,780 B` free inside `36 KB` `PS2000T` window; ~`20 KB` free Flash & ~`11.8 KB` free SRAM without FreeRTOS).
- **Phase 2 Architecture Report:**
  - Compared Options A1, A2 (bare-metal front + RAM-booted riser), B, and C (staged rollout); recommended Option A2 with Option C staged bring-up and CRC32 wear-leveled user storage in LPC1752 Sectors 11–13.
- **Files Added:**
  - `docs/phase1b-mcu-v306-and-openfw-audit.md`: MCU capacity, `V3.06` search log, full `UnifiedEngineering` source audit, and compiled size benchmarks.
  - `docs/phase2-architecture-options.md`: Phase 2 Architecture Decision Gate report and open questions.

## 0.0.2 - 2026-12-12 (Phase 1 static analysis of stock V3.02 & open-firmware gap audit)

- **Toolchain Installed:**
  - Installed `Arm.GnuArmEmbeddedToolchain` (`14.2.1`, GNU `objdump 2.43.1`) via `winget` and disassembled `backups/ps2342-06b_v3.02_stock.bin` at Flash base `0x00002000`.
  - Side effect (found 2026-12-17): winget ran the installer with `/S /P /R`; `/P` (add to PATH) left the Win11 User PATH with only the toolchain `bin` entry - git (MinGit), Python, `py`, `winget`, Poppler and others were no longer found in new shells. Restored 2026-12-17; record and rule (install with `--override "/S"`, call the toolchain by full path) in `DevSpace/tools/vs-code/KNOWLEDGE.md` section 7.5.
- **Stock `V3.02` Static Analysis Findings:**
  - Unpacked ARMCC LZ77 `.data` image (`0xA2F4` -> `0x10000000..0x100005F3`), confirming `V3.02 05.12.12`, `12 MHz` crystal -> `72 MHz` CCLK / `48 MHz` USB, and `FLASH_CAL` at `0x0000E000` (exact layout match with `UnifiedEngineering`).
  - Verified 1-to-1 GPIO pinout match (`0x5BA0`) with `UnifiedEngineering/gpiomap.h` across Ports 0, 1, 2, and 4 (encoders, buttons, HT1621 LCD SPI, Tracking LED, CH1/CH2 `RESET`/`ISP` pins, `UART0`/`UART1`).
  - Mapped the entire USB binary dispatch table (`0x3F08..0x4AAA`): verified all 16 documented objects (`0x00..0x48`), confirmed remote Tracking IS supported in `V3.02` via Object `0x36` (`mask=0xF0`, `0xF0` ON / `0xE0` OFF — explaining why `psu_ps2k_driver.py`'s `mask=0x02` returned `0x30`), confirmed OVP/OCP max `0x6E00` (`110%`), and catalogued 22 service-mode-gated undocumented objects (`0x50..0x58` riser calibration, `0x95..0x99`, `0xA0..0xA7`) without extracting vendor service credentials.
  - Verified front<->riser UART protocol (`500 kbps`, `0x16`/`0x17`/`0x82` frames, 8-bit checksum, 23-entry riser object table `0x00..0x16` at `0x9FF0`/`0xA164`) matches `UnifiedEngineering` byte-for-byte.
  - **Root-Cause Proof:** Confirmed `0x8348` and `0x45F4` copy riser `0x17` `Vact`/`Iact` straight into Object `0x47` unmodified — proving CH2's `0.0000 A` zero-clamping (up to ~22 mA) and `-16 mA` / `+102 mV` errors originate entirely on the riser board. Also located the front-panel LCD floor-truncation bug (`0x842E..0x8446`).
- **Files Added:**
  - `docs/phase1-static-analysis.md`: full Phase 1 static analysis and stock vs `UnifiedEngineering` gap audit table.

## 0.0.1 - 2026-12-12 (Phase 0 hardware, bootloader, isolation & reference audit)

- **Bootloader & Stock Backup (`PS2000T`):**
  - Verified `Ch1 Preset` + `Ch1 On/Off` at power-on enters the `PS2000T` USB MSC bootloader (`VID_232E&PID_1012`, SCSI `PS 8000 PB REV_1.02`, FAT volume `36,864` bytes / `0x9000`).
  - Backed up stock `firmware.bin` to `backups/ps2342-06b_v3.02_stock.bin` (gitignored); verified SHA-256 `0DAEEC014DDD746D090F0ABEF60111E19570B40413E7685839924AF78DD3D699` and clean normal-mode boot after power-cycling.
  - Confirmed unencrypted ARM Cortex-M3 Thumb-2 image for NXP `LPC1752` (`Initial_MSP = 0x10001898`, `Reset_Handler = 0x000021A1` → `0x00002000` app link base, exact 33-IRQ `LPC175x` table with `TIMER0/1`, `UART0/1`, `EINT3`, `USB`, and `34,304` of `36,864` bytes used).
  - Identified a critical flash-size constraint on this Dec 2012 bootloader (`36 KB` / `0x9000` MSC window vs `48 KB` / `0xC000` in upstream `UnifiedEngineering`).
- **Galvanic Isolation Verified:**
  - Powered-off DMM continuity checks confirmed `EA USB GND/shell` is open circuit to `Out1-`, `Out2-`, `Out3-`, and `PE`.
- **Reference Firmware Submodule:**
  - Added `UnifiedEngineering/EA-PS2000B-open-firmware` (`4b29e41`) as a git submodule at `reference/EA-PS2000B-open-firmware` and audited targets, memory maps, GPIO pinout (noting a `PORT1_DIR` macro typo in upstream `gpiomap.h`), UART `500 kbps` riser protocol, ISP RAM-boot loader, and riser EEPROM calibration layout (`pc obj 0x50..0x58` lead for Phase 1).
- **Files Added:**
  - `docs/phase0-hardware-verification.md`: Gate 0 hardware, bootloader, isolation, and submodule audit report.
  - `.gitmodules` & `reference/EA-PS2000B-open-firmware`: upstream reference submodule.

## 0.0.0 - 2026-12-12 (Repository bootstrap, EA-PS 2000 B firmware research & RE kickoff prompt)

- **Origin / Motivation:**
  - Bench testing of `ate-pdu-ext6ch` (`fw 0.1.0.1` on `<pdu-ip>`) fed by `EA-PS 2342-06B` (Article `39200120`, S/N `2818700657`, FW `V3.02 05.12.12`) via `eez-ea-ps2k` bridge (`<rpi-host>:5025`, `v1.1.0`) showed EA CH2 reporting `0.0000 A` on a verified `22.4 mA` AC01 mote load (`Out2C`), `0.057 A` on a `73 mA` load (`-16 mA` offset), and `+102 mV` voltage error at `0 A` load, while CH1 read `-8.4 mA` low at `135.2 mA`.
  - Audit of all local EA manuals (2012, 2018, 2019), binary programming guides (2014, 2016), object list, and public EA/Tektronix/EEVblog/GitHub sources confirmed no user-accessible recalibration mechanism exists in stock PS 2000 B firmware, no official updates remain publicly hosted for legacy blue-LCD hardware, and EA widened the `PS 2342-06B` current spec from `<= 0.2%` (`+/-12 mA`) to `<= 0.3%` (`+/-18 mA`) in 2019.
  - Identified `UnifiedEngineering/EA-PS2000B-open-firmware` as the primary open-source hardware/firmware reference (`LPC1752` front panel + `LPC1315` riser boards, `HT1621` SPI LCD, `PS2000T` USB MSC bootloader, NXP UART ISP RAM-boot for risers).
- **Initial Files Created:**
  - `.gitignore`: excludes build outputs, local Ghidra/RE databases, and proprietary stock firmware dumps (`*.bin`, `*.upd`, `backups/`).
  - `README.md`: project overview, goals, repository layout, and electrical/flashing safety warnings.
  - `docs/ea-ps2000-firmware-background.md`: full technical background, version history, hardware architecture, observed bench baseline, open-source ecosystem, reverse-engineering starting points, and complete local/public reference index.
  - `PROMPT.md`: phased session kickoff prompt covering non-destructive extraction/verification, static analysis, architecture decision gate, bug fixes + calibration, native SCPI implementation, and bench validation.
