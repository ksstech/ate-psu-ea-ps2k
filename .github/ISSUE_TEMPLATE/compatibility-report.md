---
name: Hardware Compatibility Report
about: Report test results on another EA-PS 2000 B Triple model (e.g., PS 2342-10B, PS 2384-05B, PS 2384-20B)
title: "[Compat] EA-PS 23xx-xxB — "
labels: hardware-compat
---

### Unit Details
- **Model:** (e.g., `EA-PS 2342-10B`, `EA-PS 2384-05B`)
- **Article Number:** (from rear label / `FLASH_CAL`)
- **Stock Firmware Version:** (e.g., `V3.02` / `V3.06`, riser `V4.06`)
- **OpenFW Version (`SYST:FW:VER?`):**

### Checklist
- [ ] Stock front Flash + CH1/CH2 riser Flash backed up first (`dumper.bin` + `tools/dump_all.py`)
- [ ] Nominal ratings (`SYST:NOM?`) match rear label
- [ ] Both channels boot cleanly (`DIAG:RISER?` reports `err=0 rxerr=0`)
- [ ] Voltage & current setpoints/readbacks verified against DMM
- [ ] Front-panel LCD, encoders, buttons, and tracking verified
- [ ] Stock rollback tested (optional)

### Output of `SYST:NOM?`, `SYST:FW:VER?`, and `DIAG:RISER?`
```text
(paste here — feel free to redact your serial number)
```

### Notes / Observations
(Any calibration bow, fan behavior, or edge cases observed)
