# ate-psu-ea-ps2k changelog

Commits happen at regular intervals once changes are agreed upon, tested, and verified; pushing is the owner's responsibility.

## 0.0.0 - 2026-12-12 (Repository bootstrap, EA-PS 2000 B firmware research & RE kickoff prompt)

- **Origin / Motivation:**
  - Bench testing of `ate-pdu-ext6ch` (`fw 0.1.0.1` on `192.168.1.59`) fed by `EA-PS 2342-06B` (Article `39200120`, S/N `2818700657`, FW `V3.02 05.12.12`) via `eez-ea-ps2k` bridge (`192.168.1.6:5025`, `v1.1.0`) showed EA CH2 reporting `0.0000 A` on a verified `22.4 mA` AC01 mote load (`Out2C`), `0.057 A` on a `73 mA` load (`-16 mA` offset), and `+102 mV` voltage error at `0 A` load, while CH1 read `-8.4 mA` low at `135.2 mA`.
  - Audit of all local EA manuals (2012, 2018, 2019), binary programming guides (2014, 2016), object list, and public EA/Tektronix/EEVblog/GitHub sources confirmed no user-accessible recalibration mechanism exists in stock PS 2000 B firmware, no official updates remain publicly hosted for legacy blue-LCD hardware, and EA widened the `PS 2342-06B` current spec from `<= 0.2%` (`+/-12 mA`) to `<= 0.3%` (`+/-18 mA`) in 2019.
  - Identified `UnifiedEngineering/EA-PS2000B-open-firmware` as the primary open-source hardware/firmware reference (`LPC1752` front panel + `LPC1315` riser boards, `HT1621` SPI LCD, `PS2000T` USB MSC bootloader, NXP UART ISP RAM-boot for risers).
- **Initial Files Created:**
  - `.gitignore`: excludes build outputs, local Ghidra/RE databases, and proprietary stock firmware dumps (`*.bin`, `*.upd`, `backups/`).
  - `README.md`: project overview, goals, repository layout, and electrical/flashing safety warnings.
  - `docs/ea-ps2000-firmware-background.md`: full technical background, version history, hardware architecture, observed bench baseline, open-source ecosystem, reverse-engineering starting points, and complete local/public reference index.
  - `PROMPT.md`: phased session kickoff prompt covering non-destructive extraction/verification, static analysis, architecture decision gate, bug fixes + calibration, native SCPI implementation, and bench validation.
