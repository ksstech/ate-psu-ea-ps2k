# Reddit & Hacker News Outreach Drafts (`P3.3`)

> **Posting Hygiene:** Stagger posts 24–48 hours apart and use the subreddit-native draft below (never copy-paste identical text across subreddits). Attach `docs/figures/cal_accuracy_comparison.png` or `docs/figures/scope_m7_slew_5msdiv.png` as an image/gallery post where the subreddit allows image+text posts.

---

## 1. `r/embedded` (Architecture, Bare-Metal & Bootloader Angle)

**Title:** `I reverse-engineered my dual-isolated EA-PS 2000B lab power supply (LPC1752 + 2× LPC1315) and wrote a 100% reversible bare-metal SCPI-99 firmware`

**Body:**

I've been running an **EA Elektro-Automatik PS 2342-06B** (dual isolated `0–42 V / 6 A / 100 W` bench supply) in an automated test rig, and finally got tired of fighting its proprietary binary protocol, `10-bit` (`46.5 mV`) PWM DAC steps, skipping rotary encoders, and 4-second boot time.

So I disassembled the stock `V3.02` / `V4.06` firmware, mapped the `500 kbps` opto-isolated UART protocol between the `LPC1752` front MCU and the two `LPC1315` channel risers, and wrote a clean-room bare-metal replacement:

**Repo:** https://github.com/ksstech/ate-psu-ea-ps2k

### Embedded Architecture Highlights
- **3-MCU Bare-Metal Split (Zero RTOS, LPCOpen HAL only):**
  - **Front `LPC1752` (`32,900 / 36,864 B` Flash, `2,928 B` RAM):** Native IEEE 488.2 / SCPI-99 subset over USB CDC, line-atomic USB TX + `USB_Reset_Event`, Gray-code quadrature encoder decoding, Holtek `HT1621B` LCD driver, and wear-leveled Sector 15 NVM (`16 × 256 B` slots, CRC-32).
  - **Resident `0xB000` Mini-Updater (`11,968 / 12,288 B`):** Lives in blank Sectors 11–13; handles hands-free USB CDC IAP flashing for both the front app (page-0-last) and selective CH1/CH2 `LPC1315` UART ISP flashing (`1.27 s` flash time on Linux) — plus automatic crash/boot-fail fallback via `LPC_RTC->GPREG`.
  - **Dual Isolated `LPC1315` Risers (`6,656 / 32,768 B` Flash):** Moved from stock's 4-second RAM upload to direct internal Flash boot (`< 360 ms`) with a **4-layer `NO CRP` guard** (`0x02FC = 0xFFFFFFFF` checked by linker script, post-build patcher, host flasher, and updater firmware so a riser can never brick itself).
- **Safety & Determinism:** `4 s` front WWDT + `250 ms` riser WWDT, `1.5 s` latched comms-loss output kill, NTC open/short plausibility check, preserved hardware OVP/OCP/OPP/OTP and thermal fan PWM curve, and coupled tracking shutdown.
- **100% Reversible:** Untouched factory `PS2000T` USB MSC bootloader (`0x0000..0x1FFF`), `FLASH_CAL` (`0xE000`), and both risers' factory EEPROM (`0x00..0x7F`). Includes a read-only Stage 1 Flash dumper and 1-step stock rollback.

Happy to answer questions on the LPC1752/LPC1315 bare-metal trade-offs, USB CDC hardening, or reverse-engineering workflow!

---

## 2. `r/ElectricalEngineering` (Metrology, PWM DAC & Control Loop Angle)

**Title:** `Upgrading an EA-PS 2342-06B lab PSU from 10-bit (46.5 mV) to 13-bit PWM + quadratic calibration: 4.04 mV max error across 0.5–42 V on a Keysight 34465A`

**Body:**

On the **EA-PS 2000B Triple** series, the factory calibration table inside each isolated `LPC1315` riser is natively 14-bit (`0..16383`), yet the stock firmware configures the PWM timers as **10-bit (`35.16 kHz`)** — leaving `46.5 mV` staircase steps on a 42 V channel so you literally cannot step by `10 mV`.

I wrote an open-source bare-metal firmware replacement ([github.com/ksstech/ate-psu-ea-ps2k](https://github.com/ksstech/ate-psu-ea-ps2k)) and characterized 10/12/13/14-bit PWM modes and calibration against a **Keysight `34465A` 6.5-digit DMM** and **Rigol `MHO98` oscilloscope**:

- **13-bit PWM (`8.79 kHz`, `5.9 mV` LSB)** hit the sweet spot: monotonic `10 mV` steps and *lower* 30 V RMS noise (`2.70 mV` vs `3.94 mV` stock) without the heavier RC filter bow of `14-bit`.
- **Linear 5-point OLS calibration** dropped CH1 max setpoint error from `55.47 mV` to `19.66 mV`, exposing a clean `±17 mV` symmetric U-shaped second-order bow (identical `k2 = +19` on both isolated riser boards).
- **Symmetric Quadratic Bow Trim (`CAL:QUAD`):** Adding a zero-endpoint quadratic term brought CH1 max setpoint error across `0.5–42 V` down to **`4.04 mV` (`0.0096% FS`)** — with `2–42 V` all within `±2.13 mV` — and `2.34–2.85 mA` max current setpoint error (`20 mA–5 A`), while eliminating CH2's `22.4 mA → 0.000 A` zero-clamping bug.
- **Control Features Added:** Zeroed-reference programmable voltage slew soft-start (`VOLT:SLEW`), critically damped constant-power foldback (`POW:LIM`), pre-median `32×`-oversampled `V_min`/`I_peak` transient latch (`MEAS:PEAK?`), and native SCPI-99 over USB CDC.

Everything is 100% reversible to stock firmware (factory bootloader and calibration EEPROM are untouched). Full bench logs, DMM tables, and scope captures are in the repo!

---

## 3. `r/AskElectronics` (Practical Bench Upgrade & Show-and-Tell)

**Title:** `[Project] Open-source native SCPI-99 firmware for EA Elektro-Automatik PS 2000B Triple power supplies (13-bit PWM, ~4 mV accuracy, 100% reversible)`

**Body:**

Sharing an open-source firmware upgrade I built for the **EA-PS 2000B Triple** series (verified on my **EA-PS 2342-06B**, architecture-compatible with the `2342-10B` / `2384-05B` / `2384-20B`):

https://github.com/ksstech/ate-psu-ea-ps2k

If you own one of these supplies, you've probably noticed the clunky proprietary binary USB protocol, the coarse `46.5 mV` voltage steps (10-bit PWM), skipping rotary encoders, and 4-second boot delay.

**What the firmware adds:**
- Direct **SCPI-99 over USB CDC** (works with PyVISA, EEZ Studio, `ser2net`, or a plain serial terminal — no middleware)
- **13-bit PWM (`5.9 mV` steps)** + optional DMM quadratic calibration (`4.04 mV` max set error verified on Keysight 34465A)
- **Crisp Gray-code rotary encoders**, programmable slew-rate soft-start (`VOLT:SLEW`), constant-power limit (`POW:LIM`), and transient `V_min`/`I_peak` capture
- **`< 360 ms` boot time** and hands-free USB updates (Windows & Linux)
- **100% reversible:** Factory `PS2000T` bootloader and calibration EEPROM are never touched; includes a backup dumper and 1-step stock rollback.

Would love feedback — especially from anyone with a `2342-10B` or `2384-05B` willing to dump their stock flash and test compatibility!

---

## 4. Optional Bonus — Hacker News (`Show HN`)

- **Optimal Window:** Tuesday–Thursday, `14:00–16:00 UTC`
- **URL:** `https://github.com/ksstech/ate-psu-ea-ps2k`
- **Title:** `Show HN: Bare-metal SCPI-99 firmware for EA-PS 2000B lab power supplies`
- **First Author Comment (post immediately after submitting):**

> Hi HN — I built this after getting frustrated using an EA Elektro-Automatik PS 2342-06B dual-isolated bench power supply in an automated test setup.
>
> The analog power stage is solid, but the stock firmware speaks only a proprietary binary protocol, runs the isolated `LPC1315` riser DACs at 10-bit PWM (`46.5 mV` steps on a 42 V output), takes ~4 s to boot while uploading riser code to RAM on every power-on, and has erratic rotary encoders.
>
> `ate-psu-ea-ps2k` replaces the `LPC1752` front-panel app and both isolated `LPC1315` risers with clean-room bare-metal C:
> - Native SCPI-99 subset directly over USB CDC (`115200 8N1`)
> - 13-bit PWM (`5.9 mV` LSB) + symmetric quadratic bow calibration (`4.04 mV` max setpoint error across 0.5–42 V on a Keysight 34465A)
> - Direct riser Flash boot (`< 360 ms`) with 4-layer `NO CRP` protection so SWD/ISP can never be locked out
> - A 12 KB resident USB CDC updater at `0xB000` with crash/boot-fail auto-recovery
> - 100% reversible: the stock `PS2000T` USB MSC bootloader, factory `FLASH_CAL`, and both risers' factory EEPROM are never erased or written.
>
> Happy to dive into the dual-MCU isolation architecture, bootloader reverse-engineering, or calibration math!
