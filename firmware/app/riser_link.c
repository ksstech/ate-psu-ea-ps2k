#include "riser_link.h"
#include "nvm_store.h"
#include "keypad.h"
#include "scpi.h"
#include "app_board.h"
#include <string.h>

static const uint8_t k_nvm_to_riser_cal[4] = { 0, 1, 4, 5 }; // VSET, ISET, VACT, IACT

typedef struct {
    uint32_t magic;
    uint32_t flags[4];
    char     model[16];
    char     serial[16];
    char     article[16];
    char     aux_id[16];
    char     fw_ver[16];
    uint32_t dev_class;
    float    nom_v;
    float    nom_i;
    float    nom_p;
} flash_cal_raw_t;

#define FLASH_CAL_ADDR 0x0000E000UL

psu_identity_t g_psu_id;
psu_ch_t       g_ch[2];
bool           g_tracking = false;
bool           g_remote   = false;

static uint32_t s_last_poll_ms = 0;
static uint8_t  s_poll_ch      = 0;

static uint8_t sum8(const uint8_t *b, uint32_t n) {
    uint32_t s = 0;
    for (uint32_t i = 0; i < n; i++) s += b[i];
    return (uint8_t)s;
}

static void copy_cstr(char *dst, const char *src, uint32_t max_len) {
    uint32_t i = 0;
    while (i < max_len && src[i] >= 0x20 && src[i] <= 0x7E) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void load_flash_cal(void) {
    const volatile flash_cal_raw_t *fc = (const volatile flash_cal_raw_t *)(uintptr_t)FLASH_CAL_ADDR;
    if (fc->magic == 0x605745E1UL) {
        copy_cstr(g_psu_id.model,   (const char *)fc->model,   16);
        copy_cstr(g_psu_id.serial,  (const char *)fc->serial,  16);
        copy_cstr(g_psu_id.article, (const char *)fc->article, 16);
        float nv = fc->nom_v, ni = fc->nom_i, np = fc->nom_p;
        g_psu_id.nom_mv = (nv > 1.0f && nv < 1000.0f) ? (uint32_t)(nv * 1000.0f + 0.5f) : 42000U;
        g_psu_id.nom_ma = (ni > 0.1f && ni < 1000.0f) ? (uint32_t)(ni * 1000.0f + 0.5f) : 6000U;
        g_psu_id.nom_mw = (np > 1.0f && np < 10000.0f) ? (uint32_t)(np * 1000.0f + 0.5f) : 100000U;
    } else {
        strcpy(g_psu_id.model,   "PS 2342-06B");
        strcpy(g_psu_id.serial,  "0000000000");
        strcpy(g_psu_id.article, "39200120");
        g_psu_id.nom_mv = 42000U;
        g_psu_id.nom_ma = 6000U;
        g_psu_id.nom_mw = 100000U;
    }
}

static void uart_flush(uint8_t ch) {
    LPC_USART_T *u = riser_uart(ch);
    Chip_UART_SetupFIFOS(u, UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS);
    uint8_t d;
    while (Chip_UART_Read(u, &d, 1) > 0) {}
}

bool riser_get_obj(uint8_t ch, uint8_t obj, uint8_t *payload, uint32_t max_len, uint32_t *out_len) {
    if (ch > 1) return false;
    LPC_USART_T *u = riser_uart(ch);
    uint8_t tx[3] = { 0x82, obj, (uint8_t)(0x82 + obj) };
    for (int attempt = 0; attempt < 2; attempt++) {
        uart_flush(ch);
        Chip_UART_SendBlocking(u, tx, 3);
        uint8_t rx[20];
        uint32_t n = 0, expect = 0;
        uint32_t t0 = millis();
        while ((uint32_t)(millis() - t0) < 30U) {
            uint8_t b;
            if (Chip_UART_Read(u, &b, 1) == 1) {
                if (n < sizeof(rx)) rx[n++] = b;
                if (n == 1 && (rx[0] & 0xF0) == 0x80) expect = (uint32_t)(rx[0] & 0x0F) + 1U;
                if (expect && n >= expect) break;
            }
        }
        if (expect >= 3U && n >= expect && rx[1] == obj && sum8(rx, expect - 1U) == rx[expect - 1U]) {
            uint32_t plen = expect - 3U;
            if (plen > max_len) plen = max_len;
            if (payload && plen) memcpy(payload, &rx[2], plen);
            if (out_len) *out_len = plen;
            return true;
        }
        delay_ms(5);
    }
    return false;
}

bool riser_get_u16_obj(uint8_t ch, uint8_t obj, uint16_t *out) {
    uint8_t p[4];
    uint32_t n = 0;
    if (!riser_get_obj(ch, obj, p, sizeof(p), &n) || n < 2U) return false;
    *out = (uint16_t)((p[0] << 8) | p[1]);
    return true;
}

static bool riser_get_u16(uint8_t ch, uint8_t obj, uint16_t *out) {
    return riser_get_u16_obj(ch, obj, out);
}

bool riser_set_u16_obj(uint8_t ch, uint8_t obj, uint16_t val) {
    if (ch > 1) return false;
    LPC_USART_T *u = riser_uart(ch);
    uint8_t tx[5] = { 0x84, obj, (uint8_t)(val >> 8), (uint8_t)(val & 0xFF), 0 };
    tx[4] = sum8(tx, 4);
    uart_flush(ch);
    Chip_UART_SendBlocking(u, tx, 5);
    uint8_t rx[8];
    uint32_t n = 0, expect = 0;
    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < 25U) {
        uint8_t b;
        if (Chip_UART_Read(u, &b, 1) == 1) {
            if (n < sizeof(rx)) rx[n++] = b;
            if (n == 1 && (rx[0] & 0xF0) == 0x80) expect = (uint32_t)(rx[0] & 0x0F) + 1U;
            if (expect && n >= expect) break;
        }
    }
    if (expect < 4U || n < expect || rx[1] != obj || sum8(rx, expect - 1U) != rx[expect - 1U]) {
        return false;
    }
    // Verify echoed u16 (OpenRiser v5.06+ returns 0xFFFF on reject) or status byte == 0
    if (expect == 5U) {
        uint16_t echoed = (uint16_t)((rx[2] << 8) | rx[3]);
        return (echoed == val);
    }
    return (rx[2] == 0U);
}

bool riser_get_cal(uint8_t ch, uint8_t idx, uint32_t *gain, int32_t *offset) {
    if (ch > 1 || idx > 7U) return false;
    uint8_t p[8];
    uint32_t n = 0;
    if (!riser_get_obj(ch, (uint8_t)(0x0CU + idx), p, 8, &n) || n < 8U) return false;
    if (gain)   *gain   = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    if (offset) *offset = (int32_t)(((uint32_t)p[4] << 24) | ((uint32_t)p[5] << 16) | ((uint32_t)p[6] << 8) | p[7]);
    return true;
}

bool riser_set_cal(uint8_t ch, uint8_t idx, uint32_t gain, int32_t offset) {
    if (ch > 1 || idx > 7U) return false;
    LPC_USART_T *u = riser_uart(ch);
    uint32_t o = (uint32_t)offset;
    uint8_t tx[11] = {
        0x8A, (uint8_t)(0x0CU + idx),
        (uint8_t)(gain >> 24), (uint8_t)(gain >> 16), (uint8_t)(gain >> 8), (uint8_t)gain,
        (uint8_t)(o >> 24),    (uint8_t)(o >> 16),    (uint8_t)(o >> 8),    (uint8_t)o,
        0
    };
    tx[10] = sum8(tx, 10);
    uart_flush(ch);
    Chip_UART_SendBlocking(u, tx, 11);
    uint8_t rx[8];
    uint32_t n = 0, expect = 0;
    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < 25U) {
        uint8_t b;
        if (Chip_UART_Read(u, &b, 1) == 1) {
            if (n < sizeof(rx)) rx[n++] = b;
            if (n == 1 && (rx[0] & 0xF0) == 0x80) expect = (uint32_t)(rx[0] & 0x0F) + 1U;
            if (expect && n >= expect) break;
        }
    }
    return (expect >= 4U && n >= expect && rx[1] == (uint8_t)(0x0CU + idx) &&
            rx[2] == 0U && sum8(rx, expect - 1U) == rx[expect - 1U]);
}

bool riser_get_telemetry(uint8_t ch, riser_telem_t *out) {
    if (ch > 1 || !out || g_ch[ch].riser_fw < 500U) return false;
    memset(out, 0, sizeof(*out));
    uint8_t p[4];
    uint32_t n = 0;
    if (!riser_get_obj(ch, 0x18, p, 4, &n) || n < 4U) return false;
    out->v_os16 = (uint16_t)((p[0] << 8) | p[1]);
    out->i_os16 = (uint16_t)((p[2] << 8) | p[3]);
    if (!riser_get_obj(ch, 0x19, p, 4, &n) || n < 4U) return false;
    out->i_signed = (int32_t)(((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]);
    uint16_t pw = 0;
    if (!riser_get_u16(ch, 0x1A, &pw)) return false;
    out->pwm_bits = (uint8_t)pw;
    if (!riser_get_obj(ch, 0x1B, p, 4, &n) || n < 4U) return false;
    out->temp_cal  = (uint16_t)((p[0] << 8) | p[1]);
    out->therm_pwm = (uint16_t)((p[2] << 8) | p[3]);
    if (riser_get_obj(ch, 0x1D, p, 4, &n) && n >= 4U) {
        out->ref_os16  = (uint16_t)((p[0] << 8) | p[1]);
        out->loop_os16 = (uint16_t)((p[2] << 8) | p[3]);
    }
    if (g_ch[ch].riser_fw >= 505U) {
        uint16_t w = 0;
        if (riser_get_u16(ch, 0x22, &w)) out->wdt_reset = w;
        if (riser_get_obj(ch, 0x23, p, 4, &n) && n >= 4U) {
            out->v_min_raw  = (uint16_t)((p[0] << 8) | p[1]);
            out->i_peak_raw = (uint16_t)((p[2] << 8) | p[3]);
        }
    }
    return true;
}

bool riser_get_peaks(uint8_t ch, uint16_t *v_min_raw, uint16_t *i_peak_raw) {
    if (ch > 1 || g_ch[ch].riser_fw < 505U) return false;
    uint8_t p[4];
    uint32_t n = 0;
    if (!riser_get_obj(ch, 0x23, p, 4, &n) || n < 4U) return false;
    if (v_min_raw)  *v_min_raw  = (uint16_t)((p[0] << 8) | p[1]);
    if (i_peak_raw) *i_peak_raw = (uint16_t)((p[2] << 8) | p[3]);
    return true;
}

bool riser_clear_peaks(uint8_t ch) {
    if (ch > 1 || g_ch[ch].riser_fw < 505U) return false;
    return riser_set_u16_obj(ch, 0x23, 0U);
}

bool riser_get_quad(uint8_t ch, int16_t *k2_vset, int16_t *k2_vact) {
    if (ch > 1 || g_ch[ch].riser_fw < 503U) return false;
    uint8_t p[4];
    uint32_t n = 0;
    if (!riser_get_obj(ch, 0x1E, p, 4, &n) || n < 4U) return false;
    if (k2_vset) *k2_vset = (int16_t)((p[0] << 8) | p[1]);
    if (k2_vact) *k2_vact = (int16_t)((p[2] << 8) | p[3]);
    return true;
}

static bool riser_set_2u16_obj(uint8_t ch, uint8_t obj, uint16_t a, uint16_t b) {
    if (ch > 1) return false;
    LPC_USART_T *u = riser_uart(ch);
    uint8_t tx[7] = { 0x86, obj, (uint8_t)(a >> 8), (uint8_t)a, (uint8_t)(b >> 8), (uint8_t)b, 0 };
    tx[6] = sum8(tx, 6);
    uart_flush(ch);
    Chip_UART_SendBlocking(u, tx, 7);
    uint8_t rx[8];
    uint32_t n = 0, expect = 0;
    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < 25U) {
        uint8_t byte;
        if (Chip_UART_Read(u, &byte, 1) == 1) {
            if (n < sizeof(rx)) rx[n++] = byte;
            if (n == 1 && (rx[0] & 0xF0) == 0x80) expect = (uint32_t)(rx[0] & 0x0F) + 1U;
            if (expect && n >= expect) break;
        }
    }
    return (expect >= 4U && n >= expect && rx[1] == obj &&
            rx[2] == 0U && sum8(rx, expect - 1U) == rx[expect - 1U]);
}

bool riser_set_quad(uint8_t ch, int16_t k2_vset, int16_t k2_vact) {
    if (ch > 1 || g_ch[ch].riser_fw < 503U) return false;
    if (k2_vset < -500 || k2_vset > 500 || k2_vact < -500 || k2_vact > 500) return false;
    return riser_set_2u16_obj(ch, 0x1E, (uint16_t)k2_vset, (uint16_t)k2_vact);
}

bool riser_set_fault_inj(uint8_t ch, uint16_t flags, uint16_t temp_raw) {
    if (ch > 1 || g_ch[ch].riser_fw < 504U) return false;
    return riser_set_2u16_obj(ch, 0x21, flags, temp_raw);
}

bool riser_reset_factory_cal(uint8_t ch) {
    if (ch > 1 || g_ch[ch].riser_fw < 500U) return false;
    return riser_set_u16_obj(ch, 0x1C, 1U);
}

static bool riser_apply_nvm_cal_checked(uint8_t ch) {
    if (ch > 1 || g_ch[ch].riser_fw < 500U) return true;
    bool ok = true;
    uint8_t mask = g_cal_work.cal_mask[ch];
    for (uint8_t slot = 0; slot < 4U; slot++) {
        if (mask & (1U << slot)) {
            uint32_t g = g_cal_work.cal[ch][slot].gain;
            int32_t  o = g_cal_work.cal[ch][slot].offset;
            if (g >= 10000U && g <= 120000U && o >= -8000 && o <= 8000) {
                if (!riser_set_cal(ch, k_nvm_to_riser_cal[slot], g, o)) ok = false;
            }
        }
    }
    if (g_ch[ch].riser_fw >= 503U) {
        if (!riser_set_quad(ch, g_cal_work.cal_k2[ch][0], g_cal_work.cal_k2[ch][1])) ok = false;
    }
    return ok;
}

void riser_apply_nvm_cal(uint8_t ch) {
    (void)riser_apply_nvm_cal_checked(ch);
}

bool riser_sync_channel(uint8_t ch) {
    if (ch > 1) return false;
    psu_ch_t *c = &g_ch[ch];
    uint16_t v = 0;
    if (!riser_get_u16(ch, 0x01, &v) || v == 0U) return false;
    c->riser_fw = v;
    if (riser_get_u16(ch, 0x02, &v)) c->riser_hw = v;
    if (riser_get_u16(ch, 0x15, &v)) c->pmax_raw = v;

    bool ok = true;
    if (!riser_set_u16_obj(ch, 0x03, c->ovp_raw)) ok = false;
    else c->ovp_dirty = false;
    if (!riser_set_u16_obj(ch, 0x04, c->ocp_raw)) ok = false;
    else c->ocp_dirty = false;

    if (!riser_apply_nvm_cal_checked(ch)) ok = false;

    if (c->riser_fw >= 504U) {
        if (!riser_set_u16_obj(ch, 0x1F, c->v_slew_cps)) ok = false;
        if (!riser_set_u16_obj(ch, 0x20, c->p_soft_raw)) ok = false;
    }
    if (ok && c->riser_fw >= 506U) {
        // Sync-ack (val=1) clears s_sync_needed while keeping s_wdt_reset readable
        if (!riser_set_u16_obj(ch, 0x22, 1U)) ok = false;
    }
    if (ok) c->synced_once = true;
    return ok;
}

void riser_test_drop_link(uint8_t ch, uint32_t duration_ms) {
    if (ch > 1 || duration_ms == 0U) return;
    g_ch[ch].drop_until_ms = millis() + duration_ms;
}

void riser_link_init(void) {
    memset(g_ch, 0, sizeof(g_ch));
    load_flash_cal();

    bool booted_ram[2] = { false, false };
    uint8_t isp_err[2] = { 0, 0 };
    // Boot both LPC1315 risers directly from internal Flash (< 360 ms total)
    for (uint8_t ch = 0; ch < 2; ch++) {
        riser_reset(ch, false);
        riser_isp(ch, true); // HIGH = normal internal Flash boot
        LPC_USART_T *u = riser_uart(ch);
        Chip_UART_Init(u);
        Chip_UART_SetBaud(u, 500000);
        Chip_UART_ConfigData(u, UART_LCR_WLEN8 | UART_LCR_SBS_1BIT);
        Chip_UART_SetupFIFOS(u, UART_FCR_FIFO_EN | UART_FCR_RX_RS | UART_FCR_TX_RS);
        Chip_UART_TXEnable(u);
    }
    delay_ms(10);
    riser_reset(0, true);
    riser_reset(1, true);
    wdt_feed();
    delay_ms(350); // Hardware reset supervisor delay (~300 ms)
    wdt_feed();
    uart_flush(0);
    uart_flush(1);

    for (uint8_t ch = 0; ch < 2; ch++) {
        g_ch[ch].ram_booted = booted_ram[ch];
        g_ch[ch].isp_err    = isp_err[ch];
        g_ch[ch].ovp_raw    = PSU_RAW_MAX_PROT;
        g_ch[ch].ocp_raw    = PSU_RAW_MAX_PROT;
        g_ch[ch].out_req    = false; // Always boot with outputs safely OFF
    }
    // Load Sector 15 settings into RAM first, then perform authoritative full riser sync
    psu_nvm_apply_settings();
    for (uint8_t ch = 0; ch < 2; ch++) {
        if (!riser_sync_channel(ch)) {
            scpi_push_error(-310); // Will auto-retry in poll loop (M11)
        }
    }
}

static void poll_one_channel(uint8_t ch) {
    psu_ch_t *c = &g_ch[ch];

    // Guarded M1 test hook: hold UART silent for requested duration
    if (c->drop_until_ms != 0U) {
        if ((int32_t)(millis() - c->drop_until_ms) < 0) {
            if ((uint32_t)(millis() - c->last_rx_ms) > 500U && c->comm_ok) {
                c->comm_ok = false;
            c->status &= (uint8_t)~RSTAT_OUT_ON; // R7(a): never report stale ON for an offline riser
                if (c->out_req) {
                    c->out_req    = false;
                    c->comm_fault = true;
                }
            }
            return;
        }
        c->drop_until_ms = 0U;
    }

    // Retry boot identification if GET 0x01 failed at startup (M11)
    if (c->riser_fw == 0U) {
        (void)riser_sync_channel(ch);
    }

    // Push pending OVP and OCP updates before normal 0x16 setpoint/output frame
    if (c->ovp_dirty) {
        if (riser_set_u16_obj(ch, 0x03, c->ovp_raw)) c->ovp_dirty = false;
    }
    if (c->ocp_dirty) {
        if (riser_set_u16_obj(ch, 0x04, c->ocp_raw)) c->ocp_dirty = false;
    }

    // M10: do not send RCTRL_OUT_ON while OVP or OCP push is still pending
    bool allow_on = c->out_req && !c->ovp_dirty && !c->ocp_dirty;
    // Bit 7 identifies OpenFront >= 0.5.2 for H1/M1 sync interlock (R1)
    uint8_t ctrl = RCTRL_OPEN_FRONT |
                   (allow_on   ? RCTRL_OUT_ON : 0x00U) |
                   (c->ack_req ? RCTRL_ACK    : 0x00U);
    uint8_t tx[7] = {
        0x16, ctrl,
        (uint8_t)(c->v_set_raw >> 8), (uint8_t)(c->v_set_raw & 0xFF),
        (uint8_t)(c->i_set_raw >> 8), (uint8_t)(c->i_set_raw & 0xFF),
        0
    };
    tx[6] = sum8(tx, 6);

    LPC_USART_T *u = riser_uart(ch);
    uart_flush(ch);
    Chip_UART_SendBlocking(u, tx, 7);

    uint8_t rx[10];
    uint32_t n = 0;
    uint32_t t0 = millis();
    while ((uint32_t)(millis() - t0) < 12U) {
        uint8_t b;
        if (Chip_UART_Read(u, &b, 1) == 1) {
            if (n < sizeof(rx)) rx[n++] = b;
            if (n >= 8U) break;
        }
    }

    if (n == 8U && rx[0] == 0x17U && sum8(rx, 7) == rx[7]) {
        c->status    = rx[1];
        c->v_act_raw = (uint16_t)((rx[2] << 8) | rx[3]);
        c->i_act_raw = (uint16_t)((rx[4] << 8) | rx[5]);
        c->extra     = rx[6];
        c->comm_ok   = true;
        c->rx_ok_cnt++;
        c->last_rx_ms = millis();

        // H1: detect unexpected riser boot/WDT reset, keep OFF, report error, re-sync all state
        if ((c->extra & REXTRA_SYNC_REQ) && c->riser_fw >= 506U) {
            if (c->synced_once) {
                c->out_req     = false;
                if (g_tracking) g_ch[ch ^ 1U].out_req = false;
                c->reset_fault = true;
                scpi_push_error(-310);
            }
            if (riser_sync_channel(ch)) {
                c->extra &= (uint8_t)~REXTRA_SYNC_REQ;
            }
        }

        // M1: mirror latched comm-loss fault from riser (skip re-latch on the poll that sends ACK)
        if (c->extra & REXTRA_COMM_LOST) {
            c->out_req = false;
            if (g_tracking) g_ch[ch ^ 1U].out_req = false;
            if (!c->ack_req) c->comm_fault = true;
        } else if (c->ack_req) {
            c->comm_fault = false;
        }

        if (c->ack_req) {
            c->ack_req         = false;
            c->ack_wait_fresh  = true;
            c->ack_poll_rx_cnt = c->rx_ok_cnt;
        } else if (c->ack_wait_fresh && c->rx_ok_cnt > c->ack_poll_rx_cnt) {
            c->ack_wait_fresh  = false;
        }
        // Sync out_req off if riser tripped an alarm (M3: couple partner OFF in tracking mode)
        if (c->status & RSTAT_ALARM_MASK) {
            c->out_req = false;
            if (g_tracking) g_ch[ch ^ 1U].out_req = false;
        }
    } else {
        c->rx_err_cnt++;
        if ((uint32_t)(millis() - c->last_rx_ms) > 500U) {
            if (c->comm_ok && c->out_req) {
                c->out_req    = false;
                if (g_tracking) g_ch[ch ^ 1U].out_req = false;
                c->comm_fault = true;
            }
            c->comm_ok = false;
            c->status &= (uint8_t)~RSTAT_OUT_ON; // R7(a): never report stale ON for an offline riser
        }
    }
}

void riser_link_poll(void) {
    uint32_t now = millis();
    if ((uint32_t)(now - s_last_poll_ms) < 25U) return; // 25 ms/ch -> 20 Hz per channel
    s_last_poll_ms = now;
    poll_one_channel(s_poll_ch);
    s_poll_ch ^= 1U;
}

// M10 + R3 + N6 + N15: wait until live comm_ok channels flush dirty/ACK flags & receive fresh 0x17
bool riser_wait_opc(uint32_t timeout_ms) {
    if (!g_ch[0].comm_ok && !g_ch[1].comm_ok) return false;
    uint32_t start_ok[2] = { g_ch[0].rx_ok_cnt, g_ch[1].rx_ok_cnt };
    uint32_t t0 = millis();
    uint32_t last_k = t0;
    while ((uint32_t)(millis() - t0) < timeout_ms) {
        wdt_feed();
        uint32_t now = millis();
        if (now != last_k) {
            uint32_t dt = now - last_k;
            last_k = now;
            keypad_poll_ms(dt);
        }
        riser_link_poll();
        bool done0 = !g_ch[0].comm_ok ||
                     (!g_ch[0].ovp_dirty && !g_ch[0].ocp_dirty &&
                      !g_ch[0].ack_req && !g_ch[0].ack_wait_fresh &&
                      g_ch[0].rx_ok_cnt > start_ok[0]);
        bool done1 = !g_ch[1].comm_ok ||
                     (!g_ch[1].ovp_dirty && !g_ch[1].ocp_dirty &&
                      !g_ch[1].ack_req && !g_ch[1].ack_wait_fresh &&
                      g_ch[1].rx_ok_cnt > start_ok[1]);
        if (done0 && done1) return true;
    }
    return false;
}

void riser_link_shutdown_all(void) {
    g_ch[0].out_req = false;
    g_ch[1].out_req = false;
    poll_one_channel(0);
    poll_one_channel(1);
    riser_reset(0, false);
    riser_reset(1, false);
}

uint32_t psu_raw_to_mv(uint16_t raw) {
    return ((uint32_t)raw * g_psu_id.nom_mv + 12800U) / 25600U;
}

uint32_t psu_raw_to_ma(uint16_t raw) {
    return ((uint32_t)raw * g_psu_id.nom_ma + 12800U) / 25600U;
}

uint16_t psu_mv_to_raw(uint32_t mv, uint16_t max_raw) {
    uint32_t r = (mv * 25600U + (g_psu_id.nom_mv / 2U)) / g_psu_id.nom_mv;
    return (r > max_raw) ? max_raw : (uint16_t)r;
}

uint16_t psu_ma_to_raw(uint32_t ma, uint16_t max_raw) {
    uint32_t r = (ma * 25600U + (g_psu_id.nom_ma / 2U)) / g_psu_id.nom_ma;
    return (r > max_raw) ? max_raw : (uint16_t)r;
}

// Option A: suppress < 20 mV ADC zero-pedestal residual identically on both channels when OFF
uint16_t psu_meas_v_raw(uint8_t ch) {
    if (ch > 1) return 0;
    const psu_ch_t *c = &g_ch[ch];
    if (!(c->status & RSTAT_OUT_ON) && psu_raw_to_mv(c->v_act_raw) < 20U) return 0;
    return c->v_act_raw;
}

void psu_set_v_raw(uint8_t ch, uint16_t raw) {
    if (ch > 1) return;
    if (raw > PSU_RAW_MAX_SET) raw = PSU_RAW_MAX_SET;
    g_ch[ch].v_set_raw = raw;
    if (g_tracking) g_ch[ch ^ 1U].v_set_raw = raw;
}

void psu_set_i_raw(uint8_t ch, uint16_t raw) {
    if (ch > 1) return;
    if (raw > PSU_RAW_MAX_SET) raw = PSU_RAW_MAX_SET;
    g_ch[ch].i_set_raw = raw;
    if (g_tracking) g_ch[ch ^ 1U].i_set_raw = raw;
}

void psu_set_ovp_raw(uint8_t ch, uint16_t raw) {
    if (ch > 1) return;
    if (raw > PSU_RAW_MAX_PROT) raw = PSU_RAW_MAX_PROT;
    g_ch[ch].ovp_raw   = raw;
    g_ch[ch].ovp_dirty = true;
    if (g_tracking) {
        g_ch[ch ^ 1U].ovp_raw   = raw;
        g_ch[ch ^ 1U].ovp_dirty = true;
    }
}

void psu_set_ocp_raw(uint8_t ch, uint16_t raw) {
    if (ch > 1) return;
    if (raw > PSU_RAW_MAX_PROT) raw = PSU_RAW_MAX_PROT;
    g_ch[ch].ocp_raw   = raw;
    g_ch[ch].ocp_dirty = true;
    if (g_tracking) {
        g_ch[ch ^ 1U].ocp_raw   = raw;
        g_ch[ch ^ 1U].ocp_dirty = true;
    }
}

bool psu_set_v_slew(uint8_t ch, uint16_t cps) {
    if (ch > 1 || g_ch[ch].riser_fw < 504U) return false;
    if (!riser_set_u16_obj(ch, 0x1F, cps)) return false;
    g_ch[ch].v_slew_cps = cps;
    if (g_tracking && g_ch[ch ^ 1U].riser_fw >= 504U) {
        if (!riser_set_u16_obj(ch ^ 1U, 0x1F, cps)) return false;
        g_ch[ch ^ 1U].v_slew_cps = cps;
    }
    return true;
}

bool psu_set_p_soft(uint8_t ch, uint16_t p_raw) {
    if (ch > 1 || g_ch[ch].riser_fw < 504U || p_raw > 4762U) return false;
    if (!riser_set_u16_obj(ch, 0x20, p_raw)) return false;
    g_ch[ch].p_soft_raw = p_raw;
    if (g_tracking && g_ch[ch ^ 1U].riser_fw >= 504U) {
        if (!riser_set_u16_obj(ch ^ 1U, 0x20, p_raw)) return false;
        g_ch[ch ^ 1U].p_soft_raw = p_raw;
    }
    return true;
}

bool psu_nvm_save_settings(void) {
    for (int ch = 0; ch < 2; ch++) {
        g_nvm.v_set_raw[ch]  = g_ch[ch].v_set_raw;
        g_nvm.i_set_raw[ch]  = g_ch[ch].i_set_raw;
        g_nvm.ovp_raw[ch]    = g_ch[ch].ovp_raw;
        g_nvm.ocp_raw[ch]    = g_ch[ch].ocp_raw;
        g_nvm.v_slew_cps[ch] = g_ch[ch].v_slew_cps;
        g_nvm.p_soft_raw[ch] = g_ch[ch].p_soft_raw;
    }
    g_nvm.tracking = g_tracking ? 1 : 0;
    return nvm_save();
}

void psu_nvm_apply_settings(void) {
    psu_set_output(0, false);
    psu_set_output(1, false);
    psu_set_tracking(false);
    for (uint8_t ch = 0; ch < 2; ch++) {
        g_ch[ch].v_set_raw  = (g_nvm.v_set_raw[ch] <= PSU_RAW_MAX_SET) ? g_nvm.v_set_raw[ch] : 0;
        g_ch[ch].i_set_raw  = (g_nvm.i_set_raw[ch] <= PSU_RAW_MAX_SET) ? g_nvm.i_set_raw[ch] : 2560;
        uint16_t ovp = (g_nvm.ovp_raw[ch] > 0 && g_nvm.ovp_raw[ch] <= PSU_RAW_MAX_PROT)
                       ? g_nvm.ovp_raw[ch] : PSU_RAW_MAX_PROT;
        uint16_t ocp = (g_nvm.ocp_raw[ch] > 0 && g_nvm.ocp_raw[ch] <= PSU_RAW_MAX_PROT)
                       ? g_nvm.ocp_raw[ch] : PSU_RAW_MAX_PROT;
        psu_set_ovp_raw(ch, ovp);
        psu_set_ocp_raw(ch, ocp);
        g_ch[ch].v_slew_cps = g_nvm.v_slew_cps[ch];
        g_ch[ch].p_soft_raw = (g_nvm.p_soft_raw[ch] <= 4762U) ? g_nvm.p_soft_raw[ch] : 0U;
        if (g_ch[ch].riser_fw >= 504U) {
            (void)psu_set_v_slew(ch, g_ch[ch].v_slew_cps);
            (void)psu_set_p_soft(ch, g_ch[ch].p_soft_raw);
        }
    }
    if (g_nvm.tracking) psu_set_tracking(true);
}

static bool ch_has_fault(uint8_t ch) {
    const psu_ch_t *c = &g_ch[ch];
    return ((c->status & RSTAT_ALARM_MASK) != 0U) ||
           c->reset_fault || c->comm_fault ||
           ((c->extra & (REXTRA_SYNC_REQ | REXTRA_COMM_LOST)) != 0U);
}

bool psu_set_output(uint8_t ch, bool on) {
    if (ch > 1) return false;
    if (g_tracking) {
        if (on && (ch_has_fault(0) || ch_has_fault(1))) return false;
        g_ch[0].out_req = on;
        g_ch[1].out_req = on;
        return true;
    }
    if (on && ch_has_fault(ch)) return false;
    g_ch[ch].out_req = on;
    return true;
}

void psu_ack_alarms(uint8_t ch) {
    if (ch > 1) return;
    g_ch[ch].ack_req        = true;
    g_ch[ch].ack_wait_fresh = false;
    if (g_ch[ch].reset_fault && g_ch[ch].riser_fw >= 506U) {
        (void)riser_set_u16_obj(ch, 0x22, 0U); // Clear latched riser WDT flag once acknowledged
    }
    g_ch[ch].reset_fault = false;
    g_ch[ch].comm_fault  = false;
}

// Tracking contract (M3 + A3): always forces both outputs OFF on enable and mirrors CH1 limits/setpoints
void psu_set_tracking(bool on) {
    g_tracking = on;
    led_tracking(on);
    if (on) {
        g_ch[0].out_req    = false;
        g_ch[1].out_req    = false;
        g_ch[1].v_set_raw  = g_ch[0].v_set_raw;
        g_ch[1].i_set_raw  = g_ch[0].i_set_raw;
        g_ch[1].ovp_raw    = g_ch[0].ovp_raw;
        g_ch[1].ovp_dirty  = true;
        g_ch[1].ocp_raw    = g_ch[0].ocp_raw;
        g_ch[1].ocp_dirty  = true;
        g_ch[1].v_slew_cps = g_ch[0].v_slew_cps;
        g_ch[1].p_soft_raw = g_ch[0].p_soft_raw;
        if (g_ch[1].riser_fw >= 504U) {
            (void)riser_set_u16_obj(1, 0x1F, g_ch[1].v_slew_cps);
            (void)riser_set_u16_obj(1, 0x20, g_ch[1].p_soft_raw);
        }
    }
}
