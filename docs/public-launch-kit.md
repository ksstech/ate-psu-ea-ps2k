# Public Release & Community Outreach Kit (`ate-psu-ea-ps2k`)

Ready-to-use metadata, release notes, and community posts for publishing `ate-psu-ea-ps2k` (`v0.5.6` / `OpenRiser v5.08`).

---

## 1. GitHub Repository Metadata (SEO)

- **About Description:**
  > Native SCPI-99 open-source firmware for EA Elektro-Automatik PS 2000 B Triple power supplies (PS 2342-06B / 2342-10B / 2384-05B) — 13-bit PWM, 4 mV DMM accuracy, quadratic calibration, hands-free USB updater, 100% reversible.

- **GitHub Topics (all 20 — applied automatically by `tools/publish_github.py`):**
  `ea-ps2000b`, `elektro-automatik`, `ps2342-06b`, `ps2342`, `ps2000b`, `scpi`, `scpi-99`, `power-supply`, `lab-power-supply`, `open-firmware`, `lpc1752`, `lpc1315`, `bare-metal`, `ate`, `eez-studio`, `calibration`, `reverse-engineering`, `arm-cortex-m3`, `test-equipment`, `embedded`

- **GitHub Social Preview (`1280×640`):** `docs/figures/social_preview.png` (upload in *Settings → General → Social preview*).
- **Automated Release Pipeline:** `.github/workflows/build-release.yml` compiles all firmware targets on Ubuntu ARM GCC, runs `verify_bin.py` and the `NO CRP` (`0x02FC == 0xFFFFFFFF`) audit, generates `SHA256SUMS.txt`, and publishes the GitHub Release on any `v*` tag push.
- **Automation & Platform-Tailored Drafts:**
  - `tools/publish_github.py` (`--dry-run` / `--apply`, `--make-public`, `--check-release v0.5.6`, `--metrics`)
  - `tools/audit_outreach_targets.py` (read-only `gh api` scan of third-party EA-PS 2000B repos)
  - `docs/outreach/eevblog_showcase.bbcode`, `docs/outreach/eez_envox_forum.md`, `docs/outreach/hackaday.md`, `docs/outreach/reddit_and_hn.md`

- **GitHub Release (`v0.5.6`) Assets (built & verified automatically by `.github/workflows/build-release.yml`):**
  - `ps2342_open.bin` (`Front 0.5.6`, CI-built & live bench-verified)
  - `riser_open_flash.bin` (`OpenRiser v5.08`, hard-pinned `NO CRP` `0x02FC = 0xFFFFFFFF`)
  - `updater_installer.bin` (`0xB000` Resident Updater `0.2.1` hands-free installer, live bench-verified)
  - `dumper.bin` (Stage 1 read-only stock backup dumper)
  - `SHA256SUMS.txt`

---

## 2. EEVblog Forum — Test Equipment Showcase Thread (`P3.2.1`)

**Suggested Section:** *Test Equipment*  
**Title:** `EA Elektro-Automatik PS 2000B Triple (PS 2342-06B) — Native SCPI-99 Open Firmware (13-bit PWM, 4 mV accuracy, 100% reversible)`

**Body (copy-paste ready):**

> Hi all,
>
> I've just open-sourced a complete bare-metal firmware replacement for the **EA Elektro-Automatik PS 2000 B Triple** series (developed and bench-verified on an **EA-PS 2342-06B**, 0–42 V / 6 A / 100 W × 2):
>
> **GitHub:** `https://github.com/ksstech/ate-psu-ea-ps2k`
>
> ### Why I built it
> The EA-PS 2000B hardware is rock-solid, but the stock `V3.02` / `V4.06` firmware has a few well-known limitations for automated test (ATE) and bench work:
> - Proprietary EA binary serial protocol (no native SCPI-99)
> - `10-bit` PWM DAC on the isolated `LPC1315` risers (`46.5 mV` staircase steps on a 42 V unit — cannot resolve 10 mV steps!)
> - Sluggish/skipping front-panel rotary encoders and ~4 s boot time
>
> ### What's in `v0.5.6` + `OpenRiser v5.08`
> - **Native SCPI-99 over USB CDC** (`115200 8N1`, semicolon chaining, `SYST:ERR?` FIFO, real `*OPC?`/`*WAI`, `MEAS:STAT:BOTH?`, `OUTP:ALL`, `SYST:FW:VER?`) — eliminates PC/RPi protocol translation gateways completely.
> - **13-bit PWM (`8.79 kHz`, `5.9 mV` LSB)** on both isolated `LPC1315` risers (runtime switchable `10/12/13/14-bit` while OFF) + **symmetric quadratic voltage calibration (`CAL:QUAD`)**: verified against a Keysight `34465A` 6.5-digit DMM at **`4.04 mV` max setpoint error (`0.0096% FS`)** across `0.5–42 V`!
> - **Permanent `LPC1315` Flash boot (`< 360 ms` cold boot)** with 4-layer `NO CRP` (`0x02FC = 0xFFFFFFFF`) protection so the risers can never be locked.
> - **New hardware features:** Zeroed-reference programmable slew-rate soft-start (`VOLT:SLEW`), critically damped constant-power foldback (`POW:LIM`), pre-median `32×`-oversampled `V_min`/`I_peak` transient latch (`MEAS:PEAK?`), crisp Gray-code encoders, and `20 mV` OFF-only zero suppression.
> - **Full safety & watchdogs:** All stock OVP/OCP/OPP/OTP and thermal-fan PWM curves preserved, plus `4 s` front WWDT, `250 ms` riser WWDT, `1.5 s` latched comm-loss protection, NTC open/short plausibility fault, and coupled tracking shutdown.
> - **100% Reversible:** Factory `PS2000T` USB MSC bootloader (`0x0000..0x1FFF`), factory `FLASH_CAL`, and both risers' internal factory EEPROM are never erased or modified. Includes a Stage 1 backup dumper and a resident hands-free USB CDC updater (`1.27 s` flash time on Linux) plus 1-step stock rollback.
>
> *(Attach `docs/figures/scope_h2_pwm12_turnon.png` and `docs/figures/scope_m7_slew_5msdiv.png` from the repo.)*
>
> Feedback, testing on other PS 2000B Triple models (PS 2342-10B / PS 2384-05B), and bug reports are very welcome!

---

## 3. Polite Reply Template for Existing EEVblog / GitHub EA-PS 2000B Threads (`P3.2.1` / `P3.2.2`)

> For anyone still using an EA-PS 2000B Triple (PS 2342-06B / 10B / 2384-05B) and running into the proprietary binary protocol or 10-bit (`46.5 mV`) voltage step limit: we recently released an open-source bare-metal firmware (`https://github.com/ksstech/ate-psu-ea-ps2k`) that adds **native SCPI-99 directly over USB CDC**, **13-bit PWM** (`~4 mV` calibrated accuracy across 0.5–42 V), programmable slew/power-foldback, and a hands-free updater — while leaving the factory bootloader and calibration EEPROM untouched so it's 100% reversible to stock.

### Verified Target Venues (`P3.2.2`)
1. `ksstech/eez-psu-ps2k` (own repo — link prominently in README & EEZ Studio extension release notes).
2. Active GitHub EA-PS 2000B threads/discussions (only where users ask about SCPI or resolution limits — avoid unsolicited posts on archived repos):
   - `KozhinovAlexander/eaps2000`
   - `ssproessig/Python-PS2000B`
   - `wittrup/EA-PS2000B`
   - `yeold/eaps2000panel`
