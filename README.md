# ate-psu-ea-ps2k

Custom open-source bare-metal firmware, reverse-engineering documentation, and automated bench calibration/HIL tooling for the **EA Elektro-Automatik PS 2000 B Triple** laboratory power supply (verified on bench unit **EA-PS 2342-06B**, Article `39200120`, S/N `2818700657`, stock `V3.02` + `V4.06`).

## Current Production Release (`SYST:FW:VER?` → `0.5.6,5.08,5.08,0.2.0`)

| MCU / Region | Firmware | Size / Capacity | Free | Key Capabilities |
| :--- | :--- |---:|---:| :--- |
| Front `LPC1752` App (`0x2000..0xAFFF`) | **`0.5.6`** | `32,900 / 36,864` B | `3,964` B | Native SCPI-style subset over USB CDC (`115200`, line-atomic `256 B` staged non-blocking `1 KB` TX ring, `USB_Reset_Event` + counters, DTR-edge-only flush), ACK-aware IEEE 488.2 `*OPC?`/`*WAI`, 13-field `MEAS:STAT:BOTH?` (`comm_ok`/`reset_fault`/`comm_fault`), overflow-safe parsers & `-363`/`-350`/`-221` error queue, safe tracking contract (both-channel `OUTP:PROT:CLE`), fast ATE queries, Gray-code encoder HMI, `20 mV` OFF-only zero suppression, wear-leveled Sector 15 NVM, `4 s` WWDT auto-recovery (`.data+.bss = 2,928 B`, `9,360 B` stack headroom) |
| Front `LPC1752` Resident Updater (`0xB000..0xDFFF`) | **`0.2.0`** | `11,968 / 12,288` B | `320` B | Combined hands-free USB CDC IAP updater for Front (`0x2000..0xAFFF`) and selective CH1/CH2 `LPC1315` UART ISP flashing (`NO CRP` `0x02FC = 0xFFFFFFFF` enforced in firmware; resident image built from `98d1d69`) |
| CH1 & CH2 `LPC1315` Risers (`0x0000..0x7FFF`) | **`OpenRiser v5.08`** | `6,656 / 32,768` B | `26,112` B | Direct Flash boot (`< 360 ms`), `13-bit` (`8.79 kHz`) PWM (OFF-only guarded reconfig with zeroed `V_set` preload when slew enabled), `1.0 MHz` `32×` oversampled ADC + median + `shift-3` IIR, symmetric quadratic voltage bow trim (`CAL:QUAD`), zeroed-ref slew soft-start (`VOLT:SLEW`), critically damped constant-power foldback (`POW:LIM`), `250 ms` `WWDT` + boot/comm-loss sync interlock, pre-median `32×`-oversampled `V_min`/`I_peak` latch (`~1 ms` window per `~5.5 ms` pass), NTC plausibility + all stock OVP/OCP/OPP/OTP/thermal-PWM protections |

### Bench-Verified Accuracy (Keysight `34465A` 6.5-Digit DMM)
- **CH1 Voltage (`0.5–42 V`):** `Max |Set Err| = 4.04 mV` (`0.0096% FS` HIL) / `6.01 mV` (`2–42 V <= 2.13 mV`), `Max |Meas Err| = 8.03 mV` (`0.019% FS`).
- **CH2 Voltage (`0.5–42 V`):** `Max |Set Err| = 7.78 mV` (`0.019% FS`), `Max |Meas Err| = 16.77 mV` (`0.040% FS`).
- **CH1 / CH2 Current (`20 mA–5.000 A`, `10 A` DCI):** `Max |Set Err| = 2.34 / 2.85 mA`, `Max |Meas Err| = 3.34 / 3.03 mA`, live `0.200 A` hardware OCP verified.

## Repository Layout

| Path | Description |
|---|---|
| `firmware/app/` | Bare-metal `LPC1752` front-panel application (`0.5.6`, native SCPI-style subset, HMI, Sector 15 NVM). |
| `firmware/dumper/` | Stage 1 flash dumper (`dumper.elf`) plus shared front-MCU files: `sysinit.c` is compiled into `ps2342_open.elf`, `updater.elf`, and `updater_installer.elf`; `updater_installer.elf` also compiles `startup_lpc1752.c` and `lcd_status.c`; all three include headers from `dumper/` (`board_pins.h`, `usb_cdc.h`). |
| `firmware/riser/` | Bare-metal `LPC1315` riser firmware (`OpenRiser v5.08`, Flash-linked with hard-pinned `NO CRP`). |
| `firmware/updater/` & `firmware/updater_installer/` | Combined resident `0xB000` Front + Riser Mini-Updater (`0.2.0`) and hands-free installer. |
| `tools/` | Hands-free page-0-last flashers (`flash_front.py`, `flash_riser.py`), `NO CRP` image auditor (`patch_lpc1315_flash.py`), Keysight `34465A` calibration (`cal_voltage_dmm.py`, `cal_current_dmm.py`), and HIL/scope suites (`hil_test.py`, `test_inc1_safety.py`, `test_inc2_ate.py`, `test_inc3_scope.py`, `test_riser_r3.py`, `test_release_051.py`, `test_front_panel.py`). |
| [docs/stage3-bench-verification.md](docs/stage3-bench-verification.md) | Complete Flash memory map, SCPI-99 quick reference, calibration data, and live HIL verification report. |
| [docs/scpi-middleware-vs-native-comparison.md](docs/scpi-middleware-vs-native-comparison.md) | Command-by-command diff between legacy RPi5 gateway and native SCPI (for VirtualHere migration). |
| [docs/stage2-bootloader-and-riser-analysis.md](docs/stage2-bootloader-and-riser-analysis.md) | Full disassembly and analysis of stock `PS2000T` bootloader (`0x0000..0x1FFF`) and stock riser `V4.06`. |
| [docs/ea-ps2000-firmware-background.md](docs/ea-ps2000-firmware-background.md) | Hardware architecture, firmware lineage, and reverse-engineering reference. |
| [CHANGELOG.md](CHANGELOG.md) | Complete milestone-by-milestone engineering log and rationale. |
| `backups/` *(gitignored)* | Local archives of original stock front (`V3.02`), bootloader, `FLASH_CAL`, and CH1/CH2 riser (`V4.06`) binaries. |

## Flashing & Stock Rollback

```powershell
# Flash front MCU (hands-free via 0xB000 updater)
python tools/flash_front.py build/dumper/ps2342_open.bin

# Flash CH1 or CH2 riser MCU (NO CRP + CRC-32 verified via 0xB000 updater v0.2.0)
python tools/flash_riser.py --ch 2 build/riser/riser_open_flash.bin
python tools/flash_riser.py --ch 1 build/riser/riser_open_flash.bin

# 1-command rollback to archived stock firmware (front V3.02 + risers V4.06)
python tools/flash_riser.py --ch 2 --no-reboot backups/riser_ch2_flash_32k.bin
python tools/flash_riser.py --ch 1 --no-reboot backups/riser_ch1_flash_32k.bin
python tools/flash_front.py backups/ps2342-06b_v3.02_stock.bin
```

## Safety Warnings

- **Mains & stored energy:** Opening the PS 2342-06B chassis exposes mains AC and high-voltage bulk capacitors. Disconnect mains and verify discharge before touching internal boards.
- **Floating riser grounds:** Each main output riser (`CH1`, `CH2`) sits at its own isolated output potential. Never attach a mains-earth-referenced probe or scope ground clip to a powered riser without galvanic isolation.
- **Never touch read-only factory regions:** Front bootloader (`0x0000..0x1FFF`), front `FLASH_CAL` (`0xE000..0xEFFF`), and both risers' internal EEPROM (`0x00..0x7F`) are permanently untouched; all riser Flash images hard-pin `NO CRP` (`0x02FC = 0xFFFFFFFF`).
- **Hardware generation mismatch:** Never flash 2020+ TFT-model EA firmware onto a legacy blue-LCD segment-display PS 2000 B unit.
