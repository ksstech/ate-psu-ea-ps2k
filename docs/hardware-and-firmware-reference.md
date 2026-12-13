# EA-PS 2342-06B — Complete Hardware, Riser, Foundation & Bootloader Reference

**Date:** 2026-12-12  
**Target Bench Unit:** EA Elektro-Automatik **PS 2342-06B** (Triple), Article `39200120`, S/N `2818700657`, Stock FW `V3.02 05.12.12`  
**Related Docs:** `docs/phase0-hardware-verification.md`, `docs/phase1-static-analysis.md`, `docs/phase1b-mcu-v306-and-openfw-audit.md`, `docs/phase2-architecture-options.md`

---

## 1. Agreed Architectural Direction

1. **Direct Native SCPI-99 / IEEE 488.2 over USB CDC:** Replace the RPi5 bridge software (`psu_ps2k_bridge.py`) directly on the PSU. **Drop the legacy EA binary protocol** to remove unnecessary complexity, protocol auto-detection, and 50 ms telegram pacing overhead (saving `~1.5–2 KB` Flash).
2. **Code Foundation:** Build on **`UnifiedEngineering/EA-PS2000B-open-firmware` (`UE`, `4b29e41`, GPLv3)** using our stock `V3.02` disassembly strictly as a clean-room hardware/protocol verification reference.
3. **USB Identity:** Retain stock **`VID = 0x232E`**, **`PID = 0x0018`** (verified at `0x9F70` in `V3.02`; final choice deferred until needed), with a clearly modified firmware version string in `*IDN?` to distinguish custom firmware from stock.
4. **NVM Baseline:** Keep all factory NVM (`FLASH_CAL` at `0xE000` and riser `LPC1315` factory EEPROM) **100% read-only** during initial bring-up, sticking to `UE`'s baseline before introducing wear-limited user calibration/setpoint persistence.
5. **Safest Reversible Bring-Up:** Start with **Stage 3.1** (front-panel proof-of-life talking to stock risers, read-only diagnostics, verified rollback to `backups/ps2342-06b_v3.02_stock.bin`) before enabling custom RAM-booted risers in Stage 3.2.

---

## 2. Dual-Processor Hardware & Functional Comparison (`1× Front + 2× Risers`)

The Triple PS 2342-06B contains **3 microcontrollers** (`1×` front panel + `2×` isolated channel risers for `CH1`/`CH2`; Aux `CH3` 3–6 V is purely analog with no MCU):

| Attribute | **Front-Panel MCU (1×)** | **Channel Riser MCUs (2×: CH1 & CH2)** |
|---|---|---|
| **Part Number** | **NXP `LPC1752FBD80`** *(verified via `front-mcu.jpg` silkscreen + live IAP `cmd 54` Part ID `0x25001121`)* | **NXP `LPC1315`** *(live ISP Part ID `0x3A010523`; exact package LQFP48 vs HVQFN33 not visually verified on this chassis)* |
| **Core & Clock** | ARM Cortex-M3, up to **`100 MHz`** (`12 MHz` XTAL; `PS2000T` runs `48 MHz`; OpenFW runs `96 MHz`) | ARM Cortex-M3, up to **`72 MHz`** (**`12 MHz` internal IRC**; stock `V4.06` selects IRC at `0x0560`, OpenRiser uses IRC) |
| **Package** | LQFP80 (`52` GPIOs) | LQFP48 or HVQFN33 *(package unverified visually; `LPC1315` datasheet Table 2)* |
| **On-Chip Flash** | **`64 KB`** (`16 × 4 KB` sectors `0x0000..0xFFFF`) | **`32 KB`** (`8 × 4 KB` sectors, `256 B` page write; factory `V4.06` backed up in `backups/`, permanently running `OpenRiser` since Phase R4/R5 with `NO CRP` enforced) |
| **On-Chip SRAM** | **`16 KB`** main SRAM (`0x10000000..0x10003FFF`: `12 KB` app + `2 KB` USB buffer at `0x10003000` + `2 KB` spare; no AHB SRAM) | **`8 KB`** (`7,392` B / `0x1CE0` usable at `0x10000300..0x10001FDF` for RAM-booted code + data + stack; rest reserved by NXP ISP/IAP ROM) |
| **On-Chip EEPROM** | **None (`0 B`)** — NVM must use Flash IAP | **`2 KB`** hardware EEPROM via ROM IAP (`ee_id` at `0x01`, `ee_cal` 8× `{gain, offset}` at `0x26`, `ee_setpoint` at `0x6E`) |
| **USB Interface** | **USB 2.0 Full-Speed Device** (`12 Mbps`, DMA; runs `PS2000T` MSC bootloader & CDC VCP) | **None** |
| **ADC / Analog** | 6-ch 12-bit ADC *(unused on front board)* | **8-ch 12-bit ADC** (up to `500 kS/s`, oversampled 8192× → 16-bit in `UE`): `AD0` Ref, `AD1` Current, `AD5` Voltage, `AD6` Loopback, `AD7` Temp |
| **PWM / Timers** | 4× 32-bit timers, MCPWM (`SysTick` / delays) | 2× 16-bit + 2× 32-bit timers: **`CT32B1_MAT1` = Voltage PWM**, **`CT16B1_MAT0` = Current PWM** (stock **10-bit** `35.16 kHz` verified in Stage 2 §4.4 → OpenRiser **13-bit** `8.79 kHz`), `CT16B0_MAT0` = loopback |
| **Comms & I/O** | `UART0` → CH1 riser (`500 kbps` / `115200` ISP)<br>`UART1` → CH2 riser (`500 kbps` / `115200` ISP)<br>Bit-banged SPI (`P1.1/4/8/9/10`) → 2× HT1621 LCDs<br>`P1.14/15` (CH1) & `P4.28/29` (CH2) → Riser `RESET`/`ISP`<br>Port 0/2 `EINT3` → 4 rotary encoders + 9 buttons; `P1.29` → Tracking LED | `USART` → Front panel (`500 kbps` `8-N-1` normal; `115200` NXP UART ISP)<br>`PIO0_17` → Hardware Output Enable/Disable (active low)<br>`PIO0_9` → SWO trace |
| **Electrical Isolation** | **Galvanically isolated** from `Out1−`, `Out2−`, `Out3−`, and `PE` *(verified open circuit in Phase 0)* | **Floating** at each channel's own isolated output ground (`Out1−` / `Out2−`, rated to 300 V DC to PE) |
| **System Role** | Master HMI & Host Controller (LCDs, encoders/keys, USB SCPI, tracking, dynamic power limit, optional riser ISP RAM-boot) | Real-Time Analog Channel Controller (PWM setpoints, ADC readback & calibration, hardware output gate, real-time **OVP/OCP/OPP/OTP/CC**) |
| **Update / Rollback** | Flashed via `0xB000` updater (`tools/flash_front.py`) or `PS2000T` USB MSC (`<= 36,864` B); instant rollback via stock `V3.02` | Permanently flashed via `0xB000` updater (`tools/flash_riser.py`, `NO CRP`); rollback to stock `V4.06` uses `tools/flash_riser.py` with `backups/riser_ch{1,2}_flash_32k.bin` (`PS2000T` alone reverts only the front MCU) |

---

## 3. Complete `64 KB` `LPC1752` Flash Map & The `36 KB` `PS2000T` Window

| Flash Range | Sectors | Size | Current Use | Availability |
|---|---|---|---|---|
| `0x0000..0x1FFF` | 0–1 | **8 KB** | Factory `PS2000T` USB MSC Bootloader (`PS 8000 PB REV_1.02`, NXP AN10866) | **Keep untouched** — guarantees unbrickable chassis-closed USB recovery. |
| **`0x2000..0xAFFF`** | **2–10** | **36 KB** | **Virtual FAT12 `firmware.bin` (`36,864` B) hardcoded in `REV_1.02` bootloader** | **Direct USB drag-and-drop flashing (`PS2000T`).** |
| `0xB000..0xDFFF` | 11–13 | **12 KB** | Unexposed by `REV_1.02` FAT12 volume *(blank check planned in Stage 3.1)* | **100% accessible at runtime via IAP (`0x1FFF1FF1`)** for persistent calibration/setpoints/config — or even secondary code/riser blob via USB updater — **without ever touching Sectors 0–1.** |
| `0xE000..0xEFFF` | 14 | **4 KB** | Factory **`FLASH_CAL`** (`PS 2342-06B`, S/N, Article, `42 V / 6 A / 100 W`, display steps) | **Read-only — never erase** (archive read-only backup in Stage 3.1). |
| `0xF000..0xFFFF` | 15 | **4 KB** | Top 4 KB sector (unreferenced in `V3.02`) | Inspect read-only in Stage 3.1 before assuming free. |

---

## 4. Stock `V3.02` vs `UE` (`4b29e41`) Size & Feature Breakdown

### 4.1 Where Stock `V3.02`'s `34,304` Bytes Go vs `UE`'s `23,084` Bytes (`arm-none-eabi-gcc 14.2.1 -Os`)

| Subsystem | Stock `V3.02` (Measured) | `UE` `4b29e41` (Measured) | Delta / Missing in `UE` |
|---|---|---|---|
| **USB Host Protocol** | **`~3.6 KB`** (`0x3E50..0x4C90`, 16 doc + 22 service objs) | **`~0.3 KB`** (`usb.c` echo stub) | No SCPI / no binary protocol yet |
| **Front-Panel HMI & Menus** | **`~13.5 KB`** (`0x64EC..0x9990`, 7 modes + LCD + alarms) | **`~1.7 KB`** (`ui.c` `1.0 KB` + `display.c` `0.7 KB`) | Missing: OVP/OCP menu, alarm latch/ack UI, Remote/Local lock, Fine/Coarse push toggle, key debounce, error/comm-loss UI |
| **Riser Comms & Object Queue** | **`~6.2 KB`** (`0x4C90..0x64EC`, 23-obj queue, retries) | **`~1.2 KB`** (`powersupply.c`) | Missing: Riser `Set` writes (OVP/OCP/Cal), retries, IRQ UART ring buffers, comm-loss failsafe |
| **Front-Panel NVM / IAP** | **`~1.2 KB`** (`0x39AC..0x3E50`) | **`0 B`** (read-only `0xE000`) | No front-panel IAP persistence |
| **USB Stack + Drivers + Soft-Float + Runtime** | **`~9.8 KB`** (`0x2000..0x39AC` + `0x9990..0xA600`) | **`~8.8 KB`** (`4.8 KB` `libusbd` + LPCOpen + `libgcc`) | Equivalent |
| **New in `UE` (absent in `V3.02`)** | `0 B` | **`+11.0 KB`** (`6.2 KB` FreeRTOS + `2.9 KB` `ps2k-riser.bin` + `1.9 KB` `isputils.c`) | RTOS + embedded riser + UART ISP RAM-loader |
| **Total Flash Used** | **`34,304 B`** (`2.5 KB` free) | **`23,084 B`** (`13.8 KB` free; **`~16.8 KB` bare-metal / `~20 KB` free**) | — |

### 4.2 Foundation Trade-Off: `UE` vs Decompiled Stock `V3.02`

- **Why `UE` wins decisively as our code foundation:**
  1. **GPLv3 open-source C** (~1,500 lines across front + riser), already compiling cleanly with `arm-none-eabi-gcc 14.2.1`.
  2. **Includes `ps2k-riser` (`LPC1315`) + ISP RAM-loader:** Stock `V3.02` dump contains **zero riser code**, so decompiling `V3.02` still cannot solve CH2's `0..22 mA` riser-side clamping or 11-bit PWM steps.
  3. **Flash headroom:** Stock `V3.02` is `93%` full (`2,560` B spare — cannot fit SCPI + riser); `UE` has `13.8–20 KB` spare inside the `36 KB` `PS2000T` window.
  4. **Maintainability:** Reconstructing 127+ ARMCC-optimized symbol-less functions (`34.3 KB`) into bug-free GCC C is brittle and cannot be open-sourced due to EA copyright.
- **Role of Stock `V3.02` Disassembly:** Clean-room hardware & protocol verification spec (already gave us exact USB `VID=0x232E / PID=0x0018` at `0x9F70`, `FLASH_CAL` at `0xE000`, `12 MHz` XTAL, 1-to-1 GPIO pinout, `PS2000T` jump-to-`0x2000` vector quirk, and 23-entry riser object map `0x00..0x16`).

### 4.3 Front-Panel Runtime: FreeRTOS vs Bare-Metal Superloop

| Aspect | **Trimmed FreeRTOS** (`configUSE_TIMERS=0`, `heap=5 KB`) | **Bare-Metal Superloop** (`1 ms SysTick` + ISRs) |
|---|---|---|
| **Flash Overhead** | `~5.2 KB` (`~31–33 KB` projected final with SCPI + riser; `3–5 KB` spare in `36 KB`) | **`0 B`** (`~25–27 KB` projected final; **`9–11 KB` spare in `36 KB`**) |
| **SRAM Overhead (of `12 KB` app SRAM)** | `~5.5–6.5 KB` (per-task stacks; stack-overflow hazard with string/float formatting) | **`~2.0–2.5 KB`** (single shared main stack, `> 9.5 KB` free) |
| **Real-Time Behavior** | Priority preemption (`ui` > `ps` / `usb`); linear `vTaskDelay` code | All critical I/O is already ISR-driven (`EINT3`, `USB`, `UART0/1`) or on bare-metal risers; matches stock `V3.02` |
| **Upstream `UE` Alignment** | Closest to upstream `UE` for Stage 3.1 | Minimal refactor (~350 lines in `ui.c`/`powersupply.c`/`usb.c`) |

---

## 5. Riser Firmware Options Comparison (Stock Flash vs Custom RAM-Boot)

| Functional Area | **Option 1: Stock Factory Riser** (boots from `LPC1315` Flash) | **Option 2: Custom RAM-Booted Riser** (`ps2k-riser` in `LPC1315` SRAM via UART ISP) |
|---|---|---|
| **CH2 `0.0000 A` Clamping (`0..22 mA`) & Offset** | **Cannot fix non-destructively:** Stock riser clamps negative post-offset current to `0x0000` before UART TX. Writing stock cal objects `0x0C..0x14` directly overwrites factory EEPROM (destructive unless backed up). | **100% solved non-destructively:** Applies user offset/gain (+ optional low-current trim) in RAM **before** clamping, and exposes raw un-clamped 16-bit ADC counts (`V`, `I`, `Temp`, `Ref`) for DMM calibration. |
| **PWM Setpoint Resolution** | **10-bit (`1,024` steps, `35.16 kHz`, verified in Stage 2 §4.4):** `~46.5 mV/step` (`42 V`), coarse staircase mismatch. | **13-bit default (`8,192` steps, `8.79 kHz`, selectable 10/12/13/14-bit):** monotonic `10 mV` steps using existing factory 14-bit cal scale. |
| **ADC Readback & Diagnostics** | Fixed `0..25600` (`1/256%`) `0x17` packets; opaque filtering. | **8192× burst oversampling** (16-bit, ~11 Hz across `Ref`/`I`/`V`/`Loop`/`Temp`), optional `AD_REF` compensation, plus raw ADC & temperature readback for SCPI `MEAS:TEMP?` / `CAL:*`. |
| **Safety Protections (`OVP`/`OCP`/`OPP`/`OTP`/`CC`)** | **Complete & factory-verified today.** | **Must be implemented & bench-verified:** Upstream `UE` lacks OVP/OCP trips, OTP hysteresis/latch, and UART comm-loss watchdog failsafe (`PIO0_17` off if front panel stalls). |
| **NVM & Factory Safety** | Uses `LPC1315` `2 KB` EEPROM directly (`0x01`, `0x26`, `0x6E`). | **100% read-only on factory riser EEPROM (`0x00..0x7F`).** Since Phase R4/R5, `OpenRiser` lives in `LPC1315` Flash (`NO CRP` enforced) and user cal/limits are pushed from front Sector 15 NVM at boot. |
| **Front Flash & Boot Cost** | `0 B` embedded; `~310 ms` reset release. | `0 B` embedded in front Flash (retired legacy RAM-boot in Phase R5); `< 360 ms` direct Flash boot. |
| **Rollback** | Instant (`PS2000T`). | **1-command rollback** via `tools/flash_riser.py` (`backups/riser_ch{1,2}_flash_32k.bin`) + `tools/flash_front.py` (`backups/ps2342-06b_v3.02_stock.bin`). |

---

## 6. Bootloader Inspection & Modification Feasibility / Risk Analysis

### 6.1 Read-Only Flash Inspection in Stage 3.1 (Safe & Recommended)
Including a read-only diagnostic command in our Stage 3.1 proof-of-life firmware (`DIAG:INFO?` / `DIAG:DUMP <addr> <len>`) is **100% safe and non-destructive** (on `LPC1752`, CPU data-bus reads of on-chip Flash are always allowed regardless of CRP). In Stage 3.1 this immediately verifies:
1. **Exact Silicon Part ID** via IAP `cmd 54` (live verified **`0x25001121` = `LPC1752`** 64 KB/16 KB; `0x25011722` = `LPC1754`, `0x25013F37` = `LPC1758` per NXP UM10360 [I]).
2. **CRP Word at `0x000002FC`** (`NONE` vs `CRP1`/`CRP2`/`CRP3` — strictly informational; we will **never** bypass CRP if enabled).
3. **Full Read-Only Archival Backups** (stored in gitignored `backups/`):
   - `FLASH_CAL` (`0xE000..0xEFFF`, 4 KB) — preserves this unit's unique factory identity/step tables.
   - Blank verification of Sectors 11–13 (`0xB000..0xDFFF`, 12 KB) and Sector 15 (`0xF000..0xFFFF`, 4 KB).
   - Factory `PS2000T` Bootloader (`0x0000..0x1FFF`, 8 KB) — confirms exact jump-to-`0x2000` mechanics and `36 KB` FAT12 size table.
   - Both stock risers' factory identity & calibration (`0x00`, `0x01`, `0x02`, `0x0C..0x14`, `0x15` via UART `0x82`).

### 6.2 Modifying & Reflashing the Factory Bootloader (Sectors 0–1, `0x0000..0x1FFF`) — **Strongly Discouraged**

| Factor | Assessment |
|---|---|
| **Brick Risk** | **CRITICAL / HIGH.** `LPC1752` has a **single Flash bank** with **no dual-bank bootloader fail-safe**. Erasing Sector 0 (`0x0000..0x0FFF`) via IAP removes the NXP vector table, checksum (`0x001C`), CRP word (`0x02FC`), and `PS2000T` USB MSC recovery code simultaneously. Any power cut, watchdog/IRQ glitch, wrong `0x001C` checksum, or bug in a patched bootloader **permanently bricks USB recovery**, forcing chassis disassembly (mains hazard) + soldering/connecting an external SWD/UART ISP programmer to `X401` — and an erroneous write to `0x02FC` (`CRP3 = 0x43218765`) permanently locks the chip even against SWD/ISP. |
| **Actual Need for >36 KB Code** | **None currently.** With legacy EA binary dropped, our complete bare-metal firmware (full HMI + SCPI-99 + calibration + embedded `ps2k-riser.bin`) projects to **`~25–27 KB`**, leaving **`9–11 KB` free** inside the untouched `36,864` B `PS2000T` window. |
| **Zero-Risk Alternative If >36 KB Is Ever Needed** | **Never erase Sectors 0–1 (`0x0000..0x1FFF`)!** Instead, use LPC1752 IAP from our app at `0x2000` to write **Sectors 11–13 (`0xB000..0xDFFF`, `12 KB`)** over USB/SCPI — either for persistent calibration/config data, for storing the `~4 KB` `ps2k-riser.bin` blob outside the `36 KB` window, or as a 2nd-stage app extension. That unlocks the **full `48 KB` (`0x2000..0xDFFF`)** with **0% risk to `PS2000T` recovery**! |
