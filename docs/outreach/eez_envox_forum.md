# EEZ Studio / Envox Forum Showcase Draft (`P3.3`)

- **Venue:** Envox / EEZ Studio Community Forum (or `eez-open` Discussions)
- **Suggested Title:** `Native SCPI-99 Open Firmware for EA-PS 2000B Triple (Zero Middleware for EEZ Studio)`
- **Attachments:** `docs/figures/cal_accuracy_comparison.png`, `docs/figures/scope_m7_slew_5msdiv.png`

---

Hi everyone,

If you use **EEZ Studio** with an **EA Elektro-Automatik PS 2000 B Triple** (such as the `EA-PS 2342-06B`), you previously needed a Python middleware bridge (like [`ksstech/eez-psu-ps2k`](https://github.com/ksstech/eez-psu-ps2k)) to translate EA's proprietary binary telegrams into SCPI.

I've just open-sourced a complete bare-metal firmware replacement that puts **native IEEE 488.2 / SCPI-99 directly on the PSU's `LPC1752` USB CDC port** — so EEZ Studio can talk to the supply directly over USB serial or a zero-translation `ser2net` TCP `:5025` socket:

**GitHub:** https://github.com/ksstech/ate-psu-ea-ps2k

### Highlights for EEZ Studio & ATE Users
- **Zero Middleware Required:** Direct USB CDC (`115200 8N1`) or raw `ser2net` TCP `:5025` (`*IDN?`, `INST:NSEL`, `VOLT`, `CURR`, `OUTP`, `OUTP:ALL`, `OUTP:TRAC`, `MEAS:ALL?`, `MEAS:BOTH?`, 13-field `MEAS:STAT:BOTH?`, `SYST:ERR?`, ACK-aware `*OPC?`/`*WAI`).
- **EEZ Extension Note:** `*IDN?` returns `EA-Open,PS 2342-06B,<serial>,<fw>` (so updating `package.json` `properties.idn` from `"EA,PS 2"` to `"EA-Open,PS 2"` connects cleanly — full command-by-command diff in `docs/scpi-middleware-vs-native-comparison.md`).
- **Major Hardware Upgrades Included:**
  - `10-bit` (`46.5 mV` step) → **`13-bit` PWM (`5.9 mV` LSB)** on both isolated `LPC1315` risers
  - **DMM Quadratic Calibration (`CAL:QUAD`):** verified to **`4.04 mV` max voltage setpoint error** (`0.0096% FS`) and **`2.34–2.85 mA`** current setpoint error on a Keysight `34465A`
  - **Programmable slew-rate (`VOLT:SLEW`)**, **constant-power foldback (`POW:LIM`)**, and **`V_min`/`I_peak` transient latch (`MEAS:PEAK?`)**
  - **`< 360 ms` cold boot** (permanent riser Flash with 4-layer `NO CRP` protection)
- **100% Reversible to Stock:** Untouched `PS2000T` bootloader, factory `FLASH_CAL`, and riser EEPROM, plus a Stage 1 backup dumper and hands-free USB CDC updater.

Feedback and reports on other PS 2000B Triple variants (`2342-10B`, `2384-05B`, `2384-20B`) are very welcome!
