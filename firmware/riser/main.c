#include "chip.h"
#include "riser_ee.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

const uint32_t OscRateIn = 12000000;
const uint32_t ExtRateIn = 0;

#define RISER_OPEN_FW_VER 508U   // 0x01FC = OpenRiser v5.08 (N13 zeroed V_set preload on OFF PWM reconf + slew)

// Status bits (exact match with stock V4.06 0x17 frame)
#define RSTAT_OUT_ON      (1U << 0)
#define RSTAT_CC          (1U << 2)
#define RSTAT_OVP         (1U << 4)
#define RSTAT_OCP         (1U << 5)
#define RSTAT_OPP         (1U << 6)
#define RSTAT_OT          (1U << 7)
#define RSTAT_ALARM_MASK  (RSTAT_OVP | RSTAT_OCP | RSTAT_OPP | RSTAT_OT)

// 0x16 control byte bits (bit 7 identifies OpenFront >= 0.5.2; stock V3.02 sends 0x00..0x03)
#define RCTRL_OUT_ON      (1U << 0)
#define RCTRL_ACK         (1U << 1)
#define RCTRL_OPEN_FRONT  (1U << 7)

// 0x17 byte 6 extra flags (verified unused by stock V3.02 at 0x8348..0x8386)
#define REXTRA_SYNC_REQ   (1U << 0) // Fresh boot/reset awaiting OpenFront re-sync ack
#define REXTRA_WDT_BOOT   (1U << 1) // Previous reset was caused by WWDT
#define REXTRA_COMM_LOST  (1U << 2) // Latched comms timeout (>1.5 s after link was active)
#define REXTRA_FAULT_INJ  (1U << 3) // Guarded fault injection currently active
#define REXTRA_NTC_FAULT  (1U << 4) // NTC open/short plausibility fault

// Stock V4.06 verified OTP hysteresis thresholds (AD7 NTC, lower = hotter)
#define OTP_TRIP_THRES       0x3300U // 13,056
#define OTP_CLEAR_THRES      0x3A00U // 14,848
#define NTC_OS16_MIN         512U    // Shorted NTC floor (~0.8% FS)
#define NTC_OS16_MAX         64000U  // Open NTC ceiling (~97.7% FS)
#define PMAX_ABS_MAX         4762U   // 120.0 W upper clamp (prevents pmax + 100 u16 wrap)
#define OPP_DEBOUNCE_MS      500U
#define COMM_TIMEOUT_MS      1500U
#define FAULT_INJ_TIMEOUT_MS 10000U  // Auto-expire guarded fault injection after 10 s

static riser_ee_id_t  s_id;
static riser_ee_cal_t s_cal;
static riser_ee_cal_t s_cal_work;    // Main-loop atomic snapshot of s_cal
static riser_ee_cal_t s_factory_cal;
static riser_ee_sp_t  s_sp;
static volatile int16_t s_k2_vset = 0; // Symmetric quadratic mid-scale bow trim [-500..+500]
static volatile int16_t s_k2_vact = 0;
static int16_t          s_k2_vset_w = 0;
static int16_t          s_k2_vact_w = 0;
static volatile uint16_t s_v_slew_cps = 0; // 0=instant, else raw V counts/sec (1..65535)
static volatile uint16_t s_p_soft     = 0; // 0=off, else soft power cap raw (1..4762; 3968=100W)
static volatile uint16_t s_inj_flags    = 0; // Guarded test injection: bit0=OPP, bit1=OTP, bit2=WDT
static volatile uint16_t s_inj_temp     = 0; // Synthetic temp_cal when bit1 set (< OTP_TRIP_THRES)
static volatile uint32_t s_inj_start_ms = 0; // Timestamp for 10 s auto-expiry
static volatile uint16_t s_wdt_reset    = 0; // 1 if previous reset was caused by WWDT
static volatile bool     s_sync_needed  = true;  // Set at boot; cleared by OpenFront OBJ 0x22 sync-ack
static volatile bool     s_comm_lost    = false; // Latched on comm loss after s_comm_seen
static volatile bool     s_open_front   = false; // Set when front sends RCTRL_OPEN_FRONT (0x80)
static volatile bool     s_ntc_fault    = false; // Latched when AD7 is outside NTC plausibility window
static volatile uint16_t s_v_min        = 0; // Latched min voltage raw while ON
static volatile uint16_t s_i_peak       = 0; // Latched peak current raw
static volatile bool     s_peak_armed   = false;
static volatile bool     s_peak_reset   = false;
static uint32_t          s_v_ramp_m     = 0; // Slew accumulator in milli-counts (raw * 1000)
static uint8_t           s_slew_holdoff = 0; // M7: 3-pass (~16.5 ms) RC discharge holdoff before PIO0_17 ON
static uint32_t          s_i_pcap_q8    = 0; // IIR-damped power-foldback current cap (raw << 8)

static volatile uint32_t s_ms           = 0;
static volatile uint32_t s_last_rx_ms   = 0;
static volatile bool     s_comm_seen    = false;
static volatile bool     s_out_req      = false;
static volatile bool     s_ack_req      = false;
static volatile uint16_t s_v_set        = 0;
static volatile uint16_t s_i_set        = 0;
static volatile uint16_t s_ovp          = 28160;
static volatile uint16_t s_ocp          = 28160;
static uint8_t           s_pwm_bits     = 13; // Active timer resolution (mutated only in main loop)
static volatile uint8_t  s_pwm_req      = 13; // Pending resolution request from UART ISR
static volatile bool     s_pwm_reconf   = false;

static volatile uint8_t  s_status       = 0;
static volatile uint16_t s_v_act        = 0;
static volatile uint16_t s_i_act        = 0;
static volatile int32_t  s_i_signed     = 0;
static volatile uint16_t s_temp_cal     = 20000;
static volatile uint16_t s_therm_pwm    = 0;
static volatile uint16_t s_adc_os16[8]; // Coherent 16-bit oversampled ADC snapshot (0..65520)

// 3-sample median history + 16-bit fixed-point IIR state per ADC channel
static uint16_t s_med_hist[8][3];
static uint32_t s_iir_acc[8];
static bool     s_iir_init[8];
static uint16_t s_opp_cnt = 0;
static bool     s_ot_latched = false;
static bool     s_cc_mode = false;

static uint8_t  s_rxbuf[20];
static uint8_t  s_rxlen = 0;
static uint32_t s_rx_last_ms = 0;

void SystemInit(void) {
    // LPC1315 riser uses internal 12 MHz IRC x 6 = 72 MHz (no external XTAL)
    Chip_SetupIrcClocking();
}

static inline void output_hw_enable(bool on) {
    // PIO0_17 active-LOW enable (HIGH = output disabled, verified in V4.06 0x1F64)
    LPC_GPIO_PORT->B[0][17] = on ? 0 : 1;
}

static uint8_t sum8(const uint8_t *b, uint32_t n) {
    uint32_t s = 0;
    for (uint32_t i = 0; i < n; i++) s += b[i];
    return (uint8_t)s;
}

static uint32_t iap_ee_read_ro(uint32_t eeaddr, void *dst, uint32_t len) {
    EEPROM_READ_COMMAND_T cmd = {
        .cmd = FLASH_EEPROM_READ,
        .eepromAddr = eeaddr,
        .ramAddr = (uint32_t)dst,
        .byteNum = len,
        .cclk = 72000
    };
    EEPROM_READ_OUTPUT_T out;
    __disable_irq();
    Chip_EEPROM_Read(&cmd, &out);
    __enable_irq();
    return out.status;
}

static inline void riser_wdt_init_250ms(void) {
    // Capture prior WWDT timeout flag before arming (clears WDTOF & SYSCTL WDT latch)
    Chip_Clock_EnablePeriphClock(SYSCTL_CLOCK_WDT);
    s_wdt_reset = ((LPC_WWDT->MOD & WWDT_WDMOD_WDTOF) || (LPC_SYSCTL->SYSRSTSTAT & (1UL << 2))) ? 1U : 0U;
    LPC_SYSCTL->SYSRSTSTAT = (1UL << 2);

    // 12 MHz IRC / 4 = 3 MHz WDT tick -> 750,000 ticks = 250 ms timeout
    LPC_WWDT->CLKSEL = WWDT_CLKSRC_IRC;
    LPC_WWDT->TC     = 750000UL;
    LPC_WWDT->WINDOW = 0xFFFFFFUL;
    LPC_WWDT->MOD    = WWDT_WDMOD_WDEN | WWDT_WDMOD_WDRESET;
    __disable_irq();
    LPC_WWDT->FEED = 0xAA;
    LPC_WWDT->FEED = 0x55;
    __enable_irq();
}

static inline void riser_wdt_feed(void) {
    __disable_irq();
    LPC_WWDT->FEED = 0xAA;
    LPC_WWDT->FEED = 0x55;
    __enable_irq();
}

// Symmetric quadratic bow peaking at x=12800 (0 at 0 and 25600); ~1.0-1.8 mV/LSB at 21 V
static int32_t quad_bow(uint32_t x, int16_t k2) {
    if (k2 == 0 || x == 0 || x >= 25600U) return 0;
    uint32_t q = (x * (25600U - x)) >> 12; // max 40,000
    int32_t prod = (int32_t)q * (int32_t)k2;
    return (prod >= 0) ? ((prod + 32768) >> 16) : -((-prod + 32768) >> 16);
}

// Native 14-bit PWM calibration (matches stock V4.06 0x13A4) + optional quadratic VSET trim
static uint32_t cal_pwm14(riser_cal_id_t id, uint32_t setpt) {
    if (setpt == 0) return 0;
    uint32_t scaled = (uint32_t)(((uint64_t)setpt * (uint64_t)s_cal_work.cal[id].gain + 0x8000ULL) >> 16);
    int32_t res = (int32_t)scaled + s_cal_work.cal[id].offset;
    if (id == CAL_VOLT_SET && s_k2_vset_w != 0) res += quad_bow(setpt, s_k2_vset_w);
    if (res < 0) return 0;
    if (res > 16383) return 16383;
    return (uint32_t)res;
}

// Calibrated ADC conversion from 16-bit oversampled reading + optional quadratic VACT trim
static int32_t cal_adc_signed(riser_cal_id_t id, uint16_t os16) {
    uint32_t scaled = (uint32_t)(((uint64_t)os16 * (uint64_t)s_cal_work.cal[id].gain + 0x10000ULL) >> 17);
    int32_t res = (int32_t)scaled + s_cal_work.cal[id].offset;
    if (id == CAL_VOLT_READ && s_k2_vact_w != 0 && res > 0) res += quad_bow((uint32_t)res, s_k2_vact_w);
    return res;
}

static void pwm_write_channel(LPC_TIMER_T *tmr, uint8_t mat, uint32_t duty14) {
    uint8_t bits = s_pwm_bits;
    uint32_t max_val = (1UL << bits) - 1UL;
    uint32_t shift   = 14U - bits;
    uint32_t d       = (shift > 0) ? ((duty14 + (1UL << (shift - 1U))) >> shift) : duty14;
    if (d > max_val) d = max_val;
    // Inverted PWM duty (MRx = max_val - d)
    Chip_TIMER_SetMatch(tmr, mat, (int32_t)(max_val - d));
}

static void pwm_update_all(uint16_t v_set, uint16_t i_set, uint16_t therm_pwm) {
    pwm_write_channel(LPC_TIMER32_1, 1, cal_pwm14(CAL_VOLT_SET, v_set));
    pwm_write_channel(LPC_TIMER16_1, 0, cal_pwm14(CAL_CURR_SET, i_set));
    pwm_write_channel(LPC_TIMER32_1, 0, cal_pwm14(CAL_AUX1_SET, therm_pwm));
}

static void pwm_configure_timers(uint8_t bits, uint16_t v_init, uint16_t i_init, uint16_t therm_init) {
    if (bits != 10 && bits != 12 && bits != 13 && bits != 14) bits = 13;
    s_pwm_bits = bits;
    uint32_t period = (1UL << bits) - 1UL;
    // PR=1 for 10-bit (35.16 kHz exact match to stock V4.06); PR=0 for 12/13/14-bit (17.58/8.79/4.39 kHz)
    uint32_t prescale = (bits == 10) ? 1UL : 0UL;

    LPC_TIMER_T *tmrs[3] = { LPC_TIMER16_0, LPC_TIMER16_1, LPC_TIMER32_1 };
    for (int i = 0; i < 3; i++) {
        Chip_TIMER_Init(tmrs[i]);
        Chip_TIMER_Reset(tmrs[i]);
        Chip_TIMER_PrescaleSet(tmrs[i], prescale);
        Chip_TIMER_SetMatch(tmrs[i], 0, (int32_t)period);
        Chip_TIMER_SetMatch(tmrs[i], 1, (int32_t)period);
        Chip_TIMER_SetMatch(tmrs[i], 3, (int32_t)period);
        Chip_TIMER_ResetOnMatchEnable(tmrs[i], 3);
        tmrs[i]->PWMC = (1U << 0) | (1U << 1);
    }
    // Preload calibrated MRs before enabling timers (eliminates H2 wrong-duty/dropout window)
    pwm_write_channel(LPC_TIMER16_0, 0, cal_pwm14(CAL_AUX2_SET, 25600U));
    pwm_update_all(v_init, i_init, therm_init);
    for (int i = 0; i < 3; i++) {
        Chip_TIMER_Enable(tmrs[i]);
    }
}

// 1 ms SysTick: heartbeat on PIO0_1 (exact match to stock V4.06 0x050C) + millisecond clock
void SysTick_Handler(void) {
    s_ms++;
    LPC_GPIO_PORT->B[0][1] = (uint8_t)(s_ms & 1U);
}

static uint16_t median3(uint16_t a, uint16_t b, uint16_t c) {
    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (b > c) { uint16_t t = b; b = c; c = t; }
    if (a > b) { uint16_t t = a; a = b; b = t; }
    return b;
}

static uint16_t adc_sample_oversampled16(uint8_t ch, uint16_t *raw16_out) {
    // Select channel & wait ~100 cycles for high-Z op-amp MUX settling (matches stock V4.06 0x1978)
    uint32_t cr_base = (LPC_ADC->CR & 0x0000FF00UL) | ADC_CR_CH_SEL(ch);
    LPC_ADC->CR = cr_base;
    for (volatile uint32_t d = 0; d < 40U; d++) {}

    // 32 polled 12-bit conversions @ 1.0 MHz (sum max 32*4095 = 131,040 -> >> 1 = 0..65,520)
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 32U; i++) {
        LPC_ADC->CR = cr_base | ADC_CR_START_NOW;
        uint32_t dr;
        uint32_t guard = 5000U;
        do {
            dr = LPC_ADC->DR[ch];
        } while (!ADC_DR_DONE(dr) && --guard);
        sum += ADC_DR_RESULT(dr);
    }
    LPC_ADC->CR = cr_base;
    uint16_t raw16 = (uint16_t)((sum + 1U) >> 1);
    if (raw16_out) *raw16_out = raw16; // M6: unfiltered 180 Hz 32x-oversampled reading

    // 3-sample median + shift-3 IIR smoothing (tau = 8 scans ~ 44 ms)
    s_med_hist[ch][2] = s_med_hist[ch][1];
    s_med_hist[ch][1] = s_med_hist[ch][0];
    s_med_hist[ch][0] = raw16;
    if (!s_iir_init[ch]) {
        s_med_hist[ch][1] = raw16;
        s_med_hist[ch][2] = raw16;
        s_iir_acc[ch]     = (uint32_t)raw16 << 3;
        s_iir_init[ch]    = true;
    }
    uint16_t med = median3(s_med_hist[ch][0], s_med_hist[ch][1], s_med_hist[ch][2]);
    int32_t diff = ((int32_t)med << 3) - (int32_t)s_iir_acc[ch];
    s_iir_acc[ch] = (uint32_t)((int32_t)s_iir_acc[ch] + (diff >> 3));
    return (uint16_t)((s_iir_acc[ch] + 4U) >> 3);
}

static void uart_send_buf(const uint8_t *buf, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) {
        while (!(LPC_USART->LSR & UART_LSR_THRE)) {}
        LPC_USART->THR = buf[i];
    }
}

static void handle_frame(void) {
    uint8_t hdr = s_rxbuf[0];
    uint8_t len = hdr & 0x0FU;

    if ((hdr & 0xF0U) == 0x10U && len == 6U) {
        s_last_rx_ms = s_ms;
        s_comm_seen  = true;
        uint8_t ctrl = s_rxbuf[1];
        if (ctrl & RCTRL_OPEN_FRONT) s_open_front = true;
        uint16_t nv  = (uint16_t)((s_rxbuf[2] << 8) | s_rxbuf[3]);
        uint16_t ni  = (uint16_t)((s_rxbuf[4] << 8) | s_rxbuf[5]);
        if (nv > 25600U) nv = 25600U;
        if (ni > 25600U) ni = 25600U;

        s_v_set = nv;
        s_i_set = ni;
        if (ctrl & RCTRL_ACK) s_ack_req = true;
        s_out_req = (ctrl & RCTRL_OUT_ON) != 0;

        uint8_t extra = 0;
        if (s_sync_needed) extra |= REXTRA_SYNC_REQ;
        if (s_wdt_reset)   extra |= REXTRA_WDT_BOOT;
        if (s_comm_lost)   extra |= REXTRA_COMM_LOST;
        if (s_inj_flags)   extra |= REXTRA_FAULT_INJ;
        if (s_ntc_fault)   extra |= REXTRA_NTC_FAULT;

        uint8_t resp[8] = {
            0x17,
            s_status,
            (uint8_t)(s_v_act >> 8), (uint8_t)(s_v_act & 0xFF),
            (uint8_t)(s_i_act >> 8), (uint8_t)(s_i_act & 0xFF),
            extra,
            0x00
        };
        resp[7] = sum8(resp, 7);
        uart_send_buf(resp, 8);
        return;
    }

    if ((hdr & 0xF0U) == 0x80U) {
        uint8_t obj = s_rxbuf[1];
        uint8_t resp[20];
        uint32_t rlen = 2;
        resp[1] = obj;

        if (len == 2U) { // GET
            switch (obj) {
            case 0x00:
                memcpy(&resp[rlen], s_id.model_name, 13);
                rlen += 13;
                break;
            case 0x01:
                resp[rlen++] = (uint8_t)(RISER_OPEN_FW_VER >> 8);
                resp[rlen++] = (uint8_t)(RISER_OPEN_FW_VER & 0xFF);
                break;
            case 0x02:
                resp[rlen++] = (uint8_t)(s_id.hw_rev >> 8);
                resp[rlen++] = (uint8_t)(s_id.hw_rev & 0xFF);
                break;
            case 0x03:
                resp[rlen++] = (uint8_t)(s_ovp >> 8);
                resp[rlen++] = (uint8_t)(s_ovp & 0xFF);
                break;
            case 0x04:
                resp[rlen++] = (uint8_t)(s_ocp >> 8);
                resp[rlen++] = (uint8_t)(s_ocp & 0xFF);
                break;
            case 0x05:
                resp[rlen++] = s_status;
                break;
            case 0x09:
                resp[rlen++] = (uint8_t)(s_v_set >> 8);
                resp[rlen++] = (uint8_t)(s_v_set & 0xFF);
                break;
            case 0x0A:
                resp[rlen++] = (uint8_t)(s_i_set >> 8);
                resp[rlen++] = (uint8_t)(s_i_set & 0xFF);
                break;
            case 0x0C: case 0x0D: case 0x0E: case 0x0F:
            case 0x10: case 0x11: case 0x12: case 0x13: {
                uint8_t idx = (uint8_t)(obj - 0x0CU);
                uint32_t g = s_cal.cal[idx].gain;
                uint32_t o = (uint32_t)s_cal.cal[idx].offset;
                resp[rlen++] = (uint8_t)(g >> 24); resp[rlen++] = (uint8_t)(g >> 16);
                resp[rlen++] = (uint8_t)(g >> 8);  resp[rlen++] = (uint8_t)(g);
                resp[rlen++] = (uint8_t)(o >> 24); resp[rlen++] = (uint8_t)(o >> 16);
                resp[rlen++] = (uint8_t)(o >> 8);  resp[rlen++] = (uint8_t)(o);
                break;
            }
            case 0x15:
                resp[rlen++] = (uint8_t)(s_id.max_out_power >> 8);
                resp[rlen++] = (uint8_t)(s_id.max_out_power & 0xFF);
                break;
            case 0x18: // Raw 16-bit oversampled ADC [V_os16, I_os16]
                resp[rlen++] = (uint8_t)(s_adc_os16[5] >> 8);
                resp[rlen++] = (uint8_t)(s_adc_os16[5] & 0xFF);
                resp[rlen++] = (uint8_t)(s_adc_os16[1] >> 8);
                resp[rlen++] = (uint8_t)(s_adc_os16[1] & 0xFF);
                break;
            case 0x19: { // Signed unclamped I_act (int32 BE)
                uint32_t u = (uint32_t)s_i_signed;
                resp[rlen++] = (uint8_t)(u >> 24); resp[rlen++] = (uint8_t)(u >> 16);
                resp[rlen++] = (uint8_t)(u >> 8);  resp[rlen++] = (uint8_t)(u);
                break;
            }
            case 0x1A: // PWM resolution bits (10, 12, 13, or 14)
                resp[rlen++] = 0;
                resp[rlen++] = s_pwm_bits;
                break;
            case 0x1B: // Thermal telemetry [temp_cal, thermal_pwm]
                resp[rlen++] = (uint8_t)(s_temp_cal >> 8);
                resp[rlen++] = (uint8_t)(s_temp_cal & 0xFF);
                resp[rlen++] = (uint8_t)(s_therm_pwm >> 8);
                resp[rlen++] = (uint8_t)(s_therm_pwm & 0xFF);
                break;
            case 0x1D: // Aux ADC telemetry [AD0_ref_os16, AD6_loop_os16]
                resp[rlen++] = (uint8_t)(s_adc_os16[0] >> 8);
                resp[rlen++] = (uint8_t)(s_adc_os16[0] & 0xFF);
                resp[rlen++] = (uint8_t)(s_adc_os16[6] >> 8);
                resp[rlen++] = (uint8_t)(s_adc_os16[6] & 0xFF);
                break;
            case 0x1E: { // Quadratic voltage bow trims [k2_vset (i16 BE), k2_vact (i16 BE)]
                uint16_t ks = (uint16_t)s_k2_vset;
                uint16_t ka = (uint16_t)s_k2_vact;
                resp[rlen++] = (uint8_t)(ks >> 8); resp[rlen++] = (uint8_t)(ks & 0xFF);
                resp[rlen++] = (uint8_t)(ka >> 8); resp[rlen++] = (uint8_t)(ka & 0xFF);
                break;
            }
            case 0x1F: // Voltage slew-rate limit (raw counts/sec, 0=instant)
                resp[rlen++] = (uint8_t)(s_v_slew_cps >> 8);
                resp[rlen++] = (uint8_t)(s_v_slew_cps & 0xFF);
                break;
            case 0x20: // Soft constant-power envelope (raw power units, 0=off)
                resp[rlen++] = (uint8_t)(s_p_soft >> 8);
                resp[rlen++] = (uint8_t)(s_p_soft & 0xFF);
                break;
            case 0x21: // Guarded fault-injection test state [flags, inj_temp]
                resp[rlen++] = (uint8_t)(s_inj_flags >> 8);
                resp[rlen++] = (uint8_t)(s_inj_flags & 0xFF);
                resp[rlen++] = (uint8_t)(s_inj_temp >> 8);
                resp[rlen++] = (uint8_t)(s_inj_temp & 0xFF);
                break;
            case 0x22: // Watchdog reset flag captured at boot (0=normal, 1=WDT reset)
                resp[rlen++] = (uint8_t)(s_wdt_reset >> 8);
                resp[rlen++] = (uint8_t)(s_wdt_reset & 0xFF);
                break;
            case 0x23: { // 180 Hz latched [v_min_raw, i_peak_raw] (non-destructive read)
                uint16_t vm = s_peak_armed ? s_v_min  : 0U;
                uint16_t ip = s_peak_armed ? s_i_peak : 0U;
                resp[rlen++] = (uint8_t)(vm >> 8); resp[rlen++] = (uint8_t)(vm & 0xFF);
                resp[rlen++] = (uint8_t)(ip >> 8); resp[rlen++] = (uint8_t)(ip & 0xFF);
                break;
            }
            default:
                resp[rlen++] = 0; resp[rlen++] = 0;
                break;
            }
        } else if (len == 4U) { // SET u16
            uint16_t val = (uint16_t)((s_rxbuf[2] << 8) | s_rxbuf[3]);
            uint16_t echo = 0xFFFFU; // Reject by default unless handled
            if (obj == 0x03 && val <= 28160U) {
                s_ovp = val;
                echo = val;
            } else if (obj == 0x04 && val <= 28160U) {
                s_ocp = val;
                echo = val;
            } else if (obj == 0x1A && !(s_status & RSTAT_OUT_ON) &&
                       (val == 10U || val == 12U || val == 13U || val == 14U)) {
                s_pwm_req = (uint8_t)val;
                s_pwm_reconf = true;
                echo = val;
            } else if (obj == 0x1C && val == 1U) {
                s_cal = s_factory_cal;
                s_k2_vset = 0;
                s_k2_vact = 0;
                echo = val;
            } else if (obj == 0x1F) {
                s_v_slew_cps = val;
                echo = val;
            } else if (obj == 0x20 && val <= PMAX_ABS_MAX) {
                s_p_soft = val;
                echo = val;
            } else if (obj == 0x22 && (val == 0U || val == 1U)) {
                // val=1: sync-ack only (preserves s_wdt_reset for diagnostics); val=0: clear both
                s_sync_needed = false;
                if (val == 0U) s_wdt_reset = 0U;
                echo = val;
            } else if (obj == 0x23 && val == 0U) {
                s_peak_reset = true;
                s_peak_armed = false;
                s_v_min = 0U;
                s_i_peak = 0U;
                echo = val;
            }
            resp[rlen++] = (uint8_t)(echo >> 8);
            resp[rlen++] = (uint8_t)(echo & 0xFF);
        } else if (len == 6U && obj == 0x1EU) { // SET 4-byte quadratic bow trims
            int16_t ks = (int16_t)((s_rxbuf[2] << 8) | s_rxbuf[3]);
            int16_t ka = (int16_t)((s_rxbuf[4] << 8) | s_rxbuf[5]);
            if (ks >= -500 && ks <= 500 && ka >= -500 && ka <= 500) {
                s_k2_vset = ks;
                s_k2_vact = ka;
                resp[rlen++] = 0;
            } else {
                resp[rlen++] = 1;
            }
        } else if (len == 6U && obj == 0x21U) { // SET 4-byte guarded fault-injection test
            uint16_t fl = (uint16_t)((s_rxbuf[2] << 8) | s_rxbuf[3]);
            uint16_t tv = (uint16_t)((s_rxbuf[4] << 8) | s_rxbuf[5]);
            if (fl == 0U) {
                s_inj_flags = 0U;
                s_inj_temp  = 0U;
                resp[rlen++] = 0;
            } else if (fl == 1U || fl == 4U) { // OPP or WDT test trigger
                s_inj_flags    = fl;
                s_inj_temp     = 0U;
                s_inj_start_ms = s_ms;
                resp[rlen++] = 0;
            } else if (fl == 2U && tv > 0U && tv < OTP_TRIP_THRES) { // Hot-only OTP injection
                s_inj_flags    = 2U;
                s_inj_temp     = tv;
                s_inj_start_ms = s_ms;
                resp[rlen++] = 0;
            } else {
                resp[rlen++] = 1; // Reject cold OTP or invalid flags
            }
        } else if (len == 10U && obj >= 0x0CU && obj <= 0x13U) { // SET 8-byte RAM cal (VSET/ISET/VACT/IACT only)
            uint8_t idx = (uint8_t)(obj - 0x0CU);
            uint32_t g = ((uint32_t)s_rxbuf[2] << 24) | ((uint32_t)s_rxbuf[3] << 16) |
                         ((uint32_t)s_rxbuf[4] << 8)  | ((uint32_t)s_rxbuf[5]);
            int32_t  o = (int32_t)(((uint32_t)s_rxbuf[6] << 24) | ((uint32_t)s_rxbuf[7] << 16) |
                                   ((uint32_t)s_rxbuf[8] << 8)  | ((uint32_t)s_rxbuf[9]));
            // Defense-in-depth (L14): allow only VSET(0), ISET(1), VACT(4), IACT(5) within safe bounds
            bool ok_idx = (idx == 0U || idx == 1U || idx == 4U || idx == 5U);
            if (ok_idx && g >= 10000U && g <= 120000U && o >= -8000 && o <= 8000) {
                s_cal.cal[idx].gain   = g;
                s_cal.cal[idx].offset = o;
                resp[rlen++] = 0;
            } else {
                resp[rlen++] = 1;
            }
        }

        resp[0] = (uint8_t)(0x80U | (rlen & 0x0FU));
        resp[rlen] = sum8(resp, rlen);
        uart_send_buf(resp, rlen + 1U);
    }
}

void UART_IRQHandler(void) {
    (void)LPC_USART->IIR;
    uint32_t now = s_ms;
    // Time-based frame resync (L2): discard stale partial frames > 2 ms old
    if (s_rxlen > 0U && (uint32_t)(now - s_rx_last_ms) > 2U) {
        s_rxlen = 0U;
    }
    while (LPC_USART->LSR & UART_LSR_RDR) {
        uint8_t b = (uint8_t)LPC_USART->RBR;
        s_rx_last_ms = now;
        if (s_rxlen < sizeof(s_rxbuf)) s_rxbuf[s_rxlen++] = b;
    }
    if (s_rxlen >= 3U) {
        uint8_t want = (uint8_t)((s_rxbuf[0] & 0x0FU) + 1U);
        if (want < 3U || want > sizeof(s_rxbuf)) {
            s_rxlen = 0U;
        } else if (s_rxlen >= want) {
            if (sum8(s_rxbuf, want - 1U) == s_rxbuf[want - 1U]) {
                handle_frame();
            }
            s_rxlen = 0U;
        }
    }
}

static void eval_protections_and_control(uint32_t dt_ms, uint16_t v, uint16_t i, int32_t i_sgn,
                                         uint16_t v_fast, uint16_t i_fast,
                                         uint16_t temp, const uint16_t os16[8]) {
    // Atomic snapshot of ISR-written control inputs
    __disable_irq();
    uint16_t v_set       = s_v_set;
    uint16_t i_set       = s_i_set;
    uint16_t ovp         = s_ovp;
    uint16_t ocp         = s_ocp;
    uint16_t v_slew_cps  = s_v_slew_cps;
    uint16_t p_soft      = s_p_soft;
    uint16_t inj_flags   = s_inj_flags;
    uint16_t inj_temp    = s_inj_temp;
    uint32_t inj_start   = s_inj_start_ms;
    bool     out_req     = s_out_req;
    bool     ack_req     = s_ack_req;
    bool     peak_rst    = s_peak_reset;
    bool     peak_armed  = s_peak_armed;
    uint16_t v_min       = s_v_min;
    uint16_t i_peak      = s_i_peak;
    bool     seen        = s_comm_seen;
    uint32_t last_rx     = s_last_rx_ms;
    bool     open_front  = s_open_front;
    bool     sync_needed = s_sync_needed;
    bool     comm_lost   = s_comm_lost;
    bool     wdt_boot    = (s_wdt_reset != 0U);
    s_ack_req            = false;
    s_peak_reset         = false;
    __enable_irq();

    // Auto-expire guarded fault injection after 10 s (M2)
    if (inj_flags != 0U && (uint32_t)(s_ms - inj_start) >= FAULT_INJ_TIMEOUT_MS) {
        inj_flags = 0U;
        __disable_irq();
        s_inj_flags = 0U;
        __enable_irq();
    }

    bool comm_alive = seen && ((uint32_t)(s_ms - last_rx) < COMM_TIMEOUT_MS);
    // Latch comm loss only after link was previously active (M1 + R2)
    if (seen && !comm_alive) {
        comm_lost = true;
        out_req   = false;
        inj_flags = 0U;
        __disable_irq();
        s_comm_lost = true;
        s_out_req   = false;
        s_inj_flags = 0U;
        __enable_irq();
    }

    uint8_t st = s_status;
    uint16_t pmax = (s_id.max_out_power > 0U && s_id.max_out_power <= PMAX_ABS_MAX)
                    ? s_id.max_out_power : PMAX_ABS_MAX;
    uint16_t p = (uint16_t)(((uint32_t)v * (uint32_t)i) >> 16);
    if (inj_flags & 1U) p = (uint16_t)(pmax + 100U); // Guarded OPP test injection
    if (inj_flags & 2U) temp = inj_temp;             // Guarded hot-only OTP injection
    bool tripped = false;

    // 1. OVP (active EVEN when output is OFF - exact match to stock V4.06 0x18B8)
    if (v >= ovp) {
        st |= RSTAT_OVP;
        tripped = true;
    }
    // 2. OCP (when output ON)
    if ((st & RSTAT_OUT_ON) && i >= ocp) {
        st |= RSTAT_OCP;
        tripped = true;
    }
    // 3. OPP (500 ms debounce against clamped EEPROM max_out_power)
    if (p > pmax) {
        if (s_opp_cnt < OPP_DEBOUNCE_MS) s_opp_cnt = (uint16_t)(s_opp_cnt + dt_ms);
        if (s_opp_cnt >= OPP_DEBOUNCE_MS) {
            st |= RSTAT_OPP;
            tripped = true;
        }
    } else {
        s_opp_cnt = 0;
    }
    // 4. OTP with exact stock V4.06 hysteresis (< 0x3300 trip, > 0x3A00 clear) + NTC plausibility (L1)
    uint16_t ntc_os16 = os16[7];
    bool ntc_bad = !(inj_flags & 2U) && (ntc_os16 < NTC_OS16_MIN || ntc_os16 > NTC_OS16_MAX || temp == 0U);
    if (ntc_bad) {
        s_ntc_fault  = true;
        s_ot_latched = true;
        st |= RSTAT_OT;
        tripped = true;
    } else if (s_ntc_fault) {
        if (ntc_os16 >= (NTC_OS16_MIN + 256U) && ntc_os16 <= (NTC_OS16_MAX - 512U) && temp > OTP_CLEAR_THRES) {
            s_ntc_fault = false;
        } else {
            st |= RSTAT_OT;
        }
    }
    if (!s_ntc_fault) {
        if (s_ot_latched) {
            if (temp > OTP_CLEAR_THRES) {
                s_ot_latched = false;
                st &= (uint8_t)~RSTAT_OT;
            } else {
                st |= RSTAT_OT;
            }
        } else if (temp != 0U && temp < OTP_TRIP_THRES) {
            s_ot_latched = true;
            st |= RSTAT_OT;
            tripped = true;
        }
    }

    if (tripped) {
        out_req = false;
        __disable_irq();
        s_out_req = false;
        __enable_irq();
    }

    // 5. Thermal PWM curve on PIO0_13 (exact stock V4.06 0x1C50); force max on OTP inj / NTC fault
    int32_t t_pwm = 2 * (25600 - (int32_t)temp);
    if (t_pwm < 0) t_pwm = 0;
    if (temp < 16384U) {
        t_pwm += 20 * (16384 - (int32_t)temp);
    }
    if (t_pwm > 45056) t_pwm = 45056;
    uint16_t therm_pwm = ((inj_flags & 2U) || s_ntc_fault) ? 45056U : (uint16_t)t_pwm;

    // 6. Alarm-clear live gate (exact stock V4.06 0x1BF8) + comm-loss latch clear
    if (ack_req) {
        if (p <= pmax && v < ovp && i < ocp && !s_ot_latched) {
            st &= (uint8_t)~RSTAT_ALARM_MASK;
        }
        if (comm_alive) comm_lost = false;
    }
    // R1 stock-front fallback: clear comm-loss / WDT block on explicit OFF cycle only AFTER stock front is seen
    if (seen && !open_front && !out_req) {
        if (comm_alive) comm_lost = false;
        if (wdt_boot) {
            wdt_boot = false;
            __disable_irq();
            s_wdt_reset = 0U;
            __enable_irq();
        }
    }

    // 7. Comms watchdog + H1 sync interlock (R1: strict on OpenFront, safe-OFF on stock WDT boot)
    bool prev_on    = (st & RSTAT_OUT_ON) != 0;
    bool boot_block = open_front ? sync_needed : wdt_boot;
    bool want_on    = out_req && comm_alive && !comm_lost && !boot_block && ((st & RSTAT_ALARM_MASK) == 0);
    if (want_on) st |= RSTAT_OUT_ON;
    else         st &= (uint8_t)~RSTAT_OUT_ON;

    // 7b. Programmable voltage slew-rate soft-start (M7: keep V_set PWM=0 while OFF & delay PIO0_17 3 passes)
    uint16_t v_eff = v_set;
    bool hw_on = want_on && (v_set > 0);
    if (!want_on) {
        s_v_ramp_m = 0;
        if (v_slew_cps > 0U) {
            v_eff = 0U; // Keep V_set RC filter discharged while OFF
            s_slew_holdoff = 3U;
        } else {
            s_slew_holdoff = 0U;
        }
    } else if (v_slew_cps == 0U) {
        s_v_ramp_m = (uint32_t)v_set * 1000UL;
        s_slew_holdoff = 0U;
    } else if (s_slew_holdoff > 0U) {
        s_slew_holdoff--;
        v_eff = 0U;
        hw_on = false; // Allow RC reference to settle at 0 before enabling power stage
    } else {
        uint32_t tgt_m  = (uint32_t)v_set * 1000UL;
        uint32_t step_m = (uint32_t)v_slew_cps * dt_ms;
        if (s_v_ramp_m + step_m < tgt_m)      s_v_ramp_m += step_m;
        else if (s_v_ramp_m > tgt_m + step_m) s_v_ramp_m -= step_m;
        else                                  s_v_ramp_m  = tgt_m;
        v_eff = (uint16_t)((s_v_ramp_m + 500UL) / 1000UL);
    }
    // Hardware zero-volt gate (exact stock V4.06 0x1F4E: PIO0_17 disabled if V_set == 0 or holdoff)
    output_hw_enable(hw_on);

    // 7c. Soft constant-power foldback (critically damped shift-3 IIR, unconditionally stable)
    uint16_t i_eff = i_set;
    if (want_on && p_soft > 0) {
        uint32_t i_cap = (v > 0) ? (((uint32_t)p_soft << 16) / (uint32_t)v) : (uint32_t)i_set;
        if (i_cap > (uint32_t)i_set) i_cap = (uint32_t)i_set;
        if (!prev_on) {
            uint16_t v0 = (v_eff > 32U) ? v_eff : v_set;
            uint32_t i0 = (v0 > 0) ? (((uint32_t)p_soft << 16) / (uint32_t)v0) : (uint32_t)i_set;
            if (i0 > (uint32_t)i_set) i0 = (uint32_t)i_set;
            s_i_pcap_q8 = i0 << 8;
        } else {
            int32_t diff = (int32_t)(i_cap << 8) - (int32_t)s_i_pcap_q8;
            s_i_pcap_q8 = (uint32_t)((int32_t)s_i_pcap_q8 + (diff >> 3));
        }
        uint16_t i_filt = (uint16_t)((s_i_pcap_q8 + 128UL) >> 8);
        if (i_filt < i_eff) i_eff = i_filt;
    } else {
        s_i_pcap_q8 = (uint32_t)i_set << 8;
    }

    // 8. CC/CV hysteresis (1% = 256-count deadband, exact stock V4.06 0x13BC)
    if (want_on) {
        int32_t dv = (int32_t)v_eff - (int32_t)v;
        int32_t di = (int32_t)i_eff - (int32_t)i;
        if (di > 256 || di > dv)      s_cc_mode = false;
        else if (dv > 256 && dv > di) s_cc_mode = true;
    } else {
        s_cc_mode = false;
    }
    if (s_cc_mode) st |= RSTAT_CC;
    else           st &= (uint8_t)~RSTAT_CC;

    // 8b. True 180 Hz pre-median V_min / I_peak capture (M6: fresh arm on OFF->ON; stays latched)
    if (peak_rst || (!prev_on && want_on)) {
        if (want_on) { v_min = v_fast; i_peak = i_fast; peak_armed = true; }
        else         { v_min = 0;      i_peak = 0;      peak_armed = false; }
    } else if (want_on) {
        if (!peak_armed) { v_min = v_fast; i_peak = i_fast; peak_armed = true; }
        else {
            if (v_fast < v_min)  v_min  = v_fast;
            if (i_fast > i_peak) i_peak = i_fast;
        }
    } else if (peak_armed && i_fast > i_peak) {
        i_peak = i_fast;
    }

    // Publish coherent telemetry snapshot (incl. paired ADC channels A5) to UART ISR
    __disable_irq();
    s_status      = st;
    s_comm_lost   = comm_lost;
    s_v_act       = v;
    s_i_act       = i;
    s_i_signed    = i_sgn;
    s_temp_cal    = temp;
    s_therm_pwm   = therm_pwm;
    s_adc_os16[0] = os16[0];
    s_adc_os16[1] = os16[1];
    s_adc_os16[5] = os16[5];
    s_adc_os16[6] = os16[6];
    s_adc_os16[7] = os16[7];
    if (!s_peak_reset) {
        s_v_min      = v_min;
        s_i_peak     = i_peak;
        s_peak_armed = peak_armed;
    }
    __enable_irq();

    pwm_update_all(v_eff, i_eff, therm_pwm);
}

int main(void) {
    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / 1000U); // 1 ms tick

    Chip_Clock_EnablePeriphClock(SYSCTL_CLOCK_GPIO);
    Chip_Clock_EnablePeriphClock(SYSCTL_CLOCK_IOCON);

    // Safe output disable HIGH immediately; drive unused GPIOs low (matching stock V4.06 DIR0/DIR1)
    LPC_GPIO_PORT->PIN[0] = (1UL << 17);
    LPC_GPIO_PORT->DIR[0] = 0x0032E3FCUL | (1UL << 1);
    LPC_GPIO_PORT->PIN[1] = 0;
    LPC_GPIO_PORT->DIR[1] = 0x018887A1UL;
    output_hw_enable(false);

    // ADC pinmux (AD0, AD1, AD5, AD6, AD7)
    LPC_IOCON->PIO0[11] = IOCON_FUNC2 | IOCON_MODE_INACT | IOCON_ADMODE_EN;
    LPC_IOCON->PIO0[12] = IOCON_FUNC2 | IOCON_MODE_INACT | IOCON_ADMODE_EN;
    LPC_IOCON->PIO0[16] = IOCON_FUNC1 | IOCON_MODE_INACT | IOCON_ADMODE_EN;
    LPC_IOCON->PIO0[22] = IOCON_FUNC1 | IOCON_MODE_INACT | IOCON_ADMODE_EN;
    LPC_IOCON->PIO0[23] = IOCON_FUNC1 | IOCON_MODE_INACT | IOCON_ADMODE_EN;

    // PWM pinmux (exact match to stock V4.06)
    LPC_IOCON->PIO0[8]  = IOCON_FUNC2 | IOCON_MODE_INACT | IOCON_RESERVED_BIT_7; // CT16B0_MAT0 (Aux PWM3)
    LPC_IOCON->PIO0[13] = IOCON_FUNC3 | IOCON_MODE_INACT | IOCON_DIGMODE_EN;     // CT32B1_MAT0 (Thermal PWM2)
    LPC_IOCON->PIO0[14] = IOCON_FUNC3 | IOCON_MODE_INACT | IOCON_DIGMODE_EN;     // CT32B1_MAT1 (V_set PWM0)
    LPC_IOCON->PIO0[21] = IOCON_FUNC1 | IOCON_MODE_INACT | IOCON_RESERVED_BIT_7; // CT16B1_MAT0 (I_set PWM1)

    // UART pinmux (500 kbps)
    LPC_IOCON->PIO0[18] = IOCON_FUNC1 | IOCON_MODE_INACT  | IOCON_RESERVED_BIT_7;
    LPC_IOCON->PIO0[19] = IOCON_FUNC1 | IOCON_MODE_PULLUP | IOCON_RESERVED_BIT_7;

    // Load factory EEPROM read-only (NEVER write EEPROM!)
    iap_ee_read_ro(EE_ID_START,       &s_id,  sizeof(s_id));
    iap_ee_read_ro(EE_CAL_START,      &s_cal, sizeof(s_cal));
    iap_ee_read_ro(EE_SETPOINT_START, &s_sp,  sizeof(s_sp));
    s_factory_cal = s_cal;
    s_cal_work    = s_cal;
    s_v_set = (s_sp.voltage <= 25600U) ? s_sp.voltage : 0;
    s_i_set = (s_sp.current <= 25600U) ? s_sp.current : 2560;
    s_ovp   = (s_sp.ovp     <= 28160U) ? s_sp.ovp     : 28160;
    s_ocp   = (s_sp.ocp     <= 28160U) ? s_sp.ocp     : 28160;

    // Init ADC @ 1.0 MHz (72 MHz / 72 -> clean S&H settling for high-Z op-amp dividers)
    ADC_CLOCK_SETUP_T adc_cfg;
    Chip_ADC_Init(LPC_ADC, &adc_cfg);
    LPC_ADC->CR = ADC_CR_CLKDIV(71U);

    // Init PWM timers (default 13-bit = 8.79 kHz, 5.9 mV LSB) with preloaded MRs
    pwm_configure_timers(13, s_v_set, s_i_set, 0);

    // Init 500 kbps UART (1-byte RX trigger for zero-latency GET/SET/poll frames)
    Chip_UART_Init(LPC_USART);
    Chip_UART_SetBaud(LPC_USART, 500000);
    Chip_UART_ConfigData(LPC_USART, UART_LCR_WLEN8 | UART_LCR_SBS_1BIT);
    Chip_UART_SetupFIFOS(LPC_USART, UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS | UART_FCR_TRG_LEV0);
    Chip_UART_TXEnable(LPC_USART);
    Chip_UART_IntEnable(LPC_USART, UART_IER_RBRINT);
    NVIC_SetPriority(UART0_IRQn, 1);
    NVIC_EnableIRQ(UART0_IRQn);

    // Arm 250 ms hardware WWDT after init (forces safe reset + PIO0_17 HIGH on any lockup)
    riser_wdt_init_250ms();

    static const uint8_t scan_ch[5] = { 0, 1, 5, 6, 7 };
    uint16_t os16_local[8]  = { 0 };
    uint16_t raw16_local[8] = { 0 };
    uint32_t last_ctrl_ms = s_ms;

    while (1) {
        // Guarded WDT test (flag bit 2) stops feeding so hardware 250 ms WWDT triggers cleanly
        if (!(s_inj_flags & 4U)) {
            riser_wdt_feed();
        }

        // Apply pending PWM resolution change safely in main loop while OFF (H2)
        bool do_reconf = false;
        uint8_t req_bits = s_pwm_bits;
        __disable_irq();
        if (s_pwm_reconf) {
            s_pwm_reconf = false;
            if (!(s_status & RSTAT_OUT_ON)) {
                req_bits  = s_pwm_req;
                do_reconf = true;
            }
        }
        __enable_irq();

        // Atomic calibration table snapshot for coherent ADC + PWM math
        __disable_irq();
        s_cal_work  = s_cal;
        s_k2_vset_w = s_k2_vset;
        s_k2_vact_w = s_k2_vact;
        __enable_irq();

        if (do_reconf) {
            uint16_t v_init = (s_v_slew_cps > 0U) ? 0U : s_v_set; // N13: keep V_set=0 while OFF with slew enabled
            pwm_configure_timers(req_bits, v_init, s_i_set, s_therm_pwm);
        }

        // Scan all 5 ADC channels into local buffers for coherent publication (A5) & 180 Hz peaks (M6)
        for (int k = 0; k < 5; k++) {
            uint8_t ch = scan_ch[k];
            os16_local[ch] = adc_sample_oversampled16(ch, &raw16_local[ch]);
        }

        int32_t vc  = cal_adc_signed(CAL_VOLT_READ, os16_local[5]);
        int32_t ic  = cal_adc_signed(CAL_CURR_READ, os16_local[1]);
        int32_t tc  = cal_adc_signed(CAL_TEMP_READ, os16_local[7]);
        int32_t vfc = cal_adc_signed(CAL_VOLT_READ, raw16_local[5]);
        int32_t ifc = cal_adc_signed(CAL_CURR_READ, raw16_local[1]);

        uint16_t v_act    = (vc  < 0) ? 0 : (vc  > 65535 ? 65535 : (uint16_t)vc);
        uint16_t i_act    = (ic  < 0) ? 0 : (ic  > 65535 ? 65535 : (uint16_t)ic);
        uint16_t temp_cal = (tc  < 0) ? 0 : (tc  > 65535 ? 65535 : (uint16_t)tc);
        uint16_t v_fast   = (vfc < 0) ? 0 : (vfc > 65535 ? 65535 : (uint16_t)vfc);
        uint16_t i_fast   = (ifc < 0) ? 0 : (ifc > 65535 ? 65535 : (uint16_t)ifc);

        uint32_t now = s_ms;
        uint32_t dt  = now - last_ctrl_ms;
        last_ctrl_ms = now;

        eval_protections_and_control(dt, v_act, i_act, ic, v_fast, i_fast, temp_cal, os16_local);
    }
}
