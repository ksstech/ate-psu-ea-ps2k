#include "chip.h"
#include "stopwatch.h"
#include "app_board.h"
#include "display.h"
#include "keypad.h"
#include "riser_link.h"
#include "usb_cdc.h"
#include "updater_abi.h"
#include <string.h>

extern void usb_cdc_disconnect(void);

#define FW_VERSION_STR "0.1.0-s3.1"
#define FWUP_TOKEN     "A55A1234"

static bool     s_preset_mode[2] = { false, false };
static bool     s_v_fine[2]      = { false, false };
static bool     s_i_fine[2]      = { false, false };
static uint32_t s_preset_ms[2]   = { 0, 0 };
static char     s_cmd_line[160];

static void refresh_display(uint8_t ch) {
    const psu_ch_t *c = &g_ch[ch];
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
    if (s_preset_mode[ch])     flags |= DISP_FLAG_PRESET;
    if (s_v_fine[ch])          flags |= DISP_FLAG_VFINE;
    if (s_i_fine[ch])          flags |= DISP_FLAG_IFINE;

    uint16_t v_raw = s_preset_mode[ch] ? c->v_set_raw : c->v_act_raw;
    uint16_t i_raw = s_preset_mode[ch] ? c->i_set_raw : c->i_act_raw;
    // Half-up rounding to 0.01 V (centivolts) and 0.001 A (milliamps)
    uint32_t v_cv = (psu_raw_to_mv(v_raw) + 5U) / 10U;
    uint32_t i_ma = psu_raw_to_ma(i_raw);
    display_show_vi(ch, v_cv, i_ma, flags);
}

static void handle_local_ui(void) {
    uint16_t pressed = keypad_take_pressed();
    if (pressed && g_remote) {
        // Any front key exits soft remote (unless RWL is added in Stage 3.2)
        g_remote = false;
    }

    if (pressed & KEY_TRACKING) psu_set_tracking(!g_tracking);

    for (uint8_t ch = 0; ch < 2; ch++) {
        uint16_t k_preset = (ch == 0) ? KEY_CH1_PRESET : KEY_CH2_PRESET;
        uint16_t k_onoff  = (ch == 0) ? KEY_CH1_ONOFF  : KEY_CH2_ONOFF;
        uint16_t k_vpush  = (ch == 0) ? KEY_CH1_VPUSH  : KEY_CH2_VPUSH;
        uint16_t k_ipush  = (ch == 0) ? KEY_CH1_IPUSH  : KEY_CH2_IPUSH;

        if (pressed & k_preset) {
            s_preset_mode[ch] = !s_preset_mode[ch];
            s_preset_ms[ch] = millis();
        }
        if (pressed & k_onoff) {
            if (g_ch[ch].status & RSTAT_ALARM_MASK) psu_ack_alarms(ch);
            else psu_set_output(ch, !g_ch[ch].out_req);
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
            s_preset_mode[ch] = true;
            s_preset_ms[ch] = millis();
        }

        int32_t di = keypad_take_enc_delta(ch == 0 ? ENC_CH1_I : ENC_CH2_I);
        if (di != 0 && !g_remote) {
            uint32_t step_ma = s_i_fine[ch] ? 1U : 10U;
            int32_t ma = (int32_t)psu_raw_to_ma(g_ch[ch].i_set_raw) + di * (int32_t)step_ma;
            if (ma < 0) ma = 0;
            if ((uint32_t)ma > g_psu_id.nom_ma) ma = (int32_t)g_psu_id.nom_ma;
            psu_set_i_raw(ch, psu_ma_to_raw((uint32_t)ma, PSU_RAW_MAX_SET));
            s_preset_mode[ch] = true;
            s_preset_ms[ch] = millis();
        }

        if (s_preset_mode[ch] && (uint32_t)(millis() - s_preset_ms[ch]) > 5000U) {
            s_preset_mode[ch] = false;
        }
    }
}

static void emit_ch_state(uint8_t ch) {
    const psu_ch_t *c = &g_ch[ch];
    usb_cdc_puts(ch == 0 ? "CH1:" : "CH2:");
    usb_cdc_puts(" ok=");      usb_cdc_put_u32(c->comm_ok ? 1 : 0);
    usb_cdc_puts(" fw=");      usb_cdc_put_u32(c->riser_fw);
    usb_cdc_puts(" hw=");      usb_cdc_put_u32(c->riser_hw);
    usb_cdc_puts(" st=0x");    usb_cdc_put_hex8(c->status);
    usb_cdc_puts(" vset_mv="); usb_cdc_put_u32(psu_raw_to_mv(c->v_set_raw));
    usb_cdc_puts(" iset_ma="); usb_cdc_put_u32(psu_raw_to_ma(c->i_set_raw));
    usb_cdc_puts(" vact_mv="); usb_cdc_put_u32(psu_raw_to_mv(c->v_act_raw));
    usb_cdc_puts(" iact_ma="); usb_cdc_put_u32(psu_raw_to_ma(c->i_act_raw));
    usb_cdc_puts(" ovp_mv=");  usb_cdc_put_u32(psu_raw_to_mv(c->ovp_raw));
    usb_cdc_puts(" ocp_ma=");  usb_cdc_put_u32(psu_raw_to_ma(c->ocp_raw));
    usb_cdc_puts(" rxok=");    usb_cdc_put_u32(c->rx_ok_cnt);
    usb_cdc_puts(" rxerr=");   usb_cdc_put_u32(c->rx_err_cnt);
    usb_cdc_puts("\r\n");
}

static void enter_updater_safely(void) {
    if (!updater_is_present()) {
        usb_cdc_puts("ERR:NO_UPDATER\r\n");
        return;
    }
    usb_cdc_puts("OK\r\n");
    delay_ms(40);
    riser_link_shutdown_all();
    usb_cdc_disconnect();
    delay_ms(150);
    // Reset via NVIC_SystemReset so WDT is disabled before ResetISR_C jumps to 0xB000
    LPC_RTC->GPREG[0] = BOOT_MAGIC_UPDATER;
    LPC_RTC->GPREG[1] = 0;
    NVIC_SystemReset();
}

static void dispatch_cmd(const char *line) {
    if (strcmp(line, "*IDN?") == 0) {
        usb_cdc_puts("EA-Open,");
        usb_cdc_puts(g_psu_id.model);
        usb_cdc_puts(",");
        usb_cdc_puts(g_psu_id.serial);
        usb_cdc_puts("," FW_VERSION_STR "\r\n");
    } else if (strcmp(line, "DIAG:STATE?") == 0) {
        emit_ch_state(0);
        emit_ch_state(1);
        usb_cdc_puts("SYS: up_ms="); usb_cdc_put_u32(millis());
        usb_cdc_puts(" track=");     usb_cdc_put_u32(g_tracking ? 1 : 0);
        usb_cdc_puts(" rem=");       usb_cdc_put_u32(g_remote ? 1 : 0);
        usb_cdc_puts(" upd=");       usb_cdc_put_u32(updater_is_present() ? 1 : 0);
        usb_cdc_puts("\r\nOK\r\n");
    } else if (strcmp(line, "DIAG:LCD?") == 0) {
        char txt[12];
        uint16_t fl = 0;
        display_get_snapshot(0, txt, &fl);
        usb_cdc_puts("LCD1: \""); usb_cdc_puts(txt); usb_cdc_puts("\" fl=0x"); usb_cdc_put_hex16(fl); usb_cdc_puts("\r\n");
        display_get_snapshot(1, txt, &fl);
        usb_cdc_puts("LCD2: \""); usb_cdc_puts(txt); usb_cdc_puts("\" fl=0x"); usb_cdc_put_hex16(fl); usb_cdc_puts("\r\n");
        usb_cdc_puts("OK\r\n");
    } else if (strcmp(line, "SYST:FWUP:ENTER " FWUP_TOKEN) == 0) {
        enter_updater_safely();
    } else if (strcmp(line, "SYST:REBOOT") == 0) {
        usb_cdc_puts("OK\r\n");
        delay_ms(40);
        riser_link_shutdown_all();
        usb_cdc_disconnect();
        delay_ms(150);
        LPC_RTC->GPREG[0] = BOOT_MAGIC_NONE;
        LPC_RTC->GPREG[1] = 0;
        NVIC_SystemReset();
    } else {
        usb_cdc_puts("ERR:UNKNOWN_CMD\r\n");
    }
}

int main(void) {
    SystemCoreClockUpdate();
    SysTick_Config(SystemCoreClock / 1000U);

    // Safe GPIO init: keep HC244#2 enables low, risers in reset until riser_link_init
    LPC_GPIO[0].DIR = PORT0_DIR_MASK;
    LPC_GPIO[0].CLR = PORT0_DIR_MASK;
    LPC_GPIO[1].DIR = PORT1_DIR_MASK;
    LPC_GPIO[4].DIR = PORT4_DIR_MASK;
    led_tracking(false);

    StopWatch_Init();
    display_init();
    display_show_text(0, "OPEn 3-1", 0);
    display_show_text(1, "bOOt    ", 0);

    wdt_arm_4s();
    riser_link_init();
    wdt_feed();
    keypad_init();
    usb_cdc_init();

    uint32_t last_1ms = millis();
    uint32_t last_lcd = 0;
    bool boot_confirmed = false;

    while (1) {
        wdt_feed();
        uint32_t now = millis();

        if (now != last_1ms) {
            last_1ms = now;
            keypad_poll_1ms();
        }

        riser_link_poll();
        handle_local_ui();

        if (usb_cdc_poll_line(s_cmd_line, sizeof(s_cmd_line)) > 0) {
            dispatch_cmd(s_cmd_line);
        }

        if ((uint32_t)(now - last_lcd) >= 100U) {
            last_lcd = now;
            refresh_display(0);
            refresh_display(1);
        }

        // Clear boot-fail counter once superloop runs stably for 1 second
        if (!boot_confirmed && now >= 1000U) {
            LPC_RTC->GPREG[0] = BOOT_MAGIC_NONE;
            LPC_RTC->GPREG[1] = 0;
            boot_confirmed = true;
        }
    }
}
