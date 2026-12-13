# Phase 1 — Static Analysis of Stock Firmware (`V3.02`) & Open-Firmware Gap Audit

**Date:** 2026-12-12  
**Analyzed Image:** `backups/ps2342-06b_v3.02_stock.bin` (`36,864` bytes, SHA-256 `0DAEEC014DDD746D090F0ABEF60111E19570B40413E7685839924AF78DD3D699`)  
**Tooling:** `arm-none-eabi-objdump` (`GNU Binutils 2.43.1`, ARM Thumb-2, `--adjust-vma=0x2000`) + Python analysis scripts  
**Reference Audited:** `reference/EA-PS2000B-open-firmware` (commit `4b29e41`)

---

## 1. Binary Layout, Clocks & `FLASH_CAL` Verification

| Property | Verified Value in Stock `V3.02` | Matches `UnifiedEngineering`? |
|---|---|---|
| Compiler / Runtime | ARMCC/Keil (`__scatterload` at `0x20CC`, `__decompress1` LZ77 at `0x2100`, `__scatterload_zeroinit` at `0x215C`) | Toolchain differs (MCUXpresso/GCC), binary ABI compatible |
| Application Flash Window | `0x00002000..0x0000AFFF` (`36,864` bytes = `36 KB`; `34,304` bytes used, `2,560` bytes `0xFF` free) | **Differs:** upstream `.cproject` assumes `48 KB` (`0xC000`). **Hard cap on this unit is `36 KB` (`0x9000`).** |
| RAM Usage | `.data` `0x10000000..0x100005F3` (`1,524` B decompressed from `637` B at `0xA2F4`), `.bss` `0x100005F4..0x10001897` (`4,772` B), `Initial_MSP = 0x10001898` | Same `LPC1752` 16 KB SRAM (`0x10000000..0x10003FFF`) |
| Crystal & PLL Clocks (`0x2918`) | `XTAL = 12 MHz` (`0x2A58`), `PLL0CFG = 0x00010017` (`M=24, N=2`, `Fcco=288 MHz`), `CCLKCFG = 3` → **`CCLK = 72 MHz`** (matches IAP `72000` kHz at `0x28E4`); `PLL1CFG = 0x23` → **`48 MHz` USB** | Same `12 MHz` crystal (`OscRateIn = 12000000`); upstream runs LPC1752 at `100 MHz` |
| Factory Identity Flash (`FLASH_CAL`) | **`0x0000E000`** (`0x3ADA`, `0x3C60`, `0x3C86`), copied into RAM struct (`0x100001C4` fallback contains `"PS2300"`, `"123456789"`, `"39200120"`, `"96265000"`, `"V3.02 05.12.12"`, `0x00180000`, `84.0f/5.0f/160.0f`) | **Exact match** (`FLASH_CAL = (flash_cal*)0xE000`, identical field offsets `+0x14..+0x74`) |
| Flash IAP Routines | `0x26CC` (Prepare + Erase sector), `0x2870` (Prepare + Write 1024 B via `0x1FFF1FF1`), used by `0x3C54` to update `0xE000` in service mode | Available via standard LPC1752 IAP ROM |

---

## 2. GPIO Pinout & Peripheral Verification (`0x5BA0`)

Every active pin configured in `0x5BA0` matches `reference/EA-PS2000B-open-firmware/ps2k-front/src/gpiomap.h` **1-to-1**:

| Port | Stock `V3.02` Verified Register Config | `UnifiedEngineering/gpiomap.h` Mapping |
|---|---|---|
| **Port 0** | `DIR` includes `P0.6, P0.7` (`HC244#2` enables); `IO0IntEnR = [1, 10, 11, 17, 18, 22]`, `IO0IntEnF = [0, 1, 8, 9, 10, 17, 22]` | CH1 Preset (`P0.0`), On/Off (`P0.8`), Tracking (`P0.9`), CH1 V/I Encoders & Pushbuttons (`P0.1,10,11,17,18,22`), `UART0` (`P0.2/3`), `UART1` (`P0.15/16`), USB (`P0.29/30`) |
| **Port 1** | `DIR` includes `P1.1, P1.4, P1.8, P1.9, P1.10, P1.14, P1.15, P1.29` | HT1621 LCD SPI (`CS0=P1.1`, `RD=P1.4`, `CLK=P1.8`, `DAT=P1.9`, `CS1=P1.10`), CH1 Riser `RESET=P1.14` / `ISP=P1.15`, Tracking LED `P1.29`, USB VBUS `P1.30` |
| **Port 2** | `IO2IntEnR = [1, 2, 3, 4, 5, 6]`, `IO2IntEnF = [0, 1, 2, 4, 5, 7]`; `P2.9` USB SoftConnect | CH2 On/Off (`P2.0`), CH2 I/V Encoders & Pushbuttons (`P2.1..6`), CH2 Preset (`P2.7`) |
| **Port 4** | `DIR = [28, 29]` (`0x30000000`) | CH2 Riser `RESET=P4.28`, `ISP=P4.29` |

**Result:** No chassis teardown is required to verify front-panel wiring; our Dec 2012 PCB uses the exact same `LPC1752` front-panel pinout as the 2018 unit.

---

## 3. USB Binary Protocol Dispatch (`0x3F08..0x4AAA`)

### 3.1 Documented Objects (`16` objects — all verified)

| Object ID | Handler | Verified `V3.02` Behavior |
|---|---|---|
| `0x00, 0x01, 0x06, 0x08, 0x09` | `0x3FCC..0x41DC` | Read-only strings in normal mode (writable only when service-mode flag `bit 2` is set via `0x3E50`). |
| `0x02, 0x03, 0x04` | `0x40BA..0x4138` | `Unom`, `Inom`, `Pnom` (`float32` BE). |
| `0x13` (`19`) | `0x41E0` | Device class (`0x0018` Triple). |
| `0x26` (`38`), `0x27` (`39`) | `0x4200..0x430A` | **OVP / OCP** (`uint16` BE), upper limit checked against **`28160` (`0x6E00` = `110%`)** at `0x424A`; writes also queue riser object `0x03` (OVP) / `0x04` (OCP) via `0x6324`. |
| `0x32` (`50`), `0x33` (`51`) | `0x429A..0x430A` | **Set V / Set I** (`uint16` BE), upper limit checked against **`25600` (`0x6400` = `100%`)** at `0x42A6`. |
| `0x36` (`54`) | `0x430C..0x45E0` | **Control:**<br>• `mask=0x01`: Output ON/OFF (requires Remote `ch[+17]==1`, else `0x0F`).<br>• `mask=0x10`: Remote ON (`0x10`) / OFF (`0x00`); mirrors both channels if Tracking is active.<br>• `mask=0x0A, data=0x0A`: Acknowledge alarms.<br>• **`mask=0xF0`**: **Remote Tracking IS implemented in `V3.02`!** `data=0xF0` enables Tracking (requires **both** CH1 and CH2 in Remote mode, else `0x09`), `data=0xE0` disables Tracking. Any other mask (e.g. `0x02` sent by `psu_ps2k_driver.py`) falls through to `0x45B8` and returns error `0x30`. |
| `0x47` (`71`), `0x48` (`72`) | `0x45E4..0x4666` | Read-only 6-byte snapshot: `[ch+16]` (Status 1), `[ch+6]` (Status 2), big-endian `V` (`[+2..3]` actual or `[+8..9]` set), big-endian `I` (`[+4..5]` actual or `[+10..11]` set). |

### 3.2 Undocumented Service-Mode Objects (`22` objects discovered)

All 22 undocumented objects are gated behind a factory service-mode flag (`bit 2` of `ch_state[ch].status1`, checked in `0x3E50` at `0x3E66`):

- **`0x50..0x58` (`80..88`, 9 objects per channel):** Read/write 8-byte (`uint32_t gain`, `int32_t offset`) calibration records stored at RAM `0x100000E8 + (ch*9 + (obj - 0x50)) * 8` and forwarded directly to riser UART objects **`0x0C..0x14`** (`obj - 0x44` at `0x47B6`). This confirms the `pc obj 0x50..0x58` comments in `UnifiedEngineering/powersupply.h`.
- **`0x95..0x99` (`149..153`, 5 objects):** Factory/service unlock & control objects (`0x96` checks a 4-byte vendor service key to set `bit 2`; `0x97`/`0x98`/`0x99` handle service commands/persistence). *(Vendor service key values are intentionally not extracted or documented per project guardrails.)*
- **`0xA0..0xA7` (`160..167`, 8 objects via `TBH` at `0x3FB8`):** Service-gated configuration/diagnostic objects.

---

## 4. Front↔Riser UART Protocol & Readback Pipeline Proof

### 4.1 Verified Front↔Riser UART Protocol (`UART0` = CH1, `UART1` = CH2)

- **Baud rate & framing:** **`500,000 bps`** (`0x39FC`), `8-N-1`, 8-bit additive checksum (`0x4F14`).
- **Packet headers (`0x2C4A..0x2C60`, `0x4FF4..0x505E`):**
  - `0x16` TX (`0x6364`): `[0x16, status2_onoff, Vset_hi, Vset_lo, Iset_hi, Iset_lo, cksum]` — **byte-for-byte identical** to `UnifiedEngineering/powersupply.c:256`.
  - `0x17` RX (`0x8348`): `[0x17, riser_status, Vact_hi, Vact_lo, Iact_hi, Iact_lo, extra, cksum]` — **byte-for-byte identical** to `UnifiedEngineering/powersupply.c:116` and `ps2k-riser.c:180`.
  - `0x82` / `0x8x` (`0x5014`): Get/Set riser objects `0x00..0x16` (23-entry descriptor table at `0x9FF0` for CH1, `0xA164` for CH2):
    - `0x00`: Riser model (`13` B, `"PS2000_LT"`), `0x01`: Riser FW version (`2` B), `0x02`: Riser HW rev (`2` B)
    - `0x03`: OVP (`2` B, RW), `0x04`: OCP (`2` B, RW)
    - `0x05..0x0A`: Status / Actual V / Actual I / Output Ctrl / Set V / Set I
    - `0x0C..0x14`: 9× `{uint32_t gain, int32_t offset}` (`8` B each, RW)
    - `0x15`: Max power limit (`2` B, RW), `0x16`: Extra 2-byte param

### 4.2 Root-Cause Proof: CH2 `0.0000 A` Clamping & Offset

Tracing the data path instruction-by-instruction in `V3.02`:
1. Riser `0x17` RX (`0x8348..0x8384`) copies `Vact` (`rxbuf[2..3]`) and `Iact` (`rxbuf[4..5]`) **verbatim** into `ch_state[ch]+2` and `ch_state[ch]+4` with **zero arithmetic, zero offset, and zero clamping**.
2. USB Object `0x47` (`0x45F4..0x4660`) copies `ch_state[ch]+2..3` and `ch_state[ch]+4..5` **verbatim** into the USB reply.
3. **Conclusion (100% proven):** The CH2 `0.0000 A` floor (`i_raw = 0x0000` at `22.4 mA`), the `-16 mA` shortfall at `73 mA`, and the `+102 mV` unloaded voltage error occur **entirely inside the CH2 riser board** (riser ADC gain/offset calibration and negative clamping to `0` before transmission over UART1 — matching `ps2k-riser.c:130-140`, `if (tmp & 0x80000000) tmp = 0`).
4. **Architectural consequence:** Front-panel-only firmware talking to the **stock riser** cannot recover currents below CH2's ~22 mA floor because the stock riser already clamps negative post-offset values to `0x0000` before sending them to the front panel. Fixing low-current zero-clamping requires **custom riser firmware** (RAM-booted via NXP UART ISP, or calibrated riser ADC conversion).

### 4.3 LCD Trailing-Digit Truncation Bug Confirmed (`0x8428..0x8446`)

In the front-panel display formatter (`0x83F8`), after computing `val = (nom * 100 * raw) / 25600`, `V3.02` explicitly executes:
```text
udiv r5, r5, step_quantum   ; integer floor division
muls r5, step_quantum       ; zeroes out sub-quantum digits
```
confirming the exact trailing-digit truncation bug documented by `UnifiedEngineering`.

---

## 5. Gap Audit: Stock `V3.02` vs `UnifiedEngineering/EA-PS2000B-open-firmware`

| Capability | Stock `V3.02` (Front + Stock Riser) | `UnifiedEngineering` (`4b29e41`) | Target Custom Firmware |
|---|---|---|---|
| **Front-panel Flash fit (`<= 36 KB` `0x9000` on our `REV_1.02`)** | `34,304` B (fits `36 KB` with `2.5 KB` spare) | Upstream `.cproject` targets `48 KB`; includes FreeRTOS + USBD + embedded `ps2k-riser.bin` — **must budget tightly to fit `<= 36 KB`!** | **Mandatory `<= 36,864` B** (verify exact size in Phase 2/3; bare-metal or trimmed FreeRTOS + compact USB/SCPI) |
| **Front↔Riser UART (`500 kbps`, `0x16`/`0x17`/`0x82`)** | Full (`0x00..0x16` incl. OVP/OCP/Cal) | Basic (`0x16`/`0x17` + get `0x03/0x04/0x09/0x0A`; **no set OVP/OCP/Cal yet**) | Complete (`0x16`/`0x17` + OVP/OCP/OPP/OTP + user cal sync + raw ADC debug query) |
| **Riser RAM-boot via UART ISP** | Not used (boots riser Flash) | Implemented (`isputils.c`, `LPC1315` RAM `0x10000300`, 100% reversible) | Use non-destructive RAM-boot (after verifying `LPC1315` ISP handshake on our Dec 2012 risers) |
| **PWM Setpoint Resolution** | 10-bit (`35.16 kHz`, 1,024 steps, verified in Stage 2 §4.4) | 14-bit (`~4.4 kHz`, 16384 steps, 16× finer) | 13-bit default (`8.79 kHz`, selectable 10/12/13/14-bit) with calibrated setpoint gain/offset |
| **Low-Current Readback & Calibration** | Factory-only riser EEPROM cal; CH2 clamped at `0.0000 A` up to `~22 mA` | Uses factory riser EEPROM cal verbatim + clamps `<0` to `0`; no user cal | Guarded per-channel user cal (`V`/`I` zero + gain + optional low-current trim) applied **on riser** before clamping; raw ADC readback supported |
| **OVP / OCP / OPP / OTP Protection** | Full (riser + front) | **Incomplete:** OTP + static setpoint max-power check only; **OVP & OCP trip NOT implemented** | **Mandatory complete OVP / OCP / OPP / OTP / CC** verified on bench before unattended use |
| **Non-Volatile Persistence** | Riser EEPROM (stock `V3.02` resets setpoints at boot per 2012 manual) | **Incomplete:** EEPROM write stubs only, no wear-limited save | Wear-limited EEPROM/Flash save with CRC32 (setpoints, OVP/OCP, protocol mode, user cal) |
| **Front-Panel HMI (LCD / Encoders / Keys)** | Sluggish buttons, no encoder accel, trailing-digit floor truncation | HT1621 bitmap LCD, encoder accel, tracking; **key debounce & OVP/OCP menu incomplete** | Full HMI: debounced keys, encoder accel, accurate rounding, Preset/OVP/OCP menu, tracking |
| **USB Host Protocol** | Legacy EA Binary only (`0x00..0x48` + service-gated `0x50..0xA7`) | **Echo stub only** (no SCPI, no EA binary) | **Native SCPI-99 / IEEE 488.2** + auto-detected / selectable **Legacy EA Binary** (`0x00..0x48`, including remote tracking) |
| **Build System** | Closed-source ARMCC/Keil | MCUXpresso IDE 11.2.1 only | Reproducible CLI `CMake` + `Ninja` + `arm-none-eabi-gcc` |
