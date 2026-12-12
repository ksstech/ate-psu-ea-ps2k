# ate-psu-ea-ps2k

Firmware research, reverse-engineering workspace, and custom open-source firmware development for the **EA Elektro-Automatik PS 2000 B Triple** laboratory power supply (specifically bench unit **EA-PS 2342-06B**, Article `39200120`, S/N `2818700657`, stock firmware `V3.02 05.12.12`).

## Goals

1. Verify the hardware revision and safely archive the stock `V3.02` firmware image before making any modifications.
2. Analyze the stock firmware and existing open-source firmware (`UnifiedEngineering/EA-PS2000B-open-firmware`) to understand front-panel (`LPC1752`) and per-channel riser (`LPC1315`) operation.
3. Develop or extend custom firmware to:
   - Fix low-current ADC offset / zero-clamping inaccuracies and add guarded user calibration (`V` and `I` zero/gain stored in non-volatile memory).
   - Fix stock front-panel usability issues (encoder acceleration, button latency, PWM setpoint step matching, last-digit display truncation).
   - Implement **native SCPI** over the USB CDC virtual COM port (with optional backward compatibility for the legacy EA binary protocol used by `eez-ea-ps2k` / `ate-pdu-ext6ch`).
   - Maintain full hardware/firmware protection (OVP, OCP, OTP, CC/CV supervision) and safe rollback to stock firmware.

## Repository Layout

| Path | Description |
|---|---|
| [docs/ea-ps2000-firmware-background.md](docs/ea-ps2000-firmware-background.md) | Comprehensive history, hardware architecture, official firmware lineage, bench diagnosis, open-source ecosystem, reverse-engineering technical foundation, and full bibliography. |
| [PROMPT.md](PROMPT.md) | Structured kickoff prompt for starting a dedicated reverse-engineering and custom firmware development session. |
| [CHANGELOG.md](CHANGELOG.md) | Detailed project history, milestones, and technical rationale. |
| `backups/` *(gitignored)* | Local folder for storing original stock `firmware.bin` backups (never committed to Git). |

## Safety Warnings

- **Mains & stored energy:** Opening the PS 2342-06B chassis exposes mains AC and high-voltage bulk capacitors that retain charge after switch-off. Disconnect mains and verify discharge before touching internal boards.
- **Floating riser grounds:** Each main output riser (`CH1`, `CH2`) sits at its own isolated output potential. Never attach a mains-earth-referenced SWD/UART probe or oscilloscope ground clip to a powered riser without galvanic isolation.
- **Hardware generation mismatch:** Never flash 2020+ TFT-model EA firmware onto a legacy blue-LCD segment-display PS 2000 B unit.
- **Backup first:** Always extract and checksum-verify the stock `firmware.bin` before attempting any flash write.
