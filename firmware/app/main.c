#include "chip.h"
#include "stopwatch.h"
#include "app_board.h"
#include "display.h"
#include "keypad.h"
#include "nvm_store.h"
#include "riser_link.h"
#include "scpi.h"
#include "usb_cdc.h"
#include "updater_abi.h"

static bool     s_preset_latched[2] = { false, false }; // Latched by PRESET key (no timeout)
static bool     s_preset_temp[2]    = { false, false }; // Temporary 10 s preview on knob turn
static bool     s_v_fine[2]         = { false, false };
static bool     s_i_fine[2]         = { false, false };
static uint32_t s_preset_ms[2]      = { 0, 0 };
static uint32_t s_hold_start_ms[2]  = { 0, 0 }; // Long-press PRESET (> 1.5 s) -> *SAV
static bool     s_hold_armed[2]     = { false, false };
static bool     s_hold_fired[2]     = { false, false };
static bool     s_pre_hold_latch[2] = { false, false };
static uint32_t s_save_banner_ms    = 0;
static bool     s_save_banner_on    = false;
static bool     s_save_ok           = false;
static char     s_cmd_line[200];

static void refresh_display(uint8_t ch) {
    const psu_ch_t *c = &g_ch[ch];
    if (s_save_banner_on) {
        if ((uint32_t)(millis() - s_save_banner_ms) < 800U) {
            display_show_text(ch, s_save_ok ? "SAUEd   " : "SAUE Err", DISP_FLAG_OFF);
            return;
        }
        s_save_banner_on = false;
    }
    if (!c->comm_ok) {
        display_show_text(ch, "nO rISEr", DISP_FLAG_OFF);
        return;
    }
    uint16_t flags = 0;
    if (c->status & RSTAT_OUT_ON) flags |= DISP_FLAG_ON;
    else                          flags |= DISP_FLAG_OFF;
    if (c->status & RSTAT_OUT_ON) {
        if (c->status & RSTAT_CC) flags |= DISP_FLAG_CC;
        else                      flags |= DISP_FLAG_CV;
    }
    if (c->status & RSTAT_OVP) flags |= DISP_FLAG_OVP;
    if (c->status & RSTAT_OCP) flags |= DISP_FLAG_OCP;
    if (c->status & RSTAT_OT)  flags |= DISP_FLAG_OT;
    if (g_remote)              flags |= DISP_FLAG_REMOTE;
    if (g_rwl)                 flags |= DISP_FLAG_LOCK;
    if (c->reset_fault) {
        display_show_text(ch, "rIS rSt ", flags);
        return;
    }
    if (c->comm_fault || (c->extra & REXTRA_COMM_LOST)) {
        display_show_text(ch, "COmm Err", flags);
        return;
    }
    if (c->status & RSTAT_OPP) {
        display_show_text(ch, "OPP trIP", flags);
        return;
    }
    if (c->extra & REXTRA_FAULT_INJ) {
        display_show_text(ch, "InJ tESt", flags);
        return;
    }
    bool show_preset = s_preset_latched[ch] || s_preset_temp[ch];
    if (show_preset)           flags |= DISP_FLAG_PRESET;
    if (s_v_fine[ch])          flags |= DISP_FLAG_VFINE;
    if (s_i_fine[ch])          flags |= DISP_FLAG_IFINE;

    uint16_t v_raw = show_preset ? c->v_set_raw : psu_meas_v_raw(ch);
    uint16_t i_raw = show_preset ? c->i_set_raw : c->i_act_raw;
    uint32_t v_cv  = (psu_raw_to_mv(v_raw) + 5U) / 10U;
    uint32_t i_ma  = psu_raw_to_ma(i_raw);
    display_show_vi(ch, v_cv, i_ma, flags);
}

static void handle_local_ui(void) {
    uint16_t pressed = keypad_take_pressed();
    if (g_rwl) {
        // Remote With Lock: drain encoders/keys without acting
        for (int i = 0; i < 4; i++) (void)keypad_take_enc_delta((enc_id_t)i);
        return;
    }
    if (pressed && g_remote) {
        g_remote = false;
    }

    if (pressed & KEY_TRACKING) {
        psu_set_tracking(!g_tracking);
        if (g_tracking) {
            uint32_t now = millis();
            s_preset_temp[0] = s_preset_temp[1] = true;
            s_preset_ms[0]   = s_preset_ms[1]   = now;
        }
    }

    for (uint8_t ch = 0; ch < 2; ch++) {
        uint16_t k_preset = (ch == 0) ? KEY_CH1_PRESET : KEY_CH2_PRESET;
        uint16_t k_onoff  = (ch == 0) ? KEY_CH1_ONOFF  : KEY_CH2_ONOFF;
        uint16_t k_vpush  = (ch == 0) ? KEY_CH1_VPUSH  : KEY_CH2_VPUSH;
        uint16_t k_ipush  = (ch == 0) ? KEY_CH1_IPUSH  : KEY_CH2_IPUSH;

        if (pressed & k_preset) {
            s_pre_hold_latch[ch] = s_preset_latched[ch];
            s_hold_start_ms[ch]  = millis();
            s_hold_armed[ch]     = true;
            s_hold_fired[ch]     = false;
            if (s_preset_latched[ch] || s_preset_temp[ch]) {
                s_preset_latched[ch] = false;
                s_preset_temp[ch]    = false;
            } else {
                s_preset_latched[ch] = true;
            }
        }
        if (keypad_held_mask() & k_preset) {
            if (s_hold_armed[ch] && !s_hold_fired[ch] && (uint32_t)(millis() - s_hold_start_ms[ch]) >= 1500U) {
                s_hold_fired[ch]     = true;
                s_preset_latched[ch] = s_pre_hold_latch[ch]; // Restore pre-hold PRESET state
                s_preset_temp[ch]    = false;
                s_save_ok            = psu_nvm_save_settings();
                s_save_banner_ms     = millis();
                s_save_banner_on     = true;
            }
        } else {
            s_hold_armed[ch] = false;
            s_hold_fired[ch] = false;
        }
        if (pressed & k_onoff) {
            bool has_flt = ((g_ch[ch].status & RSTAT_ALARM_MASK) != 0U) ||
                           g_ch[ch].reset_fault || g_ch[ch].comm_fault ||
                           ((g_ch[ch].extra & REXTRA_COMM_LOST) != 0U);
            if (has_flt) psu_ack_alarms(ch);
            else         psu_set_output(ch, !g_ch[ch].out_req);
        }
        if (pressed & k_vpush) s_v_fine[ch] = !s_v_fine[ch];
        if (pressed & k_ipush) s_i_fine[ch] = !s_i_fine[ch];

        int32_t dv = keypad_take_enc_delta(ch == 0 ? ENC_CH1_V : ENC_CH2_V);
        if (dv != 0 && !g_remote) {
            uint32_t step_mv = s_v_fine[ch] ? 10U : 100U;
            int32_t mv = (int32_t)psu_raw_to_mv(g_ch[ch].v_set_raw) + dv * (int32_t)step_mv;
            if (mv < 0) mv = 0;
            if ((uint32_t)mv > g_psu_id.nom_mv) mv = (int32_t)g_psu_id.nom_mv;
            psu_set_v_raw(ch, psu_mv_to_raw((uint32_t)mv, PSU_RAW_MAX_SET));
            s_preset_temp[ch] = true;
            s_preset_ms[ch]   = millis();
            if (g_tracking) {
                s_preset_temp[ch ^ 1U] = true;
                s_preset_ms[ch ^ 1U]   = s_preset_ms[ch];
            }
        }

        int32_t di = keypad_take_enc_delta(ch == 0 ? ENC_CH1_I : ENC_CH2_I);
        if (di != 0 && !g_remote) {
            uint32_t step_ma = s_i_fine[ch] ? 1U : 10U;
            int32_t ma = (int32_t)psu_raw_to_ma(g_ch[ch].i_set_raw) + di * (int32_t)step_ma;
            if (ma < 0) ma = 0;
            if ((uint32_t)ma > g_psu_id.nom_ma) ma = (int32_t)g_psu_id.nom_ma;
            psu_set_i_raw(ch, psu_ma_to_raw((uint32_t)ma, PSU_RAW_MAX_SET));
            s_preset_temp[ch] = true;
            s_preset_ms[ch]   = millis();
            if (g_tracking) {
                s_preset_temp[ch ^ 1U] = true;
                s_preset_ms[ch ^ 1U]   = s_preset_ms[ch];
            }
        }

        if (s_preset_temp[ch] && (uint32_t)(millis() - s_preset_ms[ch]) > 10000U) {
            s_preset_temp[ch] = false;
        }
    }
}

int main(void) {
    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / 1000U);

    LPC_GPIO[0].DIR = PORT0_DIR_MASK;
    LPC_GPIO[0].CLR = PORT0_DIR_MASK;
    LPC_GPIO[1].DIR = PORT1_DIR_MASK;
    LPC_GPIO[4].DIR = PORT4_DIR_MASK;
    led_tracking(false);

    StopWatch_Init();
    display_init();
    display_show_text(0, "OPEn 0-5", 0);
    display_show_text(1, "rEAdY   ", 0);

    wdt_arm_4s();
    nvm_init();
    riser_link_init();
    wdt_feed();
    scpi_init();
    keypad_init();
    usb_cdc_init();

    uint32_t last_1ms = millis();
    uint32_t last_lcd = 0;
    bool boot_confirmed = false;

    while (1) {
        wdt_feed();
        uint32_t now = millis();

        if (now != last_1ms) {
            uint32_t dt_ms = now - last_1ms;
            last_1ms = now;
            keypad_poll_ms(dt_ms);
        }

        riser_link_poll();
        scpi_tick();
        handle_local_ui();

        int line_rc = usb_cdc_poll_line(s_cmd_line, sizeof(s_cmd_line));
        if (line_rc > 0) {
            scpi_process_line(s_cmd_line);
        } else if (line_rc == -2) {
            scpi_push_error(-363); // M9: Input buffer overrun (discarded)
        }

        if ((uint32_t)(now - last_lcd) >= 100U) {
            last_lcd = now;
            refresh_display(0);
            refresh_display(1);
        }

        if (!boot_confirmed && now >= 2000U) {
            LPC_RTC->GPREG[0] = BOOT_MAGIC_NONE;
            LPC_RTC->GPREG[1] = 0;
            boot_confirmed = true;
        }
    }
}
