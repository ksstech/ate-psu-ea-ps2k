# GitHub Cross-Link Target Audit (`P3.2.2`)

Read-only scan of EA-PS 2000B repositories to avoid posting on archived or irrelevant threads.

| Repository | Status | Stars | Last Push | Relevant Issues | Action |
|---|---|---:|---|---:|---|
| [ksstech/eez-psu-ps2k](https://github.com/ksstech/eez-psu-ps2k) | Active | 1 | 2026-12-14 | 0 | Update README & release notes (own repo) |
| [KozhinovAlexander/eaps2000](https://github.com/KozhinovAlexander/eaps2000) | Active | 5 | 2026-06-09 | 0 | No matching SCPI/resolution issues found |
| [ssproessig/Python-PS2000B](https://github.com/ssproessig/Python-PS2000B) | Active | 5 | 2022-11-03 | 0 | No matching SCPI/resolution issues found |
| [wittrup/EA-PS2000B](https://github.com/wittrup/EA-PS2000B) | Active | 2 | 2026-09-24 | 1 | Review 1 candidate issue(s) |
| [yeold/eaps2000panel](https://github.com/yeold/eaps2000panel) | Active | 1 | 2024-07-26 | 0 | No matching SCPI/resolution issues found |

## Candidate Issues (Human-Gated — Review Before Commenting)

### `wittrup/EA-PS2000B`
- **#1** (`open`, updated `2026-09-24`, matched: `scpi, firmware, protocol, binary, 2342`): [Support for pre 2020 (2017 PS2342-06B) models?](https://github.com/wittrup/EA-PS2000B/issues/1)
  ```bash
  gh issue comment 1 --repo wittrup/EA-PS2000B --body "For anyone still using an EA-PS 2000B Triple (PS 2342-06B / 10B / 2384-05B) and running into the proprietary binary protocol or 10-bit (46.5 mV) voltage step limit: we recently released an open-source bare-metal firmware (https://github.com/ksstech/ate-psu-ea-ps2k) that adds native SCPI-99 directly over USB CDC, 13-bit PWM (~4 mV calibrated accuracy across 0.5-42 V), programmable slew/power-foldback, and a hands-free updater \u2014 while leaving the factory bootloader and calibration EEPROM untouched so it is 100% reversible to stock."
  ```
