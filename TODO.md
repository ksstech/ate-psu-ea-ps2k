# ate-psu-ea-ps2k — ToDo & Launch Checklist

## Public Release & Community Outreach (`P3.1`–`P3.3`)

- [x] **GitHub Public Launch:** Pushed `master`, set repository visibility to Public, set GitHub About description, all 20 Topics (`tools/publish_github.py`), and enabled GitHub Discussions. *(Upload `docs/figures/social_preview.png` in Settings → General → Social preview.)*
- [x] **GitHub Release `v0.5.6`:** Published [`v0.5.6`](https://github.com/ksstech/ate-psu-ea-ps2k/releases/tag/v0.5.6) with CI-built & bench-verified `ps2342_open.bin`, `riser_open_flash.bin`, `updater_installer.bin` (`0.2.1`), `dumper.bin`, and `SHA256SUMS.txt`.
- [ ] **EEVblog (`P3.2.1`):** Post showcase thread in *Test Equipment* (draft in [docs/public-launch-kit.md](docs/public-launch-kit.md) §2) with Rigol MHO98 scope figures; reply politely to relevant existing EA-PS 2000B threads.
- [x] **GitHub Cross-Links (`P3.2.2`):** Linked prominently from `ksstech/eez-psu-ps2k` README (`f5454e6`); audited 4 third-party repos (`docs/outreach/github_targets_audit.md`) and posted follow-up on [`wittrup/EA-PS2000B#1`](https://github.com/wittrup/EA-PS2000B/issues/1#issuecomment-7777469422).
- [ ] **Additional Communities (`P3.3`):**
  - [ ] **EEZ Studio / Envox Forum:** Showcase native SCPI-99 + EEZ Studio integration for EA-PS 2000B Triple.
  - [ ] **Hackaday.io:** Create a concise project page with scope captures and link to GitHub (high search-engine authority).
  - [ ] **Reddit (`r/AskElectronics`, `r/embedded`, `r/ElectricalEngineering`):** Technical show-and-tell post highlighting the LPC1752 + 2× LPC1315 reverse engineering, 13-bit PWM upgrade, and 4 mV DMM quadratic calibration.

## Firmware & Verification Backlog (Non-Blocking)

- [ ] **`N7` (Cold-soak NTC `[I] → [V]`):** Capture one `DIAG:RISER?` reading (`temp` / `os16`) after standing at `<= 5 °C` to promote the cold-ambient NTC divider margin from `[I]` to `[V]`.
- [ ] **`NIT-1` (Discriminating `N16` `rstbusy >= 1` `[V]`):** Run immediate-close USB bus-reset test (`DIAG:RISER?;DIAG:RISER?`, no sleep before close) and record `rstbusy >= 1` from `DIAG:STATE?`.
- [ ] **`G1` (Riser vector table padding, `v5.09`):** Pad `firmware/riser/startup_riser.c` from IRQ 24 through IRQ 31 if/when `OpenRiser v5.09` is built.
- [x] **`Updater 0.2.1` (bench-verified live 2026-12-16):** CI-built `updater_installer.bin` (`11,892 / 12,288 B` Ubuntu CI; `11,168 B` Arm `14.2 rel1`) flashed hands-free in `1.07 s`, flashed CI `ps2342_open.bin` (`0.5.6`) in `1.26 s`, and passed a `4 s` AC cold power-cycle (`SYST:FW:VER? = 0.5.6,5.08,5.08,0.2.1`).

## Low Priority / Future Hardware & Feature Ideas

- [ ] **LCD Brightness Control / Display-Off (2× Blue/White `HT1621B` Displays):** Stock `V3.02` has zero `LPC_PWM1`/`LPC_DAC` usage and `HT1621B` drives only glass segments (backlights inferred hardwired to `+5 V`/`+3.3 V` via fixed resistors). Options evaluated:
  1. *Firmware-only (no case open):* `DISP:STAT ON|OFF` via `HT1621B` `LCD OFF` (`0b100_000000100`) + `SYS DIS` (`0b100_000000000`) — blanks white digits, blue LED backlight stays ON (~25 lines).
  2. *Passive hardware mod:* Increase backlight series resistor(s) or fit a manual trimpot on the front-panel PCB (fixed dimming, zero EMI).
  3. *Active MOSFET + spare `LPC1752` `PWM1` pin (recommended if opening case):* Low-side N-MOSFET (`2N7002`/`AO3400`) + `100 kΩ` pull-up to `+3.3 V` (preserves 100% stock `V3.02` brightness on rollback) driven by unused `P3.25`/`P3.26` (`PWM1.2`/`PWM1.3`, `1–5 kHz`) + SCPI `DISP:BRIT <0..100>` + NVM persistence + `HT1621` `LCD OFF` at `0%` for true dark OFF.
  4. *External physical:* Smoked acrylic / neutral-density (ND) filter film over bezel window (zero mod).
