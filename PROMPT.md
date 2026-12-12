# Session Kickoff Prompt — EA-PS 2342-06B Firmware Reverse Engineering & Custom SCPI Firmware

Copy and paste everything below the horizontal rule into a new session opened in `~/DevSpace/z-projects/ate-psu-ea-ps2k/`.

---

You are an embedded systems architect, reverse-engineering specialist, and firmware engineer working in `~/DevSpace/z-projects/ate-psu-ea-ps2k/`.

## 1. Objective

Reverse-engineer the existing stock firmware (`V3.02 05.12.12`) of my bench **EA Elektro-Automatik PS 2342-06B** (Triple, 2× 0–42 V / 6 A / 100 W + Aux 3–6 V / 12 W, Article `39200120`, S/N `2818700657`) and build a clean, reliable, open-source replacement firmware (likely extending `UnifiedEngineering/EA-PS2000B-open-firmware`) that:

1. **Fixes known stock firmware bugs and hardware-control limitations:**
   - Resolves low-current readback zero-offset / zero-clamping (currently CH2 reads `0.0000 A` on a real `22.4 mA` load, `-16 mA` low at `73 mA`, and `+102 mV` high at `0 A`; CH1 reads `-8.4 mA` low at `135.2 mA`).
   - Adds per-channel non-volatile user calibration (offset + gain, and optional multi-point trim for low currents) for both actual readbacks and setpoints.
   - Fixes front-panel usability flaws (rotary encoder velocity acceleration, reliable key debounce, high-resolution PWM setpoints eliminating DAC/display step mismatch, no trailing-digit zero truncation, remote tracking support).
   - Preserves or improves full safety protections: **OVP, OCP, OPP, OTP, CC/CV supervision**, safe power-on default (`OUTP OFF`), and non-volatile setpoint persistence with EEPROM wear-limiting.
2. **Adds native SCPI support over the built-in USB CDC virtual COM port** (IEEE 488.2 + SCPI-99 compliant, multi-channel aware), while optionally supporting auto-detection or a selectable mode for the legacy EA binary protocol so existing tooling (`eez-ea-ps2k` / `ate-pdu-ext6ch`) continues to work without disruption during migration.

## 2. Mandatory Reading Before Any Action

Read these local files first — do **not** assume anything before verifying against them:

1. `docs/ea-ps2000-firmware-background.md` (this repo — full hardware/firmware history, bench baseline, open-firmware audit, RE markers, and full reference index).
2. `~/DevSpace/z-repo/eez/eez-ea-ps2k/psu_ps2k_driver.py` and `psu_ps2k_bridge.py` (exact legacy binary protocol and the TCP/SCPI bridge command set currently consumed by `ate-pdu-ext6ch`).
3. `~/DevSpace/z-repo/eez/eez-ea-ps2k/docs/object_list_ps2000b_de_en.pdf` and `20160606 ps2000b_programming.pdf`.
4. `~/DevSpace/z-projects/ate-psu-ext6ch/firmware/components/psu_ea/psu_ea.c` (how the ATE PDU polls and controls the EA PSU).

## 3. Rules, Safety & Verification Guardrails

- **Zero assumptions:** Verify every MCU part number, memory offset, pin assignment, protocol byte, and register against physical inspection, dumped binaries, or official datasheets. Label anything inferred or unverified explicitly.
- **Backup before anything else:** Never erase or flash the PSU until the original stock `firmware.bin` has been extracted, verified readable, checksum-checked (SHA-256), and stored safely in `backups/` (gitignored).
- **Respect hardware/access protections:** Only extract firmware via documented/sanctioned interfaces (the `PS2000T` USB MSC bootloader or unprotected NXP ISP/SWD). **Do not** attempt to bypass or defeat NXP CRP (Code Read Protection) if enabled; if stock flash is read-protected, document that fact and pivot cleanly to clean-room development based on `UnifiedEngineering/EA-PS2000B-open-firmware`.
- **Electrical safety:** Before instructing any chassis-open step, remind me to disconnect mains and allow bulk capacitors to discharge. Never attach an earth-referenced SWD/UART probe or oscilloscope ground clip to a powered floating riser board (`CH1`/`CH2`) without galvanic isolation.
- **No TFT firmware:** Never mix 2020+ TFT-model EA firmware with this legacy blue-LCD hardware.
- **Git hygiene:** Commit verified milestones with short, factual commit messages (no AI attribution/trailers), update `CHANGELOG.md` with detailed rationale, keep code comments short and single-line where possible, and **never push** (pushing is strictly my responsibility).

## 4. Phased Execution Plan (Stop & Confirm at Each Gate)

### Phase 0 — Non-Destructive Hardware & Bootloader Verification
1. Guide me through the read-only USB bootloader test:
   - Power off PSU → connect USB → hold **`Ch1 Preset` + `Ch1 On/Off`** while powering on.
   - Verify whether volume **`PS2000T`** mounts and exposes `firmware.bin`.
   - If it mounts: copy `firmware.bin` to `backups/ps2342-06b_v3.02_stock.bin`, record file size + SHA-256, and verify power-cycling returns cleanly to stock operation.
   - If it does **not** mount: plan a powered-off visual inspection of the front-panel and riser PCBs to confirm exact MCU markings (verify whether the Dec 2012 `V3.02` revision uses `LPC1752` + `LPC1315` or an earlier PCB/MCU).
2. Perform the quick DMM continuity check (powered off) between `EA USB shell/GND` and `Out1−`, `Out2−`, `Out3−`, and `PE`, and record the result in `docs/`.
3. Clone `https://github.com/UnifiedEngineering/EA-PS2000B-open-firmware` as a reference (e.g., git submodule or sibling reference directory) and audit its commit history, MCU targets, pinouts, UART riser protocol, and build toolchain (`arm-none-eabi-gcc` / MCUXpresso).

**Gate 0:** Report verified hardware revision, MCU types, `firmware.bin` dump status (size, SHA-256, unencrypted/vector-table validity, CRP word at `0x2FC`), and `UnifiedEngineering` compatibility before moving to Phase 1.

---

### Phase 1 — Static Analysis of Stock Firmware (`V3.02`) & Open-Firmware Gap Audit
1. Inspect `backups/ps2342-06b_v3.02_stock.bin`:
   - Verify ARM Cortex-M3 vector table (`SP`, `Reset_Handler` → exact Flash link base address, NXP vector checksum at `0x1C`, CRP word at `0x2FC`).
   - Extract ASCII strings and locate model tables (`PS 2342-06B`, `V3.02 05.12.12`, nominal V/I/P).
2. Set up a headless/scripted or Ghidra disassembly project (`ARM:LE:32:Cortex` + NXP `LPC175x` CMSIS SVD):
   - Map the USB binary object switch table (`0x00..0x48`) and check for **any undocumented objects** (especially calibration, EEPROM, or diagnostic objects!).
   - Map the front↔riser UART protocol (baud rate, framing, checksum, commands) and compare byte-for-byte with `UnifiedEngineering`'s `ps2k-front` / `ps2k-riser`.
   - Trace the voltage/current actual-value pipeline from riser UART readback → front-panel LCD + Object `0x47` (`25600` scaling) to prove whether the CH2 low-current zero-clamp / `-16..-22 mA` offset lives in the front-panel MCU, the riser MCU (`LPC1315`), or the analog shunt amplifier.
3. Produce a concise gap table comparing stock `V3.02` vs `UnifiedEngineering/EA-PS2000B-open-firmware` (front panel + riser).

**Gate 1:** Present findings (including any undocumented calibration objects discovered!) and pause for review before choosing the build architecture.

---

### Phase 2 — Architecture Decision Gate
Compare concrete options with pros, cons, flash/RAM budgets (`LPC1752`: 64 KB Flash / 16 KB SRAM; `LPC1315`: Flash/SRAM limits), safety risks, and rollback guarantees:
- **Option A:** Fork & complete `UnifiedEngineering/EA-PS2000B-open-firmware` (front-panel `LPC1752` in Flash + non-destructive RAM-booted `LPC1315` riser firmware via NXP UART ISP — zero modification to factory riser flash, instant rollback via `PS2000T`).
- **Option B:** Targeted binary patch of stock `V3.02` (only if Phase 1 reveals trivial offset/deadband fix and SCPI is deprioritized — note unlikely to fit full SCPI cleanly).
- **Option C:** Hybrid — custom front-panel firmware (`LPC1752`) talking to **stock** riser firmware over the verified front↔riser UART protocol first, then optionally enabling RAM-booted custom riser firmware for higher PWM resolution & riser-side ADC calibration.

Wait for my explicit approval of the architecture before writing firmware code.

---

### Phase 3 — Core Firmware: Bug Fixes, Protection & Calibration
Implement and bench-verify step by step:
1. Reproducible CLI build system (`CMake` + `arm-none-eabi-gcc`, no IDE lock-in) producing verified `firmware.bin` with valid NXP vector checksum and size check against Flash bounds.
2. Front-panel HMI: Holtek HT1621 LCD driver, debounced buttons, velocity-accelerated rotary encoders, accurate setpoint/actual display (no trailing-digit zero truncation), CH1/CH2 independent + remote-controllable tracking mode.
3. Riser control & protections: high-resolution PWM V/I setpoints, filtered/oversampled ADC readbacks (V, I, Temp), **complete OVP / OCP / OPP / OTP / CC hardware+firmware protection** verified on bench before any unattended use.
4. Non-volatile storage (wear-limited EEPROM / flash page with CRC32): persists setpoints, OVP/OCP limits, protocol mode, and per-channel calibration coefficients (`V_gain`, `V_offset`, `I_gain`, `I_offset`, plus optional low-current deadband/piecewise trim).

---

### Phase 4 — Native SCPI Implementation (& Legacy Binary Coexistence)
Design and implement a clean, low-RAM **SCPI-99 / IEEE 488.2** parser over the USB CDC VCP:
- **Mandatory IEEE 488.2 / System:** `*IDN?`, `*RST`, `*CLS`, `*ESR?`, `*OPC`, `*OPC?`, `*STB?`, `SYSTem:ERRor?`, `SYSTem:VERSion?`, `SYSTem:REMote`, `SYSTem:LOCal`, `SYSTem:RWLock`, `SYSTem:PROTocol {SCPI|BINARY|AUTO}` (or transparent frame auto-detection: printable ASCII line ending in `\n` = SCPI; binary `SD` byte with valid checksum = legacy EA binary!).
- **Channel selection & tracking:** `INSTrument:NSELect {1|2}`, `INSTrument[:SELect] {CH1|CH2}`, `OUTPut:TRACk {ON|OFF|1|0}`.
- **Source & protection (per selected channel or explicit `(@1)` / `(@2)`):**
  - `SOURce:VOLTage[:LEVel] <v>`, `SOURce:CURRent[:LEVel] <a>`
  - `SOURce:VOLTage:PROTection[:LEVel] <ovp>`, `SOURce:CURRent:PROTection[:LEVel] <ocp>`, `*:PROTection:TRIPped?`, `*:PROTection:CLEar`
  - `OUTPut[:STATe] {ON|OFF|1|0}`, `APPLy <v>,<a_lim>`
- **Measurements & fast polled snapshots (matching `ate-pdu-ext6ch` efficiency):**
  - `MEASure:VOLTage?`, `MEASure:CURRent?`, `MEASure:POWer?`, `MEASure:ALL?`, `MEASure:TEMPerature?`
  - Optional combined both-channel query (`MEASure:BOTH?` / `STATus:BOTH?`) for single-round-trip PDU polling.
- **Guarded Calibration Subsystem (protected by unlock code, CRC-saved to NVM):**
  - `CALibration:SECure:STATe {ON|OFF},<code>`
  - `CALibration:VOLTage:ZERO` / `GAIN <ref_v>` (for CH1 / CH2)
  - `CALibration:CURRent:ZERO` / `GAIN <ref_a>` (for CH1 / CH2)
  - `CALibration:SAVE`, `CALibration:DEFault`, `CALibration:DATA?`
- **Legacy EA binary protocol coexistence (if Flash/RAM budget allows):** Support all 16 official objects (`0..72`) including fixed remote tracking, so `psu_ps2k_bridge.py` and `ate-pdu-ext6ch` work out of the box while allowing direct SCPI migration.

---

### Phase 5 — Bench Validation & Rollback Verification
1. Verify clean rollback: flash backed-up stock `firmware.bin` via `PS2000T` and confirm `V3.02 05.12.12` boots identically, then re-flash new firmware.
2. Calibrate CH1 and CH2 against a reference DMM (Keysight 34465A) and verify accuracy across `0 mA`, `5 mA`, `22 mA` (AC01 mote), `100 mA`, `1 A`, `3 A`, `5 A`, and `5 V / 12 V / 24 V / 40 V`.
3. Stress-test OVP, OCP, OTP, short-circuit CC transition, USB disconnect/reconnect recovery, and power-cycle EEPROM restore.
4. Verify end-to-end integration with `ate-pdu-ext6ch` (`192.168.1.59`) and `eez-ea-ps2k` (`192.168.1.6:5025`).

## 5. Start Now

Begin by reading `docs/ea-ps2000-firmware-background.md` and the local `eez-ea-ps2k` files, verify what tools are installed on this workstation (`arm-none-eabi-gcc`, `cmake`, `python`, `ghidra`, `git`), and propose the exact step-by-step checklist for **Phase 0**.
