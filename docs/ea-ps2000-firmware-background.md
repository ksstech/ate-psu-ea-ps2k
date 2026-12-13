# EA Elektro-Automatik PS 2000 B Series — Firmware History, Architecture & Reverse-Engineering Reference

**Date:** 2026-12-12  
**Target Bench Unit:** EA Elektro-Automatik **PS 2342-06B** (Triple), Article `39200120`, S/N `2818700657`, Stock Firmware `V3.02 05.12.12`  
**Related Local Projects:** `ate-pdu-ext6ch` (6-channel ATE PDU), `z-repo/eez/eez-ea-ps2k` (Python binary driver, TCP bridge, EEZ Studio extension)

> **Verification discipline:** Every statement in this document distinguishes **verified facts** (directly confirmed from live hardware queries, official EA PDFs, or inspected source code) from **inferred / unverified** items (explicitly marked as such and flagged for bench verification).

---

## 1. Motivation & Verified Bench Baseline

This repository was created after diagnosing a live current and voltage readback discrepancy between the bench **EA-PS 2342-06B** and the **ATE PDU** (`192.168.1.59`, firmware `0.1.0.1`, common-ground reference design C-1 R4).

### 1.1 Verified Live Telemetry (2026-12-12)

Queried from `192.168.1.59:5025` (`DIAG:STAT?`, `DIAG:REP? ina`) and the EA TCP bridge at `192.168.1.6:5025` (`INFO?`, `LOCK?`, `BRIDGE:VERS?`):

- **EA Identity (`INFO?`):** `manufacturer = EA`, `type = PS 2342-06B`, `serial = 2818700657`, `article = 39200120`, `version = V3.02 05.12.12`, `nom_voltage = 42.0`, `nom_current = 6.0`.
- **Software & Protocol Chain Audited Clean:**
  - `psu_ps2k_driver.py` queries binary object `0x47` (Object 71), reads unsigned 16-bit `i_raw`, and scales `6.0 × i_raw / 25600.0` (`0.234375 mA/LSB`) with no clamping or deadband.
  - `psu_ps2k_bridge.py` (`v1.1.0`) formats `MEAS:STAT:BOTH?` to 4 decimal places (`:.4f`, `0.1 mA` resolution).
  - `ate-pdu-ext6ch` `psu_ea.c` parses `%f,%f,...` directly with no filtering or zero-clamping.
  - Therefore `0.0000 A` on CH2 comes directly from the EA transmitting `i_raw = 0x0000` over USB (matching its front-panel `0.00 A` readout).

| Bench Snapshot | EA Channel | PDU High-Side `U3` (`0x40` R50) & Outputs (`0x41`/`0x43` R100) | EA Readback (`0x47`) | Delta (`EA − PDU`) |
|---|---|---|---|---|
| `fw 0.0.1.34` (idle) | CH1 (`In1`) | `12.032 V`, **6 mA** (`Out1A = 5 mA`) | `12.04 V`, **0.000 A** | **−6 mA** (clamped at 0) |
| `fw 0.0.1.40` | CH1 (`In1`) | `12.048 V`, **6 mA** (`Out1A = 5 mA`) | `12.05 V`, **0.000 A** | **−6 mA** (clamped at 0) |
| **`fw 0.1.0.1` (live)** | **CH1 (`In1`)** | `12.032 V`, **135.2 mA** (`Out1A+B = 134.8 mA`) | `12.062 V`, **0.1268 A** | **−8.4 mA** (`−8.4` to `−9.8 mA`) |
| `fw 0.0.1.34` (unloaded) | CH2 (`In2`) | `23.968 V`, **0 mA** (all Bank2 relays OFF) | `24.07 V`, **0.000 A** | `0 mA` (**`+102 mV` V error at 0 A**) |
| **`fw 0.1.0.1` (live)** | **CH2 (`In2`)** | `23.976 V`, **21.6–22.4 mA** (`Out2C` AC01 mote = `22.4 mA`) | `24.080 V`, **0.0000 A** | **−21.6 to −22.4 mA** (clamped at 0) |
| `fw 0.0.1.40` | CH2 (`In2`) | `23.976 V`, **73 mA** (`Out2A+B = 36 + 36 mA`) | `24.09 V`, **0.057 A** | **−16 mA** |

### 1.2 Why Stock Calibration & Official Updates Cannot Solve This

1. **No user recalibration mechanism exists** in any published EA-PS 2000 B manual, front-panel menu, binary object dictionary, or PC tool (`EasyPS2000` / `EA Power Control`). Unlike EA's industrial PS 9000 / PSI 9000 / 10000 lines, the PS 2000 B restricts calibration to factory service.
2. **Spec relaxation confirms hardware/firmware limitation:** EA's own manuals for the exact same `PS 2342-06B` (Article `39200120`) widened the current accuracy specification from **`≤ 0.2%` (`±12 mA`)** in 2012 and 2018 to **`≤ 0.3%` (`±18 mA`)** in November 2019. Even a freshly factory-calibrated 6 A output is only specified to `±18 mA`.
3. **No native SCPI on legacy blue-LCD firmware:** `V3.02 05.12.12` supports only EA's proprietary binary serial protocol (requiring a separate Raspberry Pi TCP/SCPI bridge `psu_ps2k_bridge.py` and lacking standard SCPI tooling compatibility).
4. **Known stock UX & accuracy bugs** (documented by the open-firmware community even on late `V3.06` blue-LCD units): encoder lag / missing velocity acceleration, sluggish button handling, PWM-to-display setpoint step mismatches, and trailing-digit zero truncation.

---

## 2. EA-PS 2000 B Product & Official Firmware History

### 2.1 Hardware Generations

| Generation | Era | Display | USB Protocol | Firmware Lineage | Compatibility |
|---|---|---|---|---|---|
| **Gen 1 — PS 2000 B (Blue Segment LCD)** | ~2006–2019 | Blue/white 7-segment LCD (`HT1621`-class SPI controller) | **Proprietary EA binary only** (`115200 8-O-1`, 50 ms min gap) | `V2.xx` (early, e.g. `V2.01 09.08.06`) → `V3.02 05.12.12` (this unit) → `V3.06` (late 2018); internal riser FW e.g. `V4.06` (2014) | **Legacy blue-LCD platform.** Confirmed EOL by EA; no further official updates. |
| **Gen 2 — PS 2000 B TFT (Facelift)** | 2020+ | Colour TFT screen | Binary + **native SCPI** (introduced with `>= V3.06` and build year `>= 2020`, per `eez-ea-ps2k` driver notes) | TFT firmware line (managed via *EA Power Control*) | **Incompatible hardware.** Never flash TFT firmware onto a Gen 1 blue-LCD unit. |

> **Important note on version numbering:** Both late Gen 1 blue-LCD units (~Dec 2018, documented by `UnifiedEngineering`) and early Gen 2 TFT units (2020+) used version strings around `V3.06`. Build date (`dd.mm.yy`) and display hardware distinguish the two platforms.

### 2.2 Official Specification Evolution (`PS 2342-06B`, Art. `39200120`)

Verified directly from the three local official EA manuals:

| Parameter | 2012 Manual (`05-22-2012`) | 2018 Manual (`02-07-2018`) | 2019 Manual (`11-13-2019`) |
|---|---|---|---|
| Output 1 & 2 Voltage | `0..42 V`, accuracy `≤ 0.2%` (`±84 mV`) | `0..42 V`, accuracy `≤ 0.2%` (`±84 mV`) | `0..42 V`, accuracy `≤ 0.2%` (`±84 mV`) |
| Output 1 & 2 Voltage Ripple | `< 80 mVpp / < 9 mVrms` | `< 100 mVpp / < 4 mVrms` | `< 100 mVpp / < 4 mVrms` |
| Output 1 & 2 Current | `0..6 A`, accuracy **`≤ 0.2%` (`±12 mA`)** | `0..6 A`, accuracy **`≤ 0.2%` (`±12 mA`)** | `0..6 A`, accuracy **`≤ 0.3%` (`±18 mA`)** |
| Output 1 & 2 Current Ripple | `< 25 mApp / < 9 mArms` | `< 25 mApp / < 4 mArms` | `< 25 mApp / < 4 mArms` |
| Power-on Setpoint Memory | Reset to `0 V / max I / max OVP / max OCP` (§5.1) | Stored every `10 s` and restored at boot (§4.4, §5.1) | Stored every `10 s` and restored at boot (§4.4, §5.1) |
| Manual Adjustment Step (`42 V / 6 A`) | V: `1 V` coarse / `0.05 V` fine; I: `0.1 A` / `0.01 A` | Same | Same |
| Output 3 (Aux) | `3..6 V`, `12 W`, front trimmer, totally isolated | `3..6 V`, `10 W (max 12 W)`, front trimmer | Same |
| Galvanic Isolation | Out1, Out2, Out3 separated; series stacking up to `300 V DC` to PE (§6.1–§6.2). **USB GND isolation not stated in manual.** | Same | Same |

### 2.3 Official Update Tools & Published Binary Protocol

- **`EasyPS2000` (Windows, legacy):** Official remote-control, CSV logging, sequencing, and firmware update utility for Gen 1 units (*Help → Update device*). Per the 2012 manual §7.1, firmware updates do **not** require a paid license key. Standalone legacy firmware packages (`.bin` / `.upd`) are no longer publicly hosted on EA/Tektronix download pages; obtaining official binaries requires contacting EA/Tektronix support with model, article number, and serial number.
- **`EA Power Control` (Windows, modern freeware up to 10 devices):** Successor application primarily targeting Gen 2 TFT and newer EA series (PS 9000 / 10000).
- **Published Binary Object Dictionary** (`object_list_ps2000b_de_en.pdf`, 16 objects total):
  - Serial framing: `115200 baud, 8 data bits, Odd parity, 1 stop bit`, minimum `50 ms` inter-telegram delay.
  - Telegram structure: `[SD] [DN] [OBJ] [DATA 0..16B] [CS_HI] [CS_LO]` (`CS = sum(bytes) & 0xFFFF`; Triple `DN = 0` for CH1, `DN = 1` for CH2).
  - Scaling: `raw = round(25600 * val / nom)`, `val = nom * raw / 25600` (`0x6400 = 25600 = 100%`).
  - Objects: `0` Type, `1` Serial, `2` U_nom (`float32 BE`), `3` I_nom (`float32 BE`), `4` P_nom (`float32 BE`), `6` Article, `8` Manufacturer, `9` SW Version, `19` Device Class (`0x0018` Triple), `38 (0x26)` OVP, `39 (0x27)` OCP, `50 (0x32)` Set V, `51 (0x33)` Set I, `54 (0x36)` Control (mask+value: `0x01` Output, `0x02` Tracking*, `0x0A` Ack alarms, `0x10` Remote), `71 (0x47)` Status + Actual V/I (6 bytes), `72 (0x48)` Status + Setpoint V/I (6 bytes).
  - *Note verified on this unit (`psu_ps2k_driver.py` lines 182–184):* `V3.02` rejects remote tracking writes via Object 54 bit `0x02` with error `0x30` (upper limit exceeded); tracking is front-panel-only on `V3.02`.
  - **No calibration, offset, gain, or EEPROM-write objects are published.**

---

## 3. Hardware Architecture (Gen 1 Blue-LCD Triple)

Documented primarily through the open-source `UnifiedEngineering/EA-PS2000B-open-firmware` hardware reverse-engineering effort (verified on late-2018 blue-LCD Triple units; **exact match on the Dec 2012 `V3.02` PCB must be verified in Phase 0 before flashing**):

```text
                       ┌─────────────────────────────────────────────┐
  USB Mini-B ─────────►│ Front-Panel Board (HMI & Master Controller) │
  (CDC VCP / MSC)      │   MCU: NXP LPC1752 (ARM Cortex-M3, 100 MHz, │
                       │        64 KB Flash, 16 KB SRAM, USB)        │
                       │   LCD: Holtek HT1621-class via SPI          │
                       │   UI:  Rotary encoders + key matrix         │
                       └──────────┬───────────────────────┬──────────┘
                                  │ UART (isolated*)      │ UART (isolated*)
                                  ▼                       ▼
                    ┌─────────────────────────┐ ┌─────────────────────────┐
                    │ CH1 Riser (PS2000 LT MC)│ │ CH2 Riser (PS2000 LT MC)│
                    │  MCU: NXP LPC1315 (M3)  │ │  MCU: NXP LPC1315 (M3)  │
                    │  Out: Filtered PWM V/I  │ │  Out: Filtered PWM V/I  │
                    │  In:  ADC V / I / Temp  │ │  In:  ADC V / I / Temp  │
                    │  Prot: CC / OT / OVP*   │ │  Prot: CC / OT / OVP*   │
                    └──────────┬──────────────┘ └──────────┬──────────────┘
                               ▼                           ▼
                    Isolated CH1 Power Stage    Isolated CH2 Power Stage
                    (0..42 V / 0..6 A / 100 W)  (0..42 V / 0..6 A / 100 W)

                    [Independent Aux CH3: 3..6 V / 12 W analog trimmer, no MCU]
```

*\*Notes marked with `*`:*
- Galvanic isolation of the front↔riser UART (opto-isolators / digital isolators) is **inferred** from the manual's 300 V series-stacking rating (§6.2) and independent riser architecture; confirm physically if opening the unit.
- Galvanic isolation of `EA USB GND` relative to `Out1−`, `Out2−`, `Out3−`, and PE is **unverified** in the manual — check with a DMM (powered off) in Phase 0.
- Whether the **Dec 2012 `V3.02`** revision already uses `LPC1752` + `LPC1315` (and exposes the `PS2000T` USB MSC bootloader) or an earlier MCU/PCB revision is **unverified** until tested on the physical unit.

---

## 4. Alternative Firmware & Open-Source Ecosystem

### 4.1 Alternative Firmware (On-Device)

#### `UnifiedEngineering/EA-PS2000B-open-firmware` (GitHub)
The **only** public open-source firmware replacement for the EA-PS 2000 B series:
- **URL:** https://github.com/UnifiedEngineering/EA-PS2000B-open-firmware
- **Toolchain:** NXP MCUXpresso IDE / ARM GCC (`arm-none-eabi-gcc`), targeting `ps2k-front` (`LPC1752`, FreeRTOS) and `ps2k-riser` (`LPC1315`).
- **USB Bootloader Mechanism (`PS2000T`):**
  1. Power PSU OFF, connect USB to PC.
  2. Hold **`Ch1 Preset` + `Ch1 On/Off`** while turning mains power ON.
  3. The front-panel bootloader mounts as a USB mass-storage volume **`PS2000T`** containing **`firmware.bin`**.
  4. Back up the stock `firmware.bin` before making any change. Deleting and copying a new `firmware.bin` flashes the front-panel MCU.
- **Riser Firmware Architecture (Historical `UE` Note):**
  - Upstream `UnifiedEngineering` RAM-boots `ps2k-riser` into SRAM via UART ISP. In **this project (`>= 0.5.0`)**, `OpenRiser` is flashed permanently into `LPC1315` internal Flash (`NO CRP` enforced) via the `0xB000` updater; reverting to 100% factory firmware uses `tools/flash_riser.py` (`backups/riser_ch{1,2}_flash_32k.bin`) plus `tools/flash_front.py` (`backups/ps2342-06b_v3.02_stock.bin`), as `PS2000T` alone reverts only the front MCU.
- **Implemented Features:**
  - FreeRTOS front-panel architecture, SPI HT1621 LCD glyph/7-segment rendering, key matrix + rotary encoder handling with acceleration, tracking mode, preset display, dynamic setpoint display while turning knobs.
  - Front↔riser UART communication (setpoints, queries, readbacks).
  - Higher-resolution PWM setpoint generation on risers (eliminating factory DAC/PWM step mismatch).
  - Riser ADC readbacks (voltage, current, temperature), CC indication, over-temperature shutdown, SWO debug logging.
- **Missing / Incomplete Features (Blocking Direct Production Use):**
  - **No host remote protocol yet:** USB CDC ACM is implemented only as an echo stub — **no SCPI and no legacy EA binary protocol**.
  - **OVP / OCP protection** on the riser marked incomplete / in progress.
  - **EEPROM persistence** (saving setpoints, OVP/OCP, and calibration factors safely with wear-leveling timeout) marked work-in-progress.
  - Front-panel key debounce refinements pending.
  - No user-accessible calibration table / zero-offset compensation yet.

### 4.2 Open-Source Host Tools & Drivers (Reference Only)

Useful as protocol references and automated verification harnesses:
- **Local `eez-ea-ps2k`** (`C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k`, GitHub `ksstech/eez-psu-ps2k`): Production Python binary driver (`psu_ps2k_driver.py`), TCP/SCPI-like bridge (`psu_ps2k_bridge.py` v1.1.0 with exclusive `LOCK`), health monitor, and EEZ Studio extension.
- **`KozhinovAlexander/eaps2000`** (GitHub / PyPI): Python library & CLI for EA-PS 2000 B binary protocol.
- **`wittrup/EA-PS2000B`** (GitHub): Windows control GUI with web dashboard, live charts, and CSV logger.
- **`th0mas-tt/EA_PS2342_10B_PowerSupplyControl`** (GitHub): Control scripts for Triple PS 2342-10B.

---

## 5. Reverse-Engineering Starting Points & Technical Foundation

### 5.1 Legal & Safety Boundaries
- Only inspect binaries legitimately backed up from your own hardware via documented/sanctioned interfaces (`PS2000T` USB MSC backup or unprotected NXP ISP/SWD).
- **Do not attempt to defeat or bypass NXP Code Read Protection (CRP)** if CRP is enabled on either MCU. If stock flash is protected, proceed cleanly using `UnifiedEngineering/EA-PS2000B-open-firmware` as a clean-room starting point and probe only external/documented interfaces.
- Always disconnect mains and wait for bulk capacitor discharge before opening the chassis. Never connect an earth-grounded SWD probe or oscilloscope ground lead to a powered floating riser board.

### 5.2 NXP LPC1752 / LPC1315 Binary Analysis Markers

When analyzing a backed-up `firmware.bin` (expected plain ARM Cortex-M3 / Thumb-2 image for `LPC1752`):

1. **Vector Table & Base Address Check (offsets `0x00..0x20`):**
   - Word 0 (`0x00`): Initial MSP — for `LPC1752`, should lie in main SRAM `0x10000000..0x10004000` (16 KB SRAM).
   - Word 1 (`0x04`): `Reset_Handler` (Thumb bit set, LSB = 1). Its upper bits reveal the exact Flash link base address (`0x00000000` if bare, or bootloader offset such as `0x00002000` / `0x00004000` if loaded by the `PS2000T` MSC bootloader).
   - Word 7 (`0x1C`): NXP Cortex-M vector checksum — 2's complement of the sum of words `0..6` (sum of words `0..7` modulo `2^32` equals `0`).
   - Offset `0x2FC`: NXP CRP word (`0x12345678` CRP1, `0x87654321` CRP2, `0x43218765` CRP3, `0x4E697370` NO_ISP; any other value = unprotected).
2. **String & Constant Anchors (verify image is unencrypted):**
   - Expect ASCII strings such as `"PS 2342-06B"`, `"V3.02 05.12.12"`, `"EA"`, `"39200120"`, or format tables for model classes (`0x0010` Single, `0x0018` Triple).
   - Expect protocol constants: `0x6400` (`25600`), `0x47` (Obj 71 Actual), `0x48` (Obj 72 Setpoints), `0x36` (Obj 54 Control), `0x32`/`0x33` (Set V/I), `0x26`/`0x27` (OVP/OCP), `0xFF` (Ack/Error response).
3. **Disassembly Setup (Ghidra):**
   - Processor: `ARM:LE:32:Cortex` (Thumb-2).
   - Load at the base address deduced from `Reset_Handler`.
   - Import NXP `LPC175x.svd` (or `LPC176x5x.svd`) via `SVD-Loader` so peripheral registers (`UART0/1/2`, `SSP0/1`, `USB`, `GPIO`, `TIM0..3`) resolve symbolically.
4. **Key Functions to Locate:**
   - USB CDC RX/TX dispatch → binary object handler switch (`0x00..0x48`) — check whether any **undocumented object IDs** exist in the switch table!
   - Front↔riser UART packet parser & serializer — compare framing with `UnifiedEngineering/EA-PS2000B-open-firmware`.
   - Current & voltage display/telemetry pipeline — determine whether the `−16` to `−22 mA` CH2 shortfall and `0.0000 A` floor originate in the front-panel firmware (truncation/deadband) or on the `LPC1315` riser board (ADC offset/clamping/hardware shunt amp).

---

## 6. Complete Reference Index

### 6.1 Local Files (Verified)

| Resource | Path | Notes |
|---|---|---|
| 2012 Triple Manual (exact match for `V3.02` era) | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\docs\20120522 PS2000 Manual.pdf` | §3 specs (`≤ 0.2%` V/I), §6 isolation/series, §7.1 firmware update |
| 2018 Triple Manual | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\docs\20180207 EA-PS_2000_B_Triple_Manual.pdf` | Adds 10 s EEPROM setpoint save; `≤ 0.2%` V/I |
| 2019 Triple Manual | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\docs\20191113 PS2000 Manual.pdf` | Widens current accuracy spec to **`≤ 0.3%` (`±18 mA`)** |
| 2014 Binary Programming Guide | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\docs\20140528_ps2000b_programming.pdf` | Binary telegrams, 25600 scaling, error codes |
| 2016 Binary Programming Guide | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\docs\20160606 ps2000b_programming.pdf` | Bilingual DE/EN protocol spec + embedded object list |
| Official Object List (DE/EN) | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\docs\object_list_ps2000b_de_en.pdf` | All 16 published objects (`0..72`) |
| Python Binary Driver | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\psu_ps2k_driver.py` | Complete working binary protocol implementation |
| TCP/SCPI-style Bridge | `C:\Users\andre\DevSpace\z-repo\eez\eez-ea-ps2k\psu_ps2k_bridge.py` | v1.1.0 command set expected by `ate-pdu-ext6ch` & EEZ Studio |
| ATE PDU EA Client | `C:\Users\andre\DevSpace\z-projects\ate-pdu-ext6ch\firmware\components\psu_ea\psu_ea.c` | Live consumer of `MEAS:STAT:BOTH?`, `SETP:BOTH?`, `PROT:BOTH?` |
| ATE PDU Common Ground Design | `C:\Users\andre\DevSpace\z-projects\ate-pdu-ext6ch\docs\common-ground-reference-design.md` | C-1 R4 star-bar wiring to EA Out1/Out2/Out3 |
| ATE PDU Ground Domain Review | `C:\Users\andre\DevSpace\z-projects\ate-pdu-ext6ch\docs\review\ina3221-ground-domains-review.html` | §7.2 PSU grounding, §10 open check #2 (EA USB GND vs Out−) |

### 6.2 Public / External Resources

| Resource | URL / Identifier | Relevance |
|---|---|---|
| UnifiedEngineering Open Firmware | https://github.com/UnifiedEngineering/EA-PS2000B-open-firmware | Primary open-source firmware (`ps2k-front` LPC1752 + `ps2k-riser` LPC1315), HT1621 LCD, `PS2000T` bootloader, UART ISP RAM-boot |
| KozhinovAlexander `eaps2000` | https://github.com/KozhinovAlexander/eaps2000 | Python binary protocol reference & CLI |
| Wittrup `EA-PS2000B` | https://github.com/wittrup/EA-PS2000B | Windows GUI, web dashboard, CSV logger |
| `th0mas-tt/EA_PS2342_10B_PowerSupplyControl` | GitHub (`th0mas-tt/EA_PS2342_10B_PowerSupplyControl`) | Triple-model control reference |
| NXP UM10360 (`LPC175x/6x` User Manual) | https://www.nxp.com (search `UM10360`) | Front-panel MCU (`LPC1752`) memory map, registers, USB, ISP, CRP |
| NXP UM10524 (`LPC1315/16/17/45/46/47` User Manual) [I] | https://www.nxp.com (search `UM10524`) | Riser MCU (`LPC1315`) UART ISP commands, ADC, PWM, EEPROM |
| CMSIS SVD Files (`cmsis-svd`) | https://github.com/cmsis-svd/cmsis-svd-data | Peripheral register definitions for Ghidra `SVD-Loader` |
| Ghidra SRE Suite | https://github.com/NationalSecurityAgency/ghidra | Disassembly & decompilation of ARM Cortex-M3 `firmware.bin` |
| EA / Tektronix Support | `ea1974@elektroautomatik.de` / https://www.tek.com | Official support contact (historically responsive to schematic/service inquiries with model + S/N) |
| EEVblog Forums | https://www.eevblog.com/forum/ (search `EA-PS 2042` / `PS 2000 B`) | Teardowns, repair notes, switching noise analysis, community schematics tips |
