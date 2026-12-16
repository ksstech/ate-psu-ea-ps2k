# Hackaday.io Project Page & Hackaday.com Blog Tip Pitch (`P3.3`)

## Part A — Hackaday.io Project Page

- **Project Title:** `Native SCPI-99 Open Firmware for EA-PS 2000B Triple Lab Power Supplies`
- **Short Summary (≤ 140 chars):**
  > Bare-metal SCPI-99 firmware for EA-PS 2000B Triple PSUs: 13-bit PWM, 4 mV quadratic DMM cal, slew/power foldback, <360 ms boot, 100% reversible.
- **Cover Image:** `docs/figures/social_preview.png`
- **Gallery Images:**
  1. `docs/figures/cal_accuracy_comparison.png`
  2. `docs/figures/scope_h2_pwm12_turnon.png`
  3. `docs/figures/scope_m7_slew_5msdiv.png`
- **External Link:** `https://github.com/ksstech/ate-psu-ea-ps2k`
- **Tags:** `power-supply`, `scpi`, `reverse-engineering`, `lpc1752`, `lpc1315`, `bare-metal`, `open-firmware`, `calibration`, `test-equipment`, `ate`

### Project Details (Copy-Paste Ready)

The **EA Elektro-Automatik PS 2000 B Triple** is a well-built dual-isolated lab power supply (`0–42 V / 6 A / 100 W × 2` on the `PS 2342-06B`), but its stock firmware (`V3.02` + `V4.06`) holds the hardware back:
- Speaks only a proprietary EA binary serial protocol (no SCPI-99)
- Drives the isolated `LPC1315` riser PWM DACs at **10-bit (`46.5 mV` steps)** — unable to resolve 10 mV setpoints
- Exhibits `±55–87 mV` mid-scale nonlinearity, low-current zero-clamping, erratic rotary encoders, and a `~4 s` cold boot while uploading riser RAM code over UART ISP

**`ate-psu-ea-ps2k`** replaces both the `LPC1752` front-panel application and the dual isolated `LPC1315` riser firmware with a clean-room bare-metal implementation while leaving the stock `PS2000T` USB MSC bootloader, factory `FLASH_CAL`, and both risers' factory EEPROM **completely untouched** (100% reversible at any time).

#### What Changed Under the Hood
1. **Native IEEE 488.2 / SCPI-99 directly over USB CDC (`115200 8N1`):** Full semicolon chaining, `SYST:ERR?` FIFO, ACK-aware `*OPC?`/`*WAI`, `OUTP:ALL`, coupled tracking, and 13-field `MEAS:STAT:BOTH?` snapshots for fast ATE polling.
2. **10-bit → 13-bit PWM + Symmetric Quadratic Calibration (`CAL:QUAD`):** Upgraded the isolated `LPC1315` risers from `10-bit` (`46.5 mV` LSB) to `13-bit` (`8.79 kHz`, `5.9 mV` LSB, runtime selectable `10/12/13/14-bit`) and added symmetric quadratic bow trim in wear-leveled Sector 15 NVM. Bench-verified on a Keysight `34465A` 6.5-digit DMM at **`4.04 mV` max voltage setpoint error (`0.0096% FS`)** across `0.5–42 V` and **`2.34–2.85 mA`** max current setpoint error across `20 mA–5 A`.
3. **Permanent Riser Flash Boot (`< 360 ms`) with 4-Layer `NO CRP` Guard:** Both `LPC1315` risers boot directly from internal Flash with `0x02FC = 0xFFFFFFFF` enforced across linker script, post-build patcher, host flasher, and the resident `0xB000` updater so a riser can never accidentally lock SWD/ISP.
4. **New Hardware Capabilities & Safety:** Zeroed-reference programmable slew soft-start (`VOLT:SLEW`), critically damped constant-power foldback (`POW:LIM`), pre-median `32×`-oversampled `V_min`/`I_peak` transient latch (`MEAS:PEAK?`), crisp Gray-code encoders, `4 s` front + `250 ms` riser hardware WWDT, `1.5 s` latched comm-loss interlock, and NTC open/short fault detection.
5. **Hands-Free Resident USB CDC Updater (`0xB000`):** Flashes Front and selective CH1/CH2 risers over USB without touching front-panel buttons (`1.27 s` on Linux) and supports 1-step stock rollback.

All source code, reverse-engineering documentation, DMM calibration scripts, and HIL/oscilloscope verification suites are on GitHub: https://github.com/ksstech/ate-psu-ea-ps2k

---

## Part B — Hackaday.com Blog Tip Line Submission

- **Submit at:** `https://hackaday.com/submit-a-tip/` (or email `tips@hackaday.com`)
- **Subject:** `Tip: Open-Source Bare-Metal SCPI-99 Firmware Upgrades EA-PS 2000B Lab PSU from 10-bit (46 mV) to 13-bit (4 mV DMM Accuracy)`

**Tip Body:**

> Thought Hackaday readers might enjoy this hardware reverse-engineering project: an open-source, 100% reversible bare-metal firmware replacement for the **EA Elektro-Automatik PS 2000 B Triple** lab power supply (`LPC1752` front MCU + two isolated `LPC1315` riser MCUs).
>
> Stock EA firmware speaks only a proprietary binary protocol and drives the isolated riser DACs with 10-bit PWM (`46.5 mV` staircase steps on a 42 V supply). By reverse-engineering the stock bootloader and dual-riser UART protocol, the project replaces all three MCUs' firmware to add **native SCPI-99 directly over USB CDC**, **13-bit PWM (`5.9 mV` LSB)**, **symmetric quadratic DMM calibration (`4.04 mV` max error across 0.5–42 V verified on a Keysight 34465A)**, programmable slew soft-start, constant-power foldback, `< 360 ms` direct Flash boot (with 4-layer `NO CRP` lock protection), and a 12 KB hands-free resident USB updater — without touching the factory bootloader or calibration EEPROM.
>
> - GitHub repo (source, RE docs, Rigol MHO98 scope captures, DMM data): https://github.com/ksstech/ate-psu-ea-ps2k
> - Hackaday.io project page: `<paste Hackaday.io URL once published>`
