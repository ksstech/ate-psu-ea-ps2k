# Phase 2 — Architecture Decision Gate

**Date:** 2026-12-12  
**Hard Constraints Verified in Phases 0–1:**
1. **`PS2000T` (`REV_1.02`) Application Flash Window:** **`36,864` bytes (`0x9000`)** at `0x00002000..0x0000AFFF` (physical `LPC1752` has 64 KB Flash with `12 KB` unexposed in `0xB000..0xDFFF` and `FLASH_CAL` at `0xE000`).
2. **`LPC1752` SRAM:** **`16,384` bytes (`0x4000`)** total (`12 KB` app SRAM `0x10000000..0x10002FFF` + `2 KB` USB stack buffer at `0x10003000..0x100037FF` + `2 KB` spare/stack `0x10003800..0x10003FFF`).
3. **Bootloader Vector Quirk:** `PS2000T` jumps to `0x2000 | 1` as Thumb code (`&_vStackTop` at `0x2000`, `0xF018F8DF` `ldr.w pc, [pc, #24]` at `0x2004`, `ResetISR` at `0x2020`).
4. **Riser-Side Clamping Proven:** Stock `V3.02` front-panel passes riser `0x17` `Vact`/`Iact` straight to USB Object `0x47`. Fixing CH2's `0.0000 A` zero-clamping (`0..22 mA`) **requires custom riser firmware** (non-destructive RAM-boot via NXP UART ISP into `LPC1315` SRAM `0x10000300..0x10001FDF`, `7,392` B limit).

---

## 1. Architecture Options Comparison

| Dimension | **Option A1:** Fork `UnifiedEngineering` (Trimmed FreeRTOS + RAM-Boot Riser) | **Option A2 (Recommended):** Fork `UnifiedEngineering` Drivers onto Bare-Metal Superloop + RAM-Boot Riser | **Option B:** Targeted Binary Patch of Stock `V3.02` | **Option C:** Hybrid Staged Rollout (Front-Only on Stock Riser → Enable RAM-Boot Riser) |
|---|---|---|---|---|
| **Measured Baseline Flash (`ps2k-front.bin`)** | `23,084` B (trimmed FreeRTOS: ~`21.5 KB`) | **~`16,850` B** (drops `6.2 KB` FreeRTOS kernel) | `34,304` B (`2,560` B spare) | Same as A2 (~`14 KB` Stage 1 → ~`25 KB` Stage 2) |
| **Projected Final Flash (w/ SCPI + Legacy Binary + Riser + Cal)** | ~`31–34 KB` (`2.8–5.8 KB` margin in `36 KB`) | **~`24–27 KB` (`9–12 KB` margin in `36 KB`!)** | Cannot fit SCPI (`2.5 KB` spare) | **~`24–27 KB`** (fits `36 KB` with `> 9 KB` spare) |
| **App SRAM Usage (of `12 KB` + `2 KB` spare)** | ~`5–6 KB` (after trimming `heap_4` from `10 KB` to `4 KB`, still risks per-task stack overflows) | **~`2.0–2.5 KB`** (single main stack, `> 9.5 KB` SRAM free, zero stack-sizing risk!) | `6.3 KB` (fixed) | **~`2.0–2.5 KB`** |
| **Fixes CH2 `0..22 mA` Zero-Clamping?** | **Yes** (custom riser applies user cal before clamping + exposes raw ADC) | **Yes** (identical custom `ps2k-riser`) | **No** (clamping is in riser, not front `V3.02`) | Stage 1: No (validates front HMI/USB/SCPI first). **Stage 2: Yes!** |
| **High-Res 14-bit PWM Setpoints?** | **Yes** | **Yes** | **No** | Stage 1: No → **Stage 2: Yes** |
| **Native SCPI + Legacy EA Binary Coexistence?** | Yes (tight Flash margin) | **Yes** (plenty of Flash & RAM for both + auto-detect) | **No** | **Yes** |
| **Safety & Determinism (OVP/OCP/OPP/OTP)** | Good, but RTOS task priorities & mutexes add complexity | **Highest:** deterministic 1 ms SysTick + IRQ-driven UART/USB/GPIO (same proven model as stock `V3.02`) | Stock safety preserved | **Highest — safest bring-up:** Stage 1 keeps stock riser safety while verifying front HMI/USB/SCPI; Stage 2 enables bench-tested custom riser |
| **Non-Volatile Storage (Setpoints, OVP/OCP, User Cal)** | Riser EEPROM +/or LPC1752 IAP Sectors 11–13 (`0xB000..0xDFFF`) | **LPC1752 IAP Sectors 11–13 (`12 KB` wear-leveled CRC32 log) + optional riser EEPROM** — never modifies factory riser EEPROM or `FLASH_CAL` (`0xE000`)! | None without service mode | Same — factory riser EEPROM & `FLASH_CAL` stay **100% untouched** |
| **Rollback Guarantee** | **100% instant** via `PS2000T` (`backups/ps2342-06b_v3.02_stock.bin`) | **100% instant** via `PS2000T` (riser flash & factory EEPROM never modified!) | Instant via `PS2000T` | **100% instant** at every stage |

---

## 2. Recommendation: **Option A2 Delivered via Option C Staged Bring-Up**

Adopt **Option A2** (reuse `UnifiedEngineering`'s verified hardware drivers — `display`, `keypad`, `powersupply`, `isputils`, `libusbd_175x_6x_lib.a`, and `ps2k-riser` — on a clean **bare-metal SysTick + IRQ superloop** with a reproducible `CMake + Ninja + arm-none-eabi-gcc` build) and execute it in **two safe bench stages (Option C)**:

### Why Bare-Metal (`A2`) Beats FreeRTOS (`A1`) on `LPC1752`
1. **Huge Flash & SRAM headroom under `36 KB` / `16 KB`:** Saves **`~6.2 KB` Flash** and **`~10 KB` SRAM** compared to upstream's FreeRTOS setup — guaranteeing both **full SCPI-99 / IEEE 488.2** AND **full Legacy EA Binary (`0x00..0x48`)** coexist effortlessly inside the `36,864`-byte `REV_1.02` `PS2000T` limit with ~`10 KB` to spare.
2. **Simpler, safer concurrency:** The front panel has only 4 lightweight activities (USB CDC RX/TX, UART0/1 500 kbps polling, 20 Hz LCD/UI update, debounced encoder/key scan). A 1 ms SysTick + IRQ ring buffers eliminates RTOS heap fragmentation, stack-overflow traps, and mutex deadlocks — matching stock `V3.02`'s own bare-metal architecture.
3. **Zero factory NVM risk:** Store all user calibration (`V`/`I` zero, gain, low-current piecewise trim), protocol mode, and power-on setpoints in a **CRC32 wear-leveled Flash log inside LPC1752 Sectors 11–13 (`0xB000..0xDFFF`)** (after verifying blank at runtime in Stage 1), and push the active calibration coefficients to RAM-booted risers at every boot. **Neither factory riser EEPROM nor `FLASH_CAL` (`0xE000`) is ever written!** Restoring `ps2342-06b_v3.02_stock.bin` returns the PSU to 100.0% factory state.

### Staged Bring-Up Roadmap (Phase 3 → Phase 4 → Phase 5)
1. **Stage 3.1 (Front-Only on Stock Riser — Lowest Risk):**
   - Reproducible `CMake + Ninja + arm-none-eabi-gcc` build generating `ps2k-front.bin` with automated `<= 36,864` B size guard and bootloader vector verification.
   - Verify on live PSU: `PS2000T` boot, `FLASH_CAL` readout (`42 V / 6 A / 100 W`), LPC1752 IAP `Read Part ID` & Sectors 11–13 blank check, fixed HT1621 LCD (`PORT1_DIR` bug fixed, accurate rounding), debounced keys + accelerated encoders, `UART0`/`UART1` talking to **stock risers** (`0x16`/`0x17`/`0x82`), USB CDC VCP alive, and **verify clean rollback to stock `V3.02`**.
2. **Stage 3.2 (Non-Destructive RAM-Booted `ps2k-riser` + Complete Protections):**
   - First probe `LPC1315` UART ISP `J` (Read Part ID) with strict timeouts to verify exact Dec 2012 riser silicon.
   - Enable RAM-booted `ps2k-riser` with: 14-bit PWM, 8192× oversampled ADC, **complete hardware+firmware OVP, OCP, OPP, latched OTP (with hysteresis), and CC detection**, raw un-clamped ADC query object, and **pre-clamp user calibration** (`V`/`I` zero + gain + low-current trim).
   - Bench-verify every protection trip (OVP, OCP, OPP, CC, OTP, UART comm-loss failsafe) before proceeding.
3. **Stage 4 (Native SCPI-99 + Auto-Detected Legacy EA Binary):**
   - Implement low-RAM SCPI-99 / IEEE 488.2 parser + guarded `CALibration:*` subsystem + fast PDU queries (`MEAS:BOTH?`, `MEAS:STAT:BOTH?`) + transparent frame auto-detection (`SCPI` ASCII lines vs `BINARY` EA telegrams `0x00..0x48` with working remote tracking!).
   - Keep `ate-pdu-ext6ch` + `eez-ea-ps2k` working out of the box, with direct USB SCPI ready for migration.
4. **Stage 5 (Full Bench Calibration & Stress Validation):**
   - Calibrate CH1 & CH2 against Keysight 34465A (`0 mA`, `5 mA`, `22 mA`, `100 mA`, `1 A`, `3 A`, `5 A`, `5..40 V`), verify OVP/OCP/OTP/short-circuit/USB-reconnect/power-cycle restore, and verify clean rollback.

---

### Decisions Recorded & Next Steps at Gate 2

See full detailed comparisons and bootloader risk analysis in [docs/hardware-and-firmware-reference.md](hardware-and-firmware-reference.md).

1. **Protocol scope decided:** **Direct native SCPI-99 over USB CDC only** — drop legacy EA binary protocol to simplify architecture and save `~1.5–2 KB` Flash.
2. **Foundation decided:** **`UnifiedEngineering/EA-PS2000B-open-firmware` (`UE`)** as code base (using stock `V3.02` disassembly as hardware/protocol spec), starting with **Stage 3.1** (stock risers, read-only NVM, stock `0x232E:0x0018` VID/PID with modified version string, read-only diagnostics + rollback verification).
3. **Bootloader policy recommended:** Read-only archival inspection of `0x0000..0x1FFF` / `0xB000..0xFFFF` in Stage 3.1 is safe, **never erase/reprogram Sectors 0–1** (high brick risk; `0xB000..0xDFFF` IAP provides safe access to all 48 KB if ever needed).
4. **Remaining choice before Stage 3.1 scaffold:** Confirm **bare-metal superloop** (recommended, `~9–11 KB` Flash headroom + `> 9.5 KB` SRAM free) vs **trimmed FreeRTOS** (`~3–5 KB` Flash headroom).
