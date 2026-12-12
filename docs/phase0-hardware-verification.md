# Phase 0 — Hardware, Bootloader & Isolation Verification

**Date:** 2026-12-12  
**Unit Under Test:** EA Elektro-Automatik **PS 2342-06B** (Triple), Article `39200120`, S/N `2818700657`, Stock FW `V3.02 05.12.12`

---

## 1. USB MSC Bootloader (`PS2000T`) & Stock Firmware Backup

- **Trigger verified:** Power OFF → connect Mini-USB → hold `Ch1 Preset` + `Ch1 On/Off` while powering ON. Both front LCDs remain blank and Windows enumerates a USB Mass Storage device.
- **USB Identity:** `VID_232E` (EA Elektro-Automatik), `PID_1012`, SCSI Inquiry `PS 8000 PB` `REV_1.02`.
- **Mounted FAT Volume:** Label `PS2000T`, capacity `36,864` bytes (`0x9000` = 36 KB), containing a single file `firmware.bin` (`36,864` bytes, synthetic timestamp `2008/01/11 13:49:58`).
- **Backup Verified:** Copied read-only to `backups/ps2342-06b_v3.02_stock.bin` (gitignored).
  - **Size:** `36,864` bytes (`0x9000`)
  - **SHA-256 (source & backup match):** `0DAEEC014DDD746D090F0ABEF60111E19570B40413E7685839924AF78DD3D699`
- **Recovery Verified:** After ejecting `PS2000T` and power-cycling normally (no buttons held), the PSU returned cleanly to stock `V3.02 05.12.12` operation.

### Stock Binary Header & MCU Fingerprint

| Field | Offset | Verified Value | Meaning |
|---|---|---|---|
| `Initial_MSP` | `0x00` | `0x10001898` | Main SRAM of NXP `LPC1752` (`0x10000000..0x10004000`, 16 KB) |
| `Reset_Handler` | `0x04` | `0x000021A1` | Thumb-2 entry; application Flash link base = **`0x00002000`** (8 KB bootloader in `0x00000000..0x00001FFF`) |
| `NXP_Checksum` | `0x1C` | `0x00000000` | Expected for relocated app image (NXP ROM checksum & `0x2FC` CRP word reside in the 8 KB bootloader at `0x00000000`) |
| Active IRQs (`0x3C..0xC0`) | `0x3C..0xC0` | `SysTick` (`0x2909`), `TIMER0` (`0x2A61`), `TIMER1` (`0x2A71`), `UART0` (`0x2A85`), `UART1` (`0x2BF5`), `EINT3` (`0x2681`), `USB` (`0x3091`) | Exact 33-IRQ `LPC175x` vector table (`IRQ0..32`, code starts at `0xC4`) |
| Used Flash / Tail | `0x0000..0x8FFF` | `34,304` bytes used (`0x0000..0x85FF`), `2,560` bytes `0xFF` tail | Plaintext unencrypted ARM Thumb-2 image (`6.389 bits/byte` entropy); `V3.02 05.12`, `PS2300`, `3920012` strings at `0xA3C7..0xA3F6` |

> **Hard Flash Constraint Observed:** On this Dec 2012 unit (`REV_1.02` bootloader), `PS2000T` exposes a **`36 KB` (`0x9000`)** application window (`0x00002000..0x0000AFFF`), which is **12 KB smaller** than the `48 KB` (`0xC000`) `MFlash64` size configured in `UnifiedEngineering/EA-PS2000B-open-firmware` (captured on a late-2018 `V3.06` unit). Any custom firmware flashed via `PS2000T` on this unit must stay within **`<= 36,864` bytes** (and Phase 1 must verify the exact `FLASH_CAL` address in `V3.02`).

---

## 2. Powered-Off DMM Continuity / Galvanic Isolation Check

Measured with the PSU powered OFF and mains unplugged, between **`EA USB shell/GND`** and each terminal:

| Measurement Path | Result | Conclusion |
|---|---|---|
| `EA USB GND` ↔ `Out1−` | **Open circuit** | Galvanically isolated |
| `EA USB GND` ↔ `Out2−` | **Open circuit** | Galvanically isolated |
| `EA USB GND` ↔ `Out3−` | **Open circuit** | Galvanically isolated |
| `EA USB GND` ↔ `PE` (chassis/earth) | **Open circuit** | Galvanically isolated |

**Implication:** The front-panel USB interface is galvanically isolated from all three DC outputs and from mains protective earth (`PE`), confirming safe ground-loop-free operation with the common-ground `ate-pdu-ext6ch` star bar and PC USB connections.

---

## 3. Reference Submodule Audit (`UnifiedEngineering/EA-PS2000B-open-firmware`)

Cloned as git submodule at `reference/EA-PS2000B-open-firmware` (HEAD `4b29e41`, 17 commits, GPLv3).

### Architecture & Targets
- **`ps2k-front` (NXP `LPC1752`, ARM Cortex-M3):**
  - Linked at `0x2000` (configured for `0xC000` in upstream `.cproject`; our unit is limited to `0x9000`), RAM `0x10000000` (`0x3000` app + `0x0800` USB stack at `0x10003000`).
  - Uses FreeRTOS + LPCOpen 2.10 + NXP USBD ROM/lib CDC VCP (currently echo-only stub).
  - Drives both HT1621-class segment LCDs via bit-banged SPI (`P1.1/1.4/1.8/1.9/1.10`), buttons/encoders on Port 0 & Port 2, Tracking LED on `P1.29`, and riser control via `UART0` (CH1, `P1.14` reset, `P1.15` ISP) and `UART1` (CH2, `P4.28` reset, `P4.29` ISP) at `500 kbps` (`8-N-1`).
  - Reads factory model/serial/article/nominal floats from front-panel flash at `FLASH_CAL` (`0xE000` on 2018 `V3.06` — verify exact address on Dec 2012 `V3.02` in Phase 1).
  - Embeds `ps2k-riser.bin` via `modulefw.s` (`.incbin`) and optionally loads it into riser SRAM via NXP UART ISP (`isputils.c`, `115200 baud`, uuencoded `W` + `G` commands) without touching riser flash.
  - **Bug noticed during audit:** `ps2k-front/src/gpiomap.h` line 116 has a misplaced parenthesis in `PORT1_DIR`: `_BV(SPI_RD_BIT | _BV(SPI_CS0_BIT) | ...)`.
- **`ps2k-riser` (NXP `LPC1315`, ARM Cortex-M3, 32 KB Flash / 8 KB SRAM):**
  - RAM-booted at `0x10000300` (size `0x1CE0`, stack top `0x10001FE0`, avoiding LPC1315 ISP/IAP RAM).
  - Reads factory EEPROM via IAP (`EE_ID_START = 0x01`, `EE_CAL_START = 0x26` holding 8× `{uint32_t gain, int32_t offset}` records, `EE_SETPOINT_START = 0x6E` holding `voltage`, `current`, `ovp`, `ocp`).
  - **High-value lead for Phase 1:** `powersupply.h` comments note that riser calibration objects `0x0C..0x14` correspond to undocumented PC USB objects (`pc obj 0x50..0x58`), and `ps2k-riser.c` applies `((gain * adc) >> 17) + offset` with negative values clamped to `0` (`if (tmp & 0x80000000) tmp = 0`). Phase 1 will verify whether stock `V3.02` exposes those objects and uses the same riser protocol/clamping.
- **Build Toolchain:** Upstream uses NXP MCUXpresso IDE 11.2.1 (`.project`/`.cproject`, no CLI `CMakeLists.txt` or `Makefile`). Phase 3 will establish a clean CLI `CMake` + `Ninja` + `arm-none-eabi-gcc` build.

### Compatibility Summary for Gate 0
- **Front-panel MCU & bootloader:** Verified compatible (`LPC1752`, `PS2000T`, `0x2000` app origin, `UART0`/`UART1`/`EINT3`/`USB` active IRQs).
- **Riser MCU (`LPC1315`) & UART protocol:** Highly likely compatible, **unverified on our Dec 2012 unit until Phase 1** confirms the `UART0`/`UART1` baud rate (`500 kbps`), packet framing (`0x16`/`0x17`/`0x82`), and ISP/reset GPIO pins in our backed-up `V3.02` binary.
- **Flash budget difference:** **Verified `36 KB` (`0x9000`)** on our `REV_1.02` bootloader vs `48 KB` (`0xC000`) in upstream `UnifiedEngineering`.
