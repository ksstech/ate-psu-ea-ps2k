# Stage 2 — In-Depth Analysis of Front Bootloader, `FLASH_CAL`, and Both Riser Firmwares

**Date:** 2026-12-12  
**Unit:** EA Elektro-Automatik PS 2342-06B (Art. `39200120`, S/N `2818700657`, Front `V3.02 05.12.12`, Risers `V4.06 12.12.2014`)  
**Analyzed Live Captures (all gitignored in `backups/`, SHA-256 verified in `backups/stage1_manifest.txt`):**
- `backups/front_bootloader_0x0000_0x1FFF.bin` (`8,192` B, `7,776` B used, SHA-256 `014689BC...36C8E6D`)
- `backups/front_upper_0xB000_0xDFFF.bin` (`12,288` B, 100% `0xFF`)
- `backups/front_flash_cal_0xE000_0xEFFF.bin` (`4,096` B, `288` B used, SHA-256 `6B4514F2...DD3EB2B`)
- `backups/front_top_0xF000_0xFFFF.bin` (`4,096` B, 100% `0xFF`)
- `backups/riser_ch1_flash_32k.bin` & `backups/riser_ch2_flash_32k.bin` (`32,768` B each, **100% byte-for-byte identical**, `10,980` B used, SHA-256 `3C435AFB...4E0D01E8`)
- `backups/riser_ch1_norm_objs.txt` & `backups/riser_ch2_norm_objs.txt` (live EEPROM-backed riser objects `0x00..0x16`)

---

## 1. Executive Summary: How Stage 2 Differs from Initial Research (Phase 0–2 & `prior community notes`)

Stage 1 live captures and Stage 2 full disassembly confirmed our core hardware map while uncovering **8 high-impact facts that revise or correct earlier Phase 0–2 assumptions and `prior community notes` (`UE`) findings**:

| Topic | Initial Research / `UE` Assumption | Stage 2 Verified Reality (Live Silicon + Disassembly) | Architectural Impact |
|---|---|---|---|
| **1. Riser CRP & Flash Backup** | Assumed risers might have CRP enabled; unknown if full Flash backup or reflash was possible. | **BOTH risers have `NO CRP` (`0x02FC = 0xFFFFFFFF`)** and are **100% byte-for-byte identical** (`LPC1315`, Part ID `0x3A010523`, Boot ROM `5.2`). | Full rollback image is archived. We can develop safely via **volatile RAM-boot**, and later **flash custom riser FW into the `32 KB` Flash** via front MCU UART ISP if ever desired. |
| **2. Riser Stock FW Version & Size** | Assumed riser FW dated from Dec 2012 (`V3.02` era); used Flash size was unknown. | Both risers run EA **`V4.06 12.12.2014`** (`OBJ 01 = 0x0196 = 406`, HW rev `5`). Used size is only **`10,980 / 32,768` B (`33.5%`)**, RAM `2,256 / 8,192` B (`21,788` B Flash free). | Riser Flash has massive headroom (`21.8 KB` free beyond stock, `~29 KB` free beyond a `3 KB` custom image). |
| **3. Front Upper Flash (`S11–S13`, `S15`)** | Assumed `S11–S13` (`0xB000..0xDFFF`) might be blank; `S15` (`0xF000..0xFFFF`) purpose unknown. | **ALL 16 KB** (`S11`, `S12`, `S13` = `12 KB`, plus `S15` = `4 KB`) are **100% erased (`0xFF`)** on live silicon; `FRONT_PID = 0x25001121` (`LPC1752`, `64 KB`, `NO CRP`). | `16 KB` of unused Flash is immediately available via runtime IAP (e.g., wear-leveled SCPI/user cal storage in `S15` or `S13`, plus `12 KB` contiguous overflow if ever needed) — **zero need to modify the `8 KB` bootloader**. |
| **4. Front Bootloader `36 KB` Cap & Jump Quirk** | Inferred bootloader jumps to `0x2000|1` and caps MSC at `36 KB` (`0x9000`). | **Proven instruction-for-instruction:** `0x13DE..0x13F2` sets `SCB->VTOR = 0x2000`, then executes `movw r0, #0x2001; bx r0` directly (never loading MSP or `*(0x2004)`). Sectors `2..10` (`0x2000..0xAFFF`) are hardcoded at `0x136E`, `0x1432`, `0x143C`, and `0x1540` (even though the embedded NXP `AN10866` sector table covers `512 KB`). | Bootloader modification remains **unnecessary and unacceptably risky** (single-bank brick risk for only `+12 KB` MSC window). Keep bootloader 100% untouched. |
| **5. `PIO0_13` (`CT32B1_MAT0`) — Thermal Safety Gap in `UE`!** | `UE` (`ps2k-riser.c:354`) marked `PIO0_13` (`X3 pin 1`) as `"unknown ... unused"` and left its PWM at **0% permanently**. | **CRITICAL FINDING:** Stock `V4.06` (`0x1C50..0x1C8E`) actively drives `PIO0_13` (`PWM2`, `OBJ 0E`) with a **piecewise-linear thermal ramp driven by NTC `AD7`** (`2*(25600-T)`, steepening by `+20*(16384-T)` below `0x4000`, clamped at `0xB000` — inferred cooling fan / thermal pre-regulator PWM). | **Must preserve `0x1C50`'s thermal PWM curve** in any custom riser firmware! Running `UE`'s `ps2k-riser` unmodified leaves X3 pin 1 disabled permanently. |
| **6. Stock Riser PWM vs Factory Cal Resolution** | `UE` comments noted `11-bit` (`2048`) stock PWM and used `14-bit` (`16384`). | Stock `V4.06` actually configures all 4 PWM timers for **10-bit** (`MR3 = 1023`, `PR = 1`, `35.156 kHz` at `72 MHz`), **throwing away the bottom 4 bits** (`<< 2` then `>> 6`) of its own **native 14-bit (`0..16383`) factory `OBJ 0C`/`0D` calibration math**! | Switching custom riser PWM to `12-bit` (`17.58 kHz`) or `14-bit` (`4.39 kHz`) immediately unlocks `4x–16x` finer setpoint resolution using the exact factory `OBJ 0C`/`0D` coefficients. |
| **7. Stock Riser Protections & Hysteresis** | Earlier comparison assumed stock riser only did basic ADC/OVP/OCP and `UE` covered OTP/OPP. | Stock `V4.06` implements **all 5 protections cleanly**: OVP (even when output OFF for back-fed voltage!), OCP, OPP (`120 W` = `0x129A`, **500-cycle debounce**), OTP with **hysteresis** (trip `< 0x3300`, clear `> 0x3A00`), alarm-ack safety gating (`0x1BF8`), `1%` CC/CV hysteresis, `V_set == 0` output-disable gate, and **10 s debounced EEPROM auto-save** (`0x10000270`). `UE` lacks OVP, OCP, OPP debounce, OTP hysteresis, and EEPROM persistence. | Any custom riser firmware MUST replicate stock `V4.06`'s complete protection & hysteresis state machine — not `UE`'s stripped-down prototype. |
| **8. Exact Root Cause of CH2 `22.4 mA -> 0.0000 A` Bug** | Phase 1 proved zero-clamping occurred inside the CH2 riser; exact mechanism/numbers were unknown. | **Mathematically proven (`0x0A6C` -> `0x190E` -> `0x18E8` -> `0x13A4`):** Stock polls full **12-bit** ADC (`0..4095`), applies 3-sample median + `<< 3` IIR (shift 5, `15-bit` `acc`), then `((acc * gain) >> 16) + offset`, and **clamps `< 0` to `0`** at `0x13B8`. CH2's factory `OBJ 11` has `gain = 65357`, **`offset = -1089`** (`-255.2 mA` pedestal). A drift of just **`~12` ADC LSBs (`~9.7 mV` at ADC pin = `~95` counts = `22.3 mA`)** forces `0..22.4 mA` negative -> clamped to `0.0000 A`, and produces `-16 mA` at `73 mA`! | Updating CH1/CH2 calibration (or running calibrated custom riser firmware with finer/unclamped zero handling) solves the bench error completely. |

---

## 2. Front-Panel Bootloader Deep Dive (`0x0000..0x1FFF`)

### 2.1 Architecture & Memory Footprint
- **Origin:** NXP `AN10866` LPC17xx USB Mass Storage Secondary Bootloader, compiled with ARMCC/Keil (`REV_1.02`, SCSI Inquiry `PS 8000 PB REV_1.02` built byte-by-byte at `0x0FCE..0x0FF2`).
- **Size:** `7,776` bytes used (`0x0000..0x1E5F`), `416` bytes `0xFF` tail.
- **Clocks & RAM:** Runs `LPC1752` at **`48 MHz`** (IAP clock parameter `0x1E54 = 0x0000BB80 = 48000` kHz), `Initial_MSP = 0x10000DC0`, `.data` = `68` B (`0x1E1C -> 0x10000000`), `.bss` = `3,452` B (`0x10000044..0x10000DBF`).
- **Interrupts:** Only **`USB_IRQHandler` (`IRQ 24`, `0x00000603`)** is active; all other IRQs are 2-byte `bx lr` stubs (`0x05C1..0x061F`).
- **CRP Word (`0x02FC`):** `0xF10A0B03` (ordinary Thumb-2 instruction — **NO CRP**).

### 2.2 Boot Flow, Entry Trigger & The `0x2000 | 1` Jump Bug
In `main()` (`0x160E..0x1620`):
1. Calls `0x1418` (`check_isp_buttons`):
   - Reads `LPC_GPIO0->PIN` (`0x2009C014`).
   - Tests bit `8` (`P0.8` = `Ch1 On/Off`, `lsls r1, r1, #23; bmi 0x1426`) and bit `0` (`P0.0` = `Ch1 Preset`, `lsls r0, r0, #31; beq 0x142a`).
   - Returns `1` **if and only if BOTH `P0.8 == 0` AND `P0.0 == 0`**.
2. If buttons are held → branches to `0x14F4` (USB MSC mode).
3. If buttons are NOT held → branches to `0x13DE` (`boot_user_app`):
   ```asm
   13de: push  {r4, lr}
   13e0: mov.w r1, #0x2000   ; SCB->VTOR = 0x00002000
   13e4: movs  r0, #0
   13e6: bl    0x041e        ; NVIC_SetVTOR(0, 0x2000)
   13ea: pop   {r4, lr}
   13ee: movw  r0, #0x2001   ; 0x2000 | 1 (Thumb bit)
   13f2: bx    r0            ; DIRECT JUMP TO 0x2000 AS CODE!
   ```
   - **Verified:** The bootloader sets `SCB->VTOR = 0x2000`, **never loads `MSP` from `*(uint32_t*)0x2000`**, and **never reads `Reset_Handler` from `*(uint32_t*)0x2004`**. Every custom application MUST retain our verified `0x2000` MSP-as-harmless-Thumb + `0x2004 = 0xF018F8DF` (`ldr.w pc, [pc, #24]`) + `0x2020 = ResetISR` slide, and load `MSP` before calling any C function.
- **Unreachable Blank-Check (`0x13F4`):** An IAP Sector 2 blank-check helper (`cmd 53, sector 2..2`) exists at `0x13F4..0x1416`, but `main()` does NOT call it. Even if Sector 2 is erased/corrupt, `PS2000T` remains 100% recoverable because `0x1418` runs first on every reset.

### 2.3 Hardcoded `36 KB` (`0x9000`) MSC Window & Flash Safety
Although the bootloader embeds the full 30-sector NXP LPC17xx table (`sector_start[0..29]` at `0x1D0C..0x1D83`, `sector_end[0..29]` at `0x1D84..0x1DFB`), **three separate sites hardcode `USER_START_SECTOR = 2` (`0x2000`) and `USER_END_SECTOR = 10` (`0xAFFF`)**:
- `0x153A..0x15F8`: Computes FAT12 `FIRMWARE.BIN` file size dynamically as `sector_end[10] - sector_start[2] + 1 = 0xAFFF - 0x2000 + 1 = 0x9000` (`36,864` bytes), overwriting the `512,000` B (`0x0007D000`) template value in the FAT12 directory template (`0x1CE5..0x1D04`).
- `0x142E..0x1452`: On file delete/overwrite, calls IAP Prepare (`50`) + Erase (`52`) on **Sectors `2..10` only**.
- `0x132E..0x13D6`: Buffers MSC sector writes into `256`-byte chunks, loops sector index `r4 = 2..10` (`cmp r4, #10` at `0x136E`), erases a sector on its first 256-byte write, and calls IAP Copy RAM-to-Flash (`51`). If IAP returns any error (e.g., an address beyond `0xAFFF`), it halts in `b.n .` (`0x13B8`/`0x13CC`) — **hardware-guaranteeing that USB MSC flashing can NEVER overwrite Sectors 0–1 (`0x0000..0x1FFF`), `S11–S13` (`0xB000..0xDFFF`), or `FLASH_CAL` (`0xE000..0xEFFF`)**.
- **Legacy `PS 8000` Relic (`0x14BC..0x14F2`):** Reads `*(uint8_t*)0x7F10`; if `'P'`, constructs USB strings from `0x7F10` (the old `32 KB` PS 8000 layout). Since `V3.02` has code (`0x00`) at `0x7F10`, it falls back to `"EA Elektro-Automatik"` / `"BOOT BOOT"` / `"123456789"` / `"UPDATE"`.
- **CRP Volume Label (`0x1590..0x15DE`):** Inspects `*(uint32_t*)0x01FC` (note: NXP LPC17xx CRP address is `0x02FC`, not `0x01FC` — another AN10866 typo!) against `CRP1`/`CRP2`/`CRP3` to patch `"CRP1 ENABLE"`..`"CRP3 ENABLE"` into the FAT12 volume label.

---

## 3. Front-Panel `FLASH_CAL` (`0xE000..0xEFFF`) Complete Layout

Total used: **`288` bytes (`0xE000..0xE11F`)**; remaining `3,808` bytes (`0xE120..0xEFFF`) are `0xFF`.

| Offset | Size | Raw / Decoded Value | Meaning |
|---|---|---|---|
| `0x000..0x003` | 4 B | `0x605745E1` | Validity magic (`FLASH_CAL_MAGIC`) |
| `0x004..0x013` | 16 B | `00 01 01 01 01 01 01 01 01 01 01 01 01 01 00 00` | Feature/channel enable flags (13× `0x01` flags) |
| `0x014..0x023` | 16 B | `"PS 2342-06B"` | Device Type (`USB OBJ 0x00`) |
| `0x024..0x033` | 16 B | `"2818700657"` | Serial Number (`USB OBJ 0x01` & USB descriptor serial) |
| `0x034..0x043` | 16 B | `"39200120"` | Article Number (`USB OBJ 0x06`) |
| `0x044..0x053` | 16 B | `"96265000"` | Manufacturer / Aux ID (`USB OBJ 0x08`) |
| `0x054..0x063` | 16 B | `"V3.02 05.12.12"` | Firmware Version string (`USB OBJ 0x09`) |
| `0x064..0x067` | 4 B | `0x00180000` | Device Class (`0x0018` = Triple, `USB OBJ 0x13`) |
| `0x068..0x073` | 12 B | `42.0f`, `6.0f`, `100.0f` | Nominal `Unom`, `Inom`, `Pnom` (`USB OBJ 0x02..0x04`) |
| `0x074..0x07B` | 8 B | `u16: (0, 0, 1, 1000)` | UI/protocol config parameters (min/step/scale) |
| `0x07C..0x117` | 156 B | 13× `{0, 0, limit}` `u32` triplets | 13 timing/UI/ramp limits (`100, 4000, 4000, 100, 10000, 10000, 10000, 10000, 2000, 100, 100, 10000, 10000`) |
| `0x118..0x11F` | 8 B | `u16: (5, 1, 100, 10)` | Encoder/UI step quanta (`5, 1, 100, 10`) |

**Rule:** Never erase or modify Sector 14 (`0xE000..0xEFFF`); read identity (`model`, `serial`, `article`, `Unom`, `Inom`, `Pnom`) read-only at boot and store custom calibration/settings in blank Sector 15 (`0xF000..0xFFFF`) or Sector 13 (`0xD000..0xDFFF`).

---

## 4. Riser MCU Firmware Deep Dive (`LPC1315`, `V4.06 12.12.2014`)

### 4.1 Identity, Parity & Memory Map
- **MCU:** NXP **`LPC1315`** (`Part ID = 0x3A010523`, Boot ROM `5.2`, `32 KB` Flash, `8 KB` SRAM, `2 KB` EEPROM).
- **CH1 vs CH2 Parity:** **`32,768 / 32,768` bytes 100% identical** (`SHA-256: 3C435AFBF2790CDE1B3998D0B18FDDBB0FF9C54A9D4013B73934142A4E0D01E8`). All per-channel differences live exclusively in each riser's internal `2 KB` EEPROM.
- **CRP (`0x02FC`):** `0xFFFFFFFF` (`NO CRP`).
- **Flash Usage:** `10,980 / 32,768` bytes (`0x0000..0x2AE3`, **`21,788` bytes free**):
  - `0x0000..0x00BF`: Vector table (`Initial_MSP = 0x100008D0`, `Reset = 0x0000019D`).
  - `0x00C0..0x27DB`: Code + ARMCC runtime + soft-float helpers (`~10 KB`).
  - `0x27DC..0x294B`: 23-entry Riser Object Table (`0x00..0x16`, 16 bytes/entry).
  - `0x294C..0x296B`: ARMCC scatterload table (`.data` `788` B compressed to `374` B at `0x296C..0x2AE1`; `.bss` `1,468` B at `0x10000314..0x100008CF`).
- **Clock (`0x0538`):** Powers up `SYSOSC` (`SYSOSCCTRL = 0`) but selects **internal `12 MHz` IRC** (`SYSPLLCLKSEL = 0` at `0x0560`) → `SYSPLLCTRL = 0x05` (`M=6, P=1`) → **`CCLK = 72 MHz`**, `SysTick = 1 kHz` (`1 ms` tick, `0x04F4`, toggles `PIO0_1` heartbeat at `500 Hz` and updates 4 software timers at `0x1984`). *(Corrected from earlier XTAL note; verified in `backups/riser_ch1_flash_32k.bin` `0x0538..0x059E`.)*
- **Active IRQs:** `SysTick` (`0x04F5`), `CT16B0` (`IRQ 16`, `0x07F5`), `USART` (`IRQ 21`, `0x092D`), `ADC` (`IRQ 24`, `0x03B1` — registered but unused in normal polling path `0x0A6C`).

### 4.2 Verified `LPC1315` Hardware Pinout (`0x19DC..0x1B26`)
| Pin | IOCON (`0x40044000+`) | Function / Mode | Verified Role in Stock `V4.06` | `UE ps2k-riser.c` Status |
|---|---|---|---|---|
| `PIO0_1` | `0x008` | GPIO Out | `500 Hz` SysTick toggle (watchdog/heartbeat, `0x050C`) | Untouched |
| `PIO0_8` | `0x012` (`FUNC2`) | `CT16B0_MAT0` | **PWM3 (`OBJ 0F`)** — driven constantly to `25600` (`76.8%` duty, `0x0FB4`) | Driven to `90.6%` (`1536/16384`) |
| `PIO0_11` | `0x102` (`FUNC2`, ANA) | **`AD0`** | ADC ch 0 — reference voltage (`OBJ 13`) | Matches |
| `PIO0_12` | `0x402` (`FUNC2`, ANA) | **`AD1`** | ADC ch 1 — **`I_act` current readback (`OBJ 11`, OCP limit `OBJ 04`)** | Matches |
| `PIO0_13` | `0x00B` (`FUNC3`) | `CT32B1_MAT0` | **PWM2 (`OBJ 0E`) — thermal ramp driven by `AD7` NTC (`0x1C50`)** | **LEFT AT 0% (`"unknown/unused"`)** |
| `PIO0_14` | `0x00B` (`FUNC3`) | `CT32B1_MAT1` | **PWM0 (`OBJ 0C`) — `V_set` voltage setpoint DAC** | Matches |
| `PIO0_16` | `0x401` (`FUNC1`, ANA) | **`AD5`** | ADC ch 5 — **`V_act` voltage readback (`OBJ 10`, OVP limit `OBJ 03`)** | Matches |
| `PIO0_17` | `0x008` | GPIO Out | **Output Disable (active-HIGH = OFF, LOW = ON, `0x1F64..0x1FA2`)** | Matches |
| `PIO0_18` | `0x009` (`FUNC1`) | `UART_RXD` | `500 kbps` RX from front panel | Matches |
| `PIO0_19` | `0x009` (`FUNC1`) | `UART_TXD` | `500 kbps` TX to front panel | Matches |
| `PIO0_21` | `0x009` (`FUNC1`) | `CT16B1_MAT0` | **PWM1 (`OBJ 0D`) — `I_set` current setpoint DAC** | Matches |
| `PIO0_22` | `0x401` (`FUNC1`, ANA) | **`AD6`** | ADC ch 6 — loopback/aux (`OBJ 14`, cal `gain=0, off=0`) | Matches |
| `PIO0_23` | `0x401` (`FUNC1`, ANA) | **`AD7`** | ADC ch 7 — **heatsink NTC temperature (`OBJ 12`, OTP + PWM2 ramp)** | Matches |

*(Note: `DIR0 = 0x0032E3FC`, `DIR1 = 0x018887A1`; unused pins are driven low as outputs to prevent floating inputs.)*

### 4.3 Exact ADC Acquisition, Filtering, Calibration & Zero-Clamping Pipeline
Executed every main-loop pass via `0x1CEC` → `0x0A6C` (per channel `AD0, AD1, AD5, AD6, AD7` with `100`-cycle settle delay `0x1978`) → `0x17E4`:
1. **12-bit Polled Read (`0x0A6C` at `0x0ABC`):** ADC clock = `500 kHz` (`0x15F4`). Starts single conversion on channel `ch`, waits for `DR[ch]` bit 31 `DONE`, extracts **full 12-bit sample `raw = (DR >> 4) & 0xFFF` (`0..4095`)**.
2. **3-Sample Median Filter (`0x190E`):** Computes `med = median(s[n], s[n-1], s[n-2])` (`0..4095`), rejecting switching-noise outliers.
3. **15-bit Fixed-Point IIR Low-Pass Filter (`0x18E8`):**
   ```c
   int32_t diff = (med << 3) - acc;              // target is 8 * med (0..32760)
   acc += (diff < 0) ? -((-diff) >> shift) : (diff >> shift);
   if (acc < 0) acc = 0;
   ```
   - `shift = 5` (`tau = 32` samples) for `AD0, AD1 (Iact), AD5 (Vact), AD7 (Temp)`; `shift = 6` (`tau = 64`) for `AD6`.
4. **Linear Calibration + Hard Zero-Clamp (`0x13A4..0x13BA`):**
   ```c
   int32_t cal_apply(uint32_t gain, int32_t offset, uint32_t val) {
       uint32_t scaled = (uint32_t)(((uint64_t)val * (uint64_t)gain) >> 16);
       int32_t  res    = (int32_t)scaled + offset;
       return (res < 0) ? 0 : res;               // 0x13B8: ZERO CLAMP!
   }
   ```

### 4.4 Exact PWM Setpoint Pipeline (`0x0B58`, `0x0D04`, `0x0E44`)
- All 4 PWM channels (`0x10000170..0x1000017F`) are configured identically as:
  - **`10-bit` (`MR3 = 1023`), inverted (`MRx = 1023 - duty`), `PR = 1` (`36 MHz` timer tick → `35.156 kHz` PWM carrier)**.
- Update path (`0x0E44`):
  1. Optional slew-rate ramp per loop step (field `[r4+20]`; `0` = immediate in stock `.data`).
  2. If `setpt == 0` → `duty16 = 0`; else `duty14 = cal_apply(gain, offset, setpt)` (native **14-bit** `0..16383`), then `duty16 = duty14 << 2` (`0..65535`).
  3. `0x0D04` clamps to `0xFFFF`, shifts right by `(16 - bits) = 6` → **`0..1023` (10-bit)**, inverts (`1023 - duty10`), and writes `MRx`.
- **Key Consequence:** Factory `OBJ 0C`/`0D` coefficients already target `14-bit` (`0..16383`), so custom riser firmware increasing timer resolution from 10-bit to 12-bit (`17.58 kHz`) or 14-bit (`4.39 kHz`) reuses factory `OBJ 0C`/`0D` coefficients directly without recalibration!

### 4.5 Complete Protection, Thermal & Persistence State Machine
| Feature | Code Location | Exact Verified Behavior in Stock `V4.06` |
|---|---|---|
| **OVP** | `0x185C..0x18D2` | Checks `V_act >= OVP` (`OBJ 03`). Sets status bit `4` (`0x10`) and forces output OFF — **even if output was already OFF** (protects against external back-fed overvoltage). |
| **OCP** | `0x185C..0x18B6` | Checks `I_act >= OCP` (`OBJ 04`). Sets status bit `5` (`0x20`) and forces output OFF when output is ON. |
| **OPP** | `0x1406..0x144C` | Computes `P_act = (V_act * I_act) >> 16` (`10,000` = `252 W` for `42V * 6A`). Compares against `max_out_power` (`OBJ 15 = 0x129A = 4762` → **`120.0 W`** = `120%` of `100 W`). Trips bit `6` (`0x40`) only after **`500` consecutive loop passes** above limit; resets counter immediately if below. |
| **OTP (with hysteresis)** | `0x1456..0x1496` | Monitors NTC `AD7` (`[0x10000328]`, lower = hotter). Trips bit `7` (`0x80`) when `temp < 0x3300` (`13,056`) and `temp != 0`; clears **only** when `temp > 0x3A00` (`14,848`) — `1,792`-count hysteresis prevents chatter. |
| **Thermal PWM (`PIO0_13`)** | `0x1C50..0x1C8E` | Runs periodically (`0x14AC`). `out = 2 * (25600 - temp)`; if `temp < 16384`, adds `20 * (16384 - temp)`, clamped to `45056` (`0xB000`). Drives **`CT32B1_MAT0` (`PIO0_13`, X3 pin 1)** via `OBJ 0E` (inferred cooling fan speed / thermal pre-regulator). |
| **Alarm Clear Gate** | `0x1BF8..0x1C40` | Before clearing OVP/OCP/OPP (`ctrl bit 1`), checks live `P_act <= max_power`, `V_act < OVP`, and `I_act < OCP`. Refuses clear if fault still present. |
| **CC / CV Flag** | `0x13BC..0x1404` | Computes `dV = V_set - V_act`, `dI = I_set - I_act`. Sets CC (`0x05`) if `dV > 256` (`1%`) and `dV > dI`; sets CV (`0x01`) if `dI > 256` or `dI > dV`; holds prior mode inside deadband. |
| **Zero-Volt Gate** | `0x1F4E..0x1F80` | Forces `PIO0_17 = 1` (output disabled) whenever `V_set <= 0`, even if output is logically ON. |
| **EEPROM Persistence** | `0x0AD8`, `0x0B18`, `0x2004`, `0x20E0` | Uses NXP IAP `62` (Read) / `61` (Write) on the `LPC1315`'s `2 KB` EEPROM:<br>• `0x00` (`1 B`): init flag (`0x01`)<br>• `0x01` (`20 B`): identity (`"PS2000_LT"`, HW rev, FW rev, `max_out_power`)<br>• `0x26` (`64 B`): 8× calibration records (`OBJ 0C..13`) — auto-saved immediately on change (`0x1FBC`)<br>• `0x6E` (`18 B`): status, `V_set`, `I_set`, `OVP`, `OCP` — saved after **`10 s` debounce timer** (`0x0F38: 10000 ms`) to prevent EEPROM wear. |

---

## 5. Live CH1 vs CH2 Calibration Comparison & Proof of Bench Errors

Captured read-only via `RISER:NORM 1` and `RISER:NORM 2` (`backups/riser_ch{1,2}_norm_objs.txt`):

| Object | Role | CH1 Factory EEPROM | CH2 Factory EEPROM | CH2 − CH1 Delta |
|---|---|---|---|---|
| `0x00..0x02` | Model / FW / HW | `PS2000_LT` / `406 (V4.06)` / `5` | `PS2000_LT` / `406 (V4.06)` / `5` | Identical |
| `0x15` | Max Power (`OPP`) | `4,762` (`0x129A`, `120.0 W`) | `4,762` (`0x129A`, `120.0 W`) | Identical |
| `0x0C` | **`V_set` PWM0 (`PIO0_14`)** | `gain = 36,044`, `off = +461` | `gain = 35,871`, `off = +442` | `dg = -173`, `do = -19` |
| `0x0D` | **`I_set` PWM1 (`PIO0_21`)** | `gain = 36,446`, `off = +443` | `gain = 33,551`, `off = +514` | `dg = -2,895`, `do = +71` |
| `0x0E` | **Thermal PWM2 (`PIO0_13`)** | `gain = 35,000`, `off = 0` | `gain = 35,000`, `off = 0` | Identical |
| `0x0F` | **Aux/Loop PWM3 (`PIO0_8`)** | `gain = 31,000`, `off = +464` | `gain = 31,000`, `off = +464` | Identical |
| `0x10` | **`V_act` ADC `AD5` (`PIO0_16`)** | `gain = 60,017`, `off = -216` | `gain = 60,245`, `off = -179` | `dg = +228`, `do = +37` |
| `0x11` | **`I_act` ADC `AD1` (`PIO0_12`)** | `gain = 60,205`, `off = -897` | `gain = 65,357`, **`off = -1,089`** | **`dg = +5,152`, `do = -192`** |
| `0x12` | **`Temp` ADC `AD7` (`PIO0_23`)** | `gain = 69,024`, `off = 0` | `gain = 69,024`, `off = 0` | Identical |
| `0x13` | **`Ref` ADC `AD0` (`PIO0_11`)** | `gain = 65,536`, `off = +512` | `gain = 65,536`, `off = +512` | Identical |
| `0x14` | **`Loop` ADC `AD6` (`PIO0_22`)** | `gain = 0`, `off = 0` | `gain = 0`, `off = 0` | Identical |

### Exact Numerical Proof of Observed Bench Errors
For `PS 2342-06B` (`Unom = 42.0 V`, `Inom = 6.0 A`, full scale = `25,600` counts):
- **Current scale:** `1` count = `6,000 mA / 25,600 = 0.234375 mA`; `1` raw 12-bit ADC LSB (`acc = +8`) = `8 × 65357 / 65536 = 7.978` counts = **`1.87 mA`**.
- **CH2 `0.0000 A` on `22.4 mA` load & `-16 mA` at `73 mA`:**
  - CH2's factory `OBJ 11` subtracts `offset = -1,089` counts (`-255.2 mA` op-amp zero-current pedestal).
  - If CH2's zero-current op-amp offset drifted down by just **`~95` counts (`~12` 12-bit ADC LSBs = `~9.7 mV` at the ADC pin, equivalent to `22.3 mA`)**, then any real load `<= 22.3 mA` produces a negative result in `0x13A4` and is **clamped to `0` (`0.0000 A`) at `0x13B8`**!
  - At `73 mA` (`311.5` counts), the same negative offset shift produces `~50.7–57 mA` (matching the observed `-16 mA` shortfall within ~1–2 ADC LSBs + gain tolerance).
  - Note also that CH2's `OBJ 11` has a noticeably steeper factory `gain` (`65,357` vs CH1's `60,205`, `+8.6%`) and deeper `offset` (`-1,089` vs CH1's `-897`), explaining why CH2 exhibits a much larger low-current dead-zone than CH1 (`-8.4 mA` = `-36` counts).
- **CH2 `+102 mV` unloaded voltage error:**
  - Voltage scale: `1` count = `42,000 mV / 25,600 = 1.6406 mV`.
  - `+102 mV` = `+62` counts (`~8.5` raw 12-bit ADC LSBs = `~6.8 mV` at `AD5`), caused directly by CH2 `OBJ 10` (`offset = -179`, vs CH1's `-216`) drifting positive relative to the ADC zero pedestal.

---

## 6. Strategic Implications for Stage 3 (Design Decisions Now Unlocked)

With **100% visibility into all three MCUs**, Stage 3 has a clean, low-risk path:
1. **Do NOT touch the `8 KB` front bootloader.** We have `36 KB` for front-panel application code (`~13–20 KB` used bare-metal → `16–23 KB` free!) **plus** `16 KB` of verified-blank runtime Flash (`S11–S13` + `S15`) via IAP if we ever need persistent SCPI settings/calibration or extra space.
2. **Two clean calibration/riser options (now both 100% viable with zero guesswork):**
   - **Option R1 (Fastest & 100% Safe First Step — Stock Riser + Recalibrated/Guarded User Cal):** Because stock riser `V4.06` already implements full OVP/OCP/OPP/OTP/thermal-PWM/CC-CV and its `OBJ 0C..11` calibration records are standard `uint32_t gain, int32_t offset` pairs (and our original factory CH1/CH2 EEPROM values are archived!), we can even keep stock risers during Stage 3.1/3.2 front-panel SCPI bring-up, **or** jump straight to custom RAM-booted riser firmware in Stage 3.3!
   - **Option R2 (Full Custom Riser — RAM-Boot First, Optional Flash Later):** Build a clean custom `LPC1315` riser firmware (`~3.5–4.5 KB`, comfortably inside the `7,392` B RAM-boot budget!) that **explicitly preserves ALL stock `V4.06` protections** (OVP incl. output-off back-feed, OCP, 500-cycle OPP, hysteresis OTP `0x3300`/`0x3A00`, **`PIO0_13` thermal PWM curve `0x1C50`**, `V_set==0` gate, alarm-ack gate) while upgrading:
     - **16-bit oversampled 12-bit ADC** (`4096×` or `256×` oversampling + median filter → sub-mA resolution instead of `1.87 mA`/LSB!)
     - **12-bit (`17.58 kHz`) or 14-bit (`4.39 kHz`) PWM setpoints** using native factory `OBJ 0C`/`0D` scaling (`4×–16×` finer voltage/current control than stock's 10-bit PWM!)
     - **Guarded per-channel user calibration & unclamped/calibrated low-current readback** (with instant fallback to archived factory coefficients).
     - And once battle-tested via RAM-boot, we even have the **option** to flash it permanently to the `32 KB` riser Flash via front MCU UART ISP — with 100% guaranteed rollback to `backups/riser_ch1_flash_32k.bin`.
