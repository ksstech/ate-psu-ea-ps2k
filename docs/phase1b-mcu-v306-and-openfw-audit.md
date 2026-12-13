# MCU Capacity Verification, `V3.06` Firmware Search & Open-Firmware Source Audit

**Date:** 2026-12-12  
**Target Unit:** EA-PS 2342-06B, Article `39200120`, S/N `2818700657`, Stock FW `V3.02 05.12.12`  
**Audited Open-Source Codebase:** `reference/EA-PS2000B-open-firmware` (`UnifiedEngineering`, HEAD `4b29e41`, GPLv3)

---

## 1. Front-Panel & Riser MCU Verification — Actual Flash/SRAM Capacity

### 1.1 Front-Panel MCU: NXP `LPC1752FBD80` (`64 KB` Flash / `16 KB` SRAM)

- **Physical part verified:** `reference/EA-PS2000B-open-firmware/images/front-mcu.jpg` clearly shows IC `V1` marked **`NXP LPC1752FBD80`** (LQFP80) next to `12.000 MHz` crystal `X400` and two `HC244` buffers.
- **Confirmed on our Dec 2012 `V3.02` binary:**
  - `Initial_MSP = 0x10001898` (inside `LPC1752` 16 KB main SRAM `0x10000000..0x10003FFF`; note `LPC1752` has no AHB SRAM banks).
  - Exact 33-IRQ `LPC175x` vector table (`IRQ0..32`), `12 MHz` crystal (`0x2A58`), `FLASH_CAL` at **`0x0000E000`** (Sector 14, second-to-last 4 KB sector of a 64 KB Flash part).
  - IAP sector lookup at `0x271C` implements standard NXP `LPC175x/6x` mapping (`addr >> 12` for 4 KB sectors 0–15, `14 + (addr >> 15)` for 32 KB sectors 16+).
  - **Runtime verification without opening chassis:** Live IAP `Read Part ID` (`cmd 54` at `0x1FFF1FF1`) confirmed **`0x25001121` = `LPC1752`** (64 KB/16 KB; `0x25011722` = `LPC1754`, `0x25013F37` = `LPC1758` per UM10360 [I]) and verified Sectors 11–13 & 15 blank.

### 1.2 Why `PS2000T` Exposed Only `36,864` Bytes (`36 KB`) on a `64 KB` MCU

The physical `LPC1752` has **64 KB Flash** (16 × 4 KB sectors), mapped as follows on our Dec 2012 unit:

| Flash Range | LPC1752 Sectors | Size | Purpose / Status |
|---|---|---|---|
| `0x0000..0x1FFF` | Sectors 0–1 | **8 KB** | `PS2000T` USB MSC Bootloader (`PS 8000 PB REV_1.02`, NXP AN10866 style) |
| `0x2000..0xAFFF` | Sectors 2–10 | **36 KB** | **Application window exposed as `D:\firmware.bin` (`36,864` B) by `REV_1.02` bootloader** |
| `0xB000..0xDFFF` | Sectors 11–13 | **12 KB** | **Physically present in `LPC1752`, not exposed by `REV_1.02` FAT12 volume.** Candidate for IAP-managed non-volatile user calibration / setpoints / config! |
| `0xE000..0xEFFF` | Sector 14 | **4 KB** | **`FLASH_CAL`** (factory model, S/N, article, nominal V/I/P, display steps — **never erase**) |
| `0xF000..0xFFFF` | Sector 15 | **4 KB** | Top 4 KB sector (unreferenced in `V3.02`; inspect via firmware before assuming free) |

**Key takeaway:** The MCU **does** have 64 KB Flash (48 KB between bootloader and `FLASH_CAL`), **but** any firmware installed via the non-destructive `PS2000T` drag-and-drop bootloader on this `REV_1.02` unit **must be `<= 36,864` bytes** because the bootloader hardcodes the synthetic FAT12 volume capacity to `36,864` bytes. (As proven in §4 below, `36 KB` is more than enough — even full `UnifiedEngineering` + FreeRTOS + USBD + embedded riser compiles to only **`23,084` bytes**, leaving **`13.5–20 KB`** free!)

### 1.3 Riser MCUs: NXP `LPC1315` (`32 KB` Flash / `8 KB` SRAM / `2 KB` EEPROM)
- Each channel riser (`PS2000_LT/05`) uses an `LPC1315` (confirmed on 2018 hardware; Phase 3 Stage 2 will verify ISP `Read Part ID` on our Dec 2012 risers over `UART0`/`UART1` before running RAM-booted code).
- *(Historical note — superseded by Phase R4/R5 Flash-boot; legacy RAM-boot target retired in L13.)* Available SRAM for UART ISP RAM-boot was `0x10000300..0x10001EFF` (avoiding ISP RAM); permanent `OpenRiser` now executes from `LPC1315` internal Flash (`0x0000..0x7FFF`).

---

## 2. Exhaustive Search for Stock `V3.06` (Gen 1 Blue-LCD) Firmware

Every public archive and community source was searched:

| Source Searched | Result | Verified Notes |
|---|---|---|
| **GitHub** (API repo search across all 13 `PS2000B`/`PS2342`/`PS2384` repos + `UnifiedEngineering` issues/PRs/forks) | **Not found** | Sole fork `eldarmahmudov/EA-PS2000B-open-firmware` has **0 commits** beyond `4b29e41`. Issue #1 (`ammaree`) confirms `V3.06` was never uploaded and EA dropped legacy pre-2020 PS 2000 B support after *EA Power Control* v2.20. |
| **Wayback Machine — `elektroautomatik.de/de/firmwares.html` (2018-06-12)** | **Not hosted standalone** | Page listed `psb9000`, `ps9000`, `psi9000`, `ps5000`, `elr5000`, `elr9000`, `ps8000`, `psi8000`, `el3000`, `el9000`, plus `firmware_updates.upd` — **no standalone `PS 2000 B` entry**. |
| **Wayback Machine — `firmware_updates.upd` (2018-04-12)** | **Encrypted + predates `V3.06`** | First 256 B verified `PK\x03\x04` with WinZip AES-256 encryption (`method=99`, `AE\x03`, entry `96230054_FW-RP-FPGA_V1.6.0.bit`); archive is encrypted for *EA Power Control* and predates Dec 2018 `V3.06` (per project guardrails, no decryption/bypass attempted). |
| **Wayback Machine — `elektroautomatik.com` (`easyps2000`, `ea-power-control`, `ps2000b-soft.html`)** | **Installers not archived** | Pages linked `/wp-content/uploads/EasyPS2000_Software.zip` and `/wp-content/uploads/EA_Power_Control.zip`, but Wayback has `0` snapshots of those `.zip` blobs. |
| **Tektronix / EA Portal (`tek.com`)** | **Gated / Current release only** | Current *EA Power Control* (`>= v2.20`) dropped pre-2020 non-TFT PS 2000 B firmware; legacy `EasyPS2000-CD` / `EA-PC v2.18–2.19` require login + direct EA/Tektronix support ticket. |
| **EEVblog, Mikrocontroller.net, Elektrotanya, Internet Archive (`archive.org`)** | **Not found** | `archive.org` item search returned `0` items; forums confirm EA supplies legacy `.bin` only via direct support ticket. |

**Engineering conclusion:** Even if a Gen 1 `V3.06` (`27.12.18`) binary were obtained via Tektronix support, Werner Johansson verified directly on his `V3.06` hardware that **`V3.06` still lacks SCPI, still lacks user calibration, and still suffers from sluggish buttons, missing encoder acceleration, coarse 10-bit PWM setpoint mismatch (verified 10-bit in Stage 2 §4.4), and trailing-digit truncation.** Not having `V3.06` does **not** block or degrade our custom open-source firmware effort in any way.

---

## 3. Complete Source-Code Audit of `UnifiedEngineering/EA-PS2000B-open-firmware` (`4b29e41`)

### 3.1 Critical Bootloader Quirk Verified Across Both Stock `V3.02` & `UnifiedEngineering`

In `ps2k-front/src/cr_startup_lpc175x_6x.c` (lines 66–88), Werner documented that the EA `PS2000T` bootloader **jumps directly to `0x00002000 | 1` as Thumb code** instead of reading `*(uint32_t*)0x2004`:
- **Cross-verified against our `V3.02` binary:** All 49 words in `0x2000..0x20C3` of stock `V3.02` decode as harmless `movs`/`adds`/`asrs` instructions (`0x00002xxx`/`0x00003xxx`) that slide straight into `0x20C4: bl 0x20cc` (`__scatterload`).
- **Required startup layout for our custom firmware:**
  - `0x2000`: `&_vStackTop` (must be in `0x10002000..0x10003FFF` so its two halfwords decode as harmless `movs`/`adds` + `asrs`!)
  - `0x2004`: `0xF018F8DF` (`ldr.w pc, [pc, #24]` → loads `ResetISR` from `0x2020` and branches directly!)
  - `0x2020`: `ResetISR` (slot 8, normally reserved!)
  - `ResetISR` must also set `SCB->VTOR = 0x00002000` and `__set_MSP((uint32_t)&_vStackTop)` explicitly.

### 3.2 Module-by-Module Audit & Bugs Found

| File | What Works | Bugs / Missing Pieces Found |
|---|---|---|
| `ps2k-front/src/gpiomap.h` | Complete verified 1-to-1 pinout for Ports 0, 1, 2, 4. | **Bug (line 116):** `PORT1_DIR` has a misplaced parenthesis: `_BV(SPI_RD_BIT | _BV(SPI_CS0_BIT) | ...)` causing undefined shift `>= 32`. Must be fixed to `_BV(SPI_RD_BIT) | _BV(SPI_CS0_BIT) | ...`. |
| `ps2k-front/src/sysinit.c` | `12 MHz` XTAL → `100 MHz` PLL, UART0/1 + USB pinmux. | `SETUP_VTOR` is `#ifdef`'d — ensure `SCB->VTOR = 0x2000` is ALWAYS set unconditionally. Note `FreeRTOSConfig.h` says `96 MHz` while `sysinit.c` sets `100 MHz` (`FLASHTIM_100MHZ_CPU`) — align clock math (`SystemCoreClock`). |
| `ps2k-front/src/display.c` | Clean HT1621 bit-banged SPI driver (`150 kbps`), full segment map for all 8 digits + all glyphs (`OVP`, `OCP`, `OT`, `CC`, `CV`, `Remote`, `Lock`, `Preset`, `Fine`, `V/C`). | Uses busy-wait `StopWatch_DelayUs(7)` (~1.3 ms per display update — totally fine at 20 Hz UI rate). |
| `ps2k-front/src/keypad.c` | `EINT3` Port 0/2 quadrature decoder for all 4 encoders + 9 keys. | **No key debounce** (raw edge capture in ISR, line 127). Needs timer-based debounce (e.g. 20–30 ms state integrator) and encoder-pushbutton fine/coarse toggle support. |
| `ps2k-front/src/ui.c` | Encoder acceleration (`×10`, `×50`), dynamic power limiting, preset display, tracking mode. | **Bug (line 221–226):** Missing `break;` in `case DISP_STATUS:` falls through to `default:`. **Missing:** OVP/OCP menu & alarm display, Remote lock handling (`GLYPH_REMOTE`), fine/coarse step toggle via encoder push, proper tracking/output sync without `lastonoff` hack. |
| `ps2k-front/src/powersupply.c` | Reads `FLASH_CAL` at `0xE000`, `500 kbps` UART0/1, `0x16` TX / `0x17` RX / `0x82` Get `0x09`/`0x0A`. | Polls UART in `vTaskDelay(1)` loop instead of IRQ ring buffers; **no Set object support** (OVP/OCP/Cal); no comm-loss timeout safety shutdown; no mutex/synchronization with USB remote control. |
| `ps2k-front/src/isputils.c` | Working NXP UART ISP RAM-loader (`115200 baud`, uuencode, `U 23130`, `W`, `G`, back to `500 kbps`). | **Infinite `while (num < N)` loops with zero timeouts!** If a riser fails to answer ISP, front panel hangs forever with blank LCDs. Must add strict timeouts + `J` (Read Part ID) check + graceful fallback/error display. |
| `ps2k-front/src/usb.c`, `cdc_vcom.c`, `cdc_desc.c` | Working NXP USBD CDC ACM (`libusbd_175x_6x_lib.a`, only `4.8 KB` Flash!). | **Echo stub only** (no SCPI, no EA binary); `cdc_desc.c` uses NXP example VID/PID `0x1FC9:0x0083` (`"WJ!"`, `"VCOM Meck"`). Also `vcom_write()` drops data if `VCOM_TX_BUSY` instead of queueing/chunking >64 B replies! |
| `ps2k-front/src/FreeRTOSConfig.h` | Preemptive FreeRTOS v202012.00. | **`configTOTAL_HEAP_SIZE = 10240` eats 83% of `12 KB` app SRAM**; `configUSE_TIMERS = 1` adds unused `timers.c` (`1 KB` Flash + task stack); `ipconfigHAS_PRINTF` boilerplate left over. |
| `ps2k-riser/src/ps2k-riser.c` | 14-bit PWM (`16384` steps = 8× stock!), 8192× ADC oversampling (`16-bit`, ~11 Hz), `0x16`/`0x17`/`0x82` UART ISR, `CC` & `OT` detection, EEPROM IAP read. | **Critical missing safety:** **NO OVP or OCP trip**! `handle_set_get_obj()` Set branch empty; `s_setpoint_updated` never saved to EEPROM; OTP auto-clears with **no hysteresis/latch**; `convert_adc_readback()` clamps `<0` to `0` using only factory EEPROM cal (no user cal offset/gain or raw ADC readout); `debug.c` SWO logging wastes `401 B` of riser RAM in production. |

---

## 4. Measured Flash & RAM Benchmark (`arm-none-eabi-gcc 14.2.1 -Os`)

Both upstream projects were compiled cleanly in a scratch build with `arm-none-eabi-gcc 14.2.1 -mcpu=cortex-m3 -mthumb -Os -ffunction-sections -fdata-sections -Wl,--gc-sections --specs=nano.specs`:

### 4.1 `ps2k-riser` (`LPC1315`, RAM-booted at `0x10000300`, limit `7,392` B)

| Metric | Measured Size | Budget / Headroom |
|---|---|---|
| `.text` + `.rodata` (`ps2k-riser.bin`) | **`2,876` B** | Embedded in front Flash; only `2.8 KB` |
| `.data` + `.bss` | **`172` B** (`0` B data + `172` B bss) | — |
| **Total Riser SRAM Used** | **`3,048` B** | **`4,344` B FREE** (out of `7,392` B) for stack + OVP/OCP/OPP/OTP + user cal + EEPROM wear-leveling |

### 4.2 `ps2k-front` (`LPC1752`, Flash `0x2000`, `REV_1.02` limit `36,864` B; App SRAM limit `12,288` B + `2,048` B USB)

| Component | Linked Flash (B) | Linked RAM (B) | Notes |
|---|---|---|---|
| `libusbd_175x_6x_lib.a` + `cdc_vcom` + `usb` + `cdc_desc` | `5,792` | `168` | (+ `2,048` B dedicated USB buffer at `0x10003000`) |
| Embedded `ps2k-riser.bin` (`modulefw`) | `2,880` | `0` | Grows to ~`4.0–4.5 KB` with full OVP/OCP/cal/EEPROM |
| **FreeRTOS (`tasks` + `queue` + `timers` + `port` + `heap_4` + `list`)** | **`6,231`** | **`10,657`** | `10,272` B is `heap_4` alone |
| `isputils.c` (NXP UART ISP loader) | `1,918` | `0` | — |
| `powersupply` + `ui` + `display` + `keypad` + `ps2k-front` | `3,894` | `162` | — |
| LPCOpen drivers + startup + `libgcc` + `libc_nano` | `3,093` | `16` | — |
| **Total Upstream Binary (`ps2k-front.bin`)** | **`23,084` B** | **`11,008` B** | **`13,780` B (`13.5 KB`) Flash FREE** inside `36,864` B window! |
| **Projected Bare-Metal (No FreeRTOS)** | **~`16,850` B** | **~`400` B** | **~`20,000` B (`19.5 KB`) Flash FREE** & **~`11.8 KB` App SRAM FREE!** |
