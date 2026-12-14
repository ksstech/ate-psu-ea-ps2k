#include "scpi.h"
#include "app_board.h"
#include "display.h"
#include "keypad.h"
#include "nvm_store.h"
#include "riser_link.h"
#include "updater_abi.h"
#include "usb_cdc.h"
#include <string.h>

extern void usb_cdc_disconnect(void);

#define FW_VERSION_STR     "0.5.6"
#define FWUP_TOKEN         "A55A1234"
#define CAL_SEC_PIN        "2342"
#define CAL_SEC_TIMEOUT_MS 300000U // Auto-relock CAL:SEC after 5 minutes of inactivity

bool g_rwl = false;

static uint8_t  s_sel_ch        = 0;    // Active SCPI channel (0=CH1, 1=CH2)
static uint8_t  s_esr           = 0;
static bool     s_cal_locked    = true; // Guarded calibration write lock (default locked)
static uint32_t s_cal_unlock_ms = 0;

static const uint8_t k_cal_slot_to_riser[4] = { 0, 1, 4, 5 }; // VSET, ISET, VACT, IACT

// Full 8-entry SCPI error queue with -350 overflow semantics (L4)
#define ERR_Q_SZ 8U
static int16_t s_err_q[ERR_Q_SZ];
static uint8_t s_err_head = 0;
static uint8_t s_err_tail = 0;
static uint8_t s_err_cnt  = 0;

static void err_push(int16_t code) {
    if (s_err_cnt < ERR_Q_SZ) {
        s_err_q[s_err_head] = code;
        s_err_head = (uint8_t)((s_err_head + 1U) & (ERR_Q_SZ - 1U));
        s_err_cnt++;
    } else {
        // SCPI-99: replace last queued entry with -350 ("Queue overflow")
        uint8_t last = (uint8_t)((s_err_head + ERR_Q_SZ - 1U) & (ERR_Q_SZ - 1U));
        s_err_q[last] = -350;
    }
    if (code <= -100 && code > -200)      s_esr |= (1U << 5); // CME
    else if (code <= -200 && code > -300) s_esr |= (1U << 4); // EXE
    else                                  s_esr |= (1U << 3); // DDE
}

void scpi_push_error(int16_t code) {
    err_push(code);
}

void scpi_tick(void) {
    if (!s_cal_locked && (uint32_t)(millis() - s_cal_unlock_ms) >= CAL_SEC_TIMEOUT_MS) {
        s_cal_locked = true;
    }
}

static bool cal_is_unlocked(void) {
    scpi_tick();
    if (s_cal_locked) return false;
    s_cal_unlock_ms = millis();
    return true;
}

static int16_t err_pop(void) {
    if (s_err_cnt == 0U) return 0;
    int16_t code = s_err_q[s_err_tail];
    s_err_tail = (uint8_t)((s_err_tail + 1U) & (ERR_Q_SZ - 1U));
    s_err_cnt--;
    return code;
}

static void err_clear(void) {
    s_err_head = s_err_tail = s_err_cnt = 0;
    s_esr = 0;
}

static const char *err_msg(int16_t e) {
    static const struct { int16_t code; const char *str; } k_tbl[] = {
        {    0, "0,\"No error\"\r\n" },
        { -100, "-100,\"Command error\"\r\n" },
        { -200, "-200,\"Execution error\"\r\n" },
        { -221, "-221,\"Settings conflict\"\r\n" },
        { -222, "-222,\"Data out of range\"\r\n" },
        { -300, "-300,\"Device-specific error\"\r\n" },
        { -310, "-310,\"System error\"\r\n" },
        { -350, "-350,\"Queue overflow\"\r\n" },
        { -363, "-363,\"Input buffer overrun\"\r\n" },
    };
    for (size_t i = 0; i < sizeof(k_tbl) / sizeof(k_tbl[0]); i++) {
        if (k_tbl[i].code == e) return k_tbl[i].str;
    }
    return "-200,\"Execution error\"\r\n";
}

static char up_ch(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 0x20) : c;
}

static bool ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (up_ch(*a++) != up_ch(*b++)) return false;
    }
    return (*a == '\0' && *b == '\0');
}

static int parse_cal_slot(const char *name) {
    if (ieq(name, "VSET")) return 0;
    if (ieq(name, "ISET")) return 1;
    if (ieq(name, "VACT")) return 2;
    if (ieq(name, "IACT")) return 3;
    return -1;
}

// Overflow-safe decimal int32 parser (M5): returns 0=OK, -100=syntax, -222=overflow
static int parse_i32_dec(const char *s, int32_t *out) {
    if (!s) return -100;
    while (*s == ' ' || *s == '\t') s++;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }
    if (*s < '0' || *s > '9') return -100;
    int64_t v = 0;
    bool ovf = false;
    while (*s >= '0' && *s <= '9') {
        if (!ovf) {
            v = v * 10 + (int64_t)(*s - '0');
            if ((!neg && v > 2147483647LL) || (neg && v > 2147483648LL)) ovf = true;
        }
        s++;
    }
    while (*s == ' ' || *s == '\t') s++;
    if (*s != '\0') return -100;
    if (ovf) return -222;
    *out = neg ? (int32_t)(-v) : (int32_t)v;
    return 0;
}

static void put_i32(int32_t v) {
    if (v < 0) { usb_cdc_puts("-"); usb_cdc_put_u32((uint32_t)(-v)); }
    else       { usb_cdc_put_u32((uint32_t)v); }
}

// Overflow-safe fixed-point decimal parser (M5): returns 0=OK, -100=syntax/unit, -222=overflow
static int parse_milli(const char *s, int32_t *out, char expect_unit) {
    if (!s) return -100;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return -100;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }

    bool got_digit = false;
    bool ovf = false;
    int64_t whole = 0;
    while (*s >= '0' && *s <= '9') {
        got_digit = true;
        if (!ovf) {
            whole = whole * 10 + (int64_t)(*s - '0');
            if (whole > 1000000LL) ovf = true;
        }
        s++;
    }
    int64_t frac = 0;
    int32_t mult = 100;
    bool round_up = false;
    bool got_4th  = false;
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            got_digit = true;
            if (mult > 0) {
                frac += (int64_t)(*s - '0') * mult;
                mult /= 10;
            } else if (!got_4th) {
                got_4th  = true;
                round_up = (*s >= '5');
            }
            s++;
        }
    }
    if (!got_digit) return -100;
    while (*s == ' ' || *s == '\t') s++;
    if (*s != '\0') {
        if (expect_unit != '\0' && up_ch(*s) == expect_unit) {
            s++;
            while (*s == ' ' || *s == '\t') s++;
        }
        if (*s != '\0') return -100;
    }
    if (ovf) return -222;
    int64_t val = whole * 1000LL + frac + (round_up ? 1LL : 0LL);
    if (val > 2147483647LL) return -222;
    *out = neg ? (int32_t)(-val) : (int32_t)val;
    return 0;
}

static bool parse_bool_arg(const char *s, bool *out) {
    while (*s == ' ' || *s == '\t') s++;
    if (ieq(s, "1") || ieq(s, "ON"))  { *out = true;  return true; }
    if (ieq(s, "0") || ieq(s, "OFF")) { *out = false; return true; }
    return false;
}

static void put_milli(uint32_t milli) {
    uint32_t whole = milli / 1000U;
    uint32_t frac  = milli % 1000U;
    usb_cdc_put_u32(whole);
    char f[5] = {
        '.',
        (char)('0' + (frac / 100U) % 10U),
        (char)('0' + (frac / 10U)  % 10U),
        (char)('0' + (frac % 10U)),
        '\0'
    };
    usb_cdc_puts(f);
}

static void emit_riser_ver(uint16_t fw) {
    usb_cdc_put_u32(fw / 100U);
    usb_cdc_puts(".");
    uint32_t m = fw % 100U;
    char frac[3] = { (char)('0' + (m / 10U)), (char)('0' + (m % 10U)), '\0' };
    usb_cdc_puts(frac);
}

static void emit_updater_ver(void) {
    if (!updater_is_present()) { usb_cdc_puts("none"); return; }
    const uint8_t *p = (const uint8_t *)(uintptr_t)UPDATER_BASE;
    for (uint32_t i = 0; i + 12U < UPDATER_SIZE; i++) {
        if (memcmp(&p[i], "UPDATER,", 8) == 0) {
            char ver[13];
            uint32_t k = 0;
            while (k < 12U && (i + 8U + k) < UPDATER_SIZE) {
                char c = (char)p[i + 8U + k];
                if (c == ',' || c == '\r' || c == '\n' || c < 0x20 || c > 0x7E) break;
                ver[k++] = c;
            }
            ver[k] = '\0';
            if (k > 0) { usb_cdc_puts(ver); return; }
        }
    }
    usb_cdc_puts("unknown");
}

static void emit_meas_stat_ch(uint8_t ch, bool full_stat) {
    const psu_ch_t *c = &g_ch[ch];
    uint8_t st = c->status;
    put_milli(psu_raw_to_mv(psu_meas_v_raw(ch))); usb_cdc_puts(",");
    put_milli(psu_raw_to_ma(c->i_act_raw)); usb_cdc_puts(",");
    usb_cdc_puts((st & RSTAT_OUT_ON) ? "1," : "0,");
    usb_cdc_puts((st & RSTAT_CC) ? "CC," : "CV,");
    usb_cdc_puts(g_tracking ? "1" : "0");
    if (full_stat) {
        bool rf = c->reset_fault || ((c->extra & REXTRA_SYNC_REQ)  != 0U);
        bool cf = c->comm_fault  || ((c->extra & REXTRA_COMM_LOST) != 0U);
        usb_cdc_puts((st & RSTAT_OVP) ? ",1" : ",0");
        usb_cdc_puts((st & RSTAT_OCP) ? ",1" : ",0");
        usb_cdc_puts((st & RSTAT_OPP) ? ",1" : ",0");
        usb_cdc_puts((st & RSTAT_OT)  ? ",1" : ",0");
        usb_cdc_puts(g_remote   ? ",1" : ",0");
        usb_cdc_puts(c->comm_ok ? ",1" : ",0"); // R7(a): fields 11-13
        usb_cdc_puts(rf         ? ",1" : ",0");
        usb_cdc_puts(cf         ? ",1" : ",0");
    }
}

static void emit_setp_ch(uint8_t ch) {
    const psu_ch_t *c = &g_ch[ch];
    put_milli(psu_raw_to_mv(c->v_set_raw)); usb_cdc_puts(",");
    put_milli(psu_raw_to_ma(c->i_set_raw)); usb_cdc_puts(",");
    usb_cdc_puts((c->status & RSTAT_OUT_ON) ? "1," : "0,");
    usb_cdc_puts(g_tracking ? "1" : "0");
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
        err_push(-200);
        return;
    }
    usb_cdc_puts("OK\r\n");
    delay_ms(40);
    riser_link_shutdown_all();
    usb_cdc_disconnect();
    delay_ms(150);
    LPC_RTC->GPREG[0] = BOOT_MAGIC_UPDATER;
    LPC_RTC->GPREG[1] = 0;
    NVIC_SystemReset();
}

static void exec_one(char *cmd) {
    // Trim leading/trailing whitespace and optional leading ':'
    while (*cmd == ' ' || *cmd == '\t') cmd++;
    if (*cmd == ':') cmd++;
    size_t n = strlen(cmd);
    while (n > 0 && (cmd[n - 1] == ' ' || cmd[n - 1] == '\t')) cmd[--n] = '\0';
    if (n == 0) return;

    // Split command header from argument at first space
    char *arg = cmd;
    while (*arg && *arg != ' ' && *arg != '\t') arg++;
    if (*arg) {
        *arg++ = '\0';
        while (*arg == ' ' || *arg == '\t') arg++;
    }

    // --- IEEE 488.2 Common Commands ---
    if (ieq(cmd, "*IDN?")) {
        usb_cdc_puts("EA-Open,");
        usb_cdc_puts(g_psu_id.model);
        usb_cdc_puts(",");
        usb_cdc_puts(g_psu_id.serial);
        usb_cdc_puts("," FW_VERSION_STR "\r\n");
        return;
    }
    if (ieq(cmd, "*RST")) {
        psu_set_tracking(false);
        for (uint8_t ch = 0; ch < 2; ch++) {
            psu_set_output(ch, false);
            g_ch[ch].v_set_raw = 0;
            g_ch[ch].i_set_raw = 2560; // 10% Inom
            psu_set_ovp_raw(ch, PSU_RAW_MAX_PROT);
            psu_set_ocp_raw(ch, PSU_RAW_MAX_PROT);
            if (g_ch[ch].riser_fw >= 504U) {
                psu_set_v_slew(ch, 0);
                psu_set_p_soft(ch, 0);
                riser_set_fault_inj(ch, 0, 0);
            }
            if (g_ch[ch].riser_fw >= 505U) riser_clear_peaks(ch);
            psu_ack_alarms(ch);
        }
        s_sel_ch = 0;
        s_cal_locked = true;
        return;
    }
    if (ieq(cmd, "*CLS")) { err_clear(); return; }
    if (ieq(cmd, "*WAI")) {
        if (!riser_wait_opc(400U)) err_push(-300);
        return;
    }
    if (ieq(cmd, "*OPC")) {
        if (riser_wait_opc(400U)) s_esr |= 1U;
        else err_push(-300);
        return;
    }
    if (ieq(cmd, "*OPC?")) {
        if (!riser_wait_opc(400U)) err_push(-300); // N6: IEEE 488.2 *OPC? always returns 1
        usb_cdc_puts("1\r\n");
        return;
    }
    if (ieq(cmd, "*ESR?")) {
        usb_cdc_put_u32(s_esr); usb_cdc_puts("\r\n");
        s_esr = 0;
        return;
    }
    if (ieq(cmd, "*STB?")) {
        uint8_t stb = (s_err_cnt > 0U) ? 0x04U : 0x00U;
        if (s_esr) stb |= 0x20U;
        usb_cdc_put_u32(stb); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "*SAV") || ieq(cmd, "SYST:NVM:SAVE") || ieq(cmd, "SYSTEM:NVM:SAVE")) {
        if (!psu_nvm_save_settings()) err_push(-200);
        return;
    }
    if (ieq(cmd, "*RCL")) {
        if (g_nvm_slot >= 16U) { err_push(-200); return; }
        g_remote = true;
        psu_nvm_apply_settings();
        return;
    }

    // --- System Subsystem ---
    if (ieq(cmd, "SYST:ERR?") || ieq(cmd, "SYSTEM:ERROR?")) {
        usb_cdc_puts(err_msg(err_pop()));
        return;
    }
    if (ieq(cmd, "SYST:VERS?") || ieq(cmd, "SYSTEM:VERSION?")) {
        usb_cdc_puts("1999.0\r\n");
        return;
    }
    if (ieq(cmd, "SYST:NOM?") || ieq(cmd, "SYSTEM:NOMINAL?")) {
        put_milli(g_psu_id.nom_mv); usb_cdc_puts(",");
        put_milli(g_psu_id.nom_ma); usb_cdc_puts(",");
        put_milli(g_psu_id.nom_mw); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "SYST:FW:VER?") || ieq(cmd, "SYSTEM:FIRMWARE:VERSION?")) {
        usb_cdc_puts(FW_VERSION_STR ",");
        emit_riser_ver(g_ch[0].riser_fw); usb_cdc_puts(",");
        emit_riser_ver(g_ch[1].riser_fw); usb_cdc_puts(",");
        emit_updater_ver(); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "SYST:REM") || ieq(cmd, "SYSTEM:REMOTE")) {
        g_remote = true; g_rwl = false; return;
    }
    if (ieq(cmd, "SYST:RWL") || ieq(cmd, "SYSTEM:RWLOCK")) {
        g_remote = true; g_rwl = true; return;
    }
    if (ieq(cmd, "SYST:LOC") || ieq(cmd, "SYSTEM:LOCAL")) {
        g_remote = false; g_rwl = false; return;
    }
    if (ieq(cmd, "SYST:NVM:INFO?")) {
        usb_cdc_puts("NVM: slot="); usb_cdc_put_u32(g_nvm_slot);
        usb_cdc_puts(" seq=");      usb_cdc_put_u32(g_nvm.seq);
        usb_cdc_puts(" crc=0x");    usb_cdc_put_hex32(g_nvm.crc32);
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "SYST:FWUP:ENTER")) {
        if (strcmp(arg, FWUP_TOKEN) == 0) enter_updater_safely();
        else err_push(-200);
        return;
    }
    if (ieq(cmd, "SYST:REBOOT")) {
        usb_cdc_puts("OK\r\n");
        delay_ms(40);
        riser_link_shutdown_all();
        usb_cdc_disconnect();
        delay_ms(150);
        LPC_RTC->GPREG[0] = BOOT_MAGIC_NONE;
        LPC_RTC->GPREG[1] = 0;
        NVIC_SystemReset();
        return;
    }

    // --- Instrument Channel Selection ---
    if (ieq(cmd, "INST:NSEL?") || ieq(cmd, "INSTRUMENT:NSELECT?")) {
        usb_cdc_put_u32(s_sel_ch + 1U); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "INST:NSEL") || ieq(cmd, "INSTRUMENT:NSELECT")) {
        if (ieq(arg, "1"))      s_sel_ch = 0;
        else if (ieq(arg, "2")) s_sel_ch = 1;
        else err_push(-222);
        return;
    }
    if (ieq(cmd, "INST?") || ieq(cmd, "INST:SEL?") || ieq(cmd, "INSTRUMENT:SELECT?")) {
        usb_cdc_puts(s_sel_ch == 0 ? "CH1\r\n" : "CH2\r\n");
        return;
    }
    if (ieq(cmd, "INST") || ieq(cmd, "INST:SEL") || ieq(cmd, "INSTRUMENT:SELECT")) {
        if (ieq(arg, "CH1") || ieq(arg, "OUT1") || ieq(arg, "OUTP1"))      s_sel_ch = 0;
        else if (ieq(arg, "CH2") || ieq(arg, "OUT2") || ieq(arg, "OUTP2")) s_sel_ch = 1;
        else err_push(-222);
        return;
    }

    // --- Output & Tracking ---
    if (ieq(cmd, "OUTP?") || ieq(cmd, "OUTP:STAT?") || ieq(cmd, "OUTPUT?") || ieq(cmd, "OUTPUT:STATE?")) {
        usb_cdc_puts((g_ch[s_sel_ch].status & RSTAT_OUT_ON) ? "1\r\n" : "0\r\n");
        return;
    }
    if (ieq(cmd, "OUTP") || ieq(cmd, "OUTP:STAT") || ieq(cmd, "OUTPUT") || ieq(cmd, "OUTPUT:STATE")) {
        bool on = false;
        if (!parse_bool_arg(arg, &on)) { err_push(-100); return; }
        g_remote = true;
        if (!psu_set_output(s_sel_ch, on)) err_push(-221); // N3: report refused ON while fault latched
        return;
    }
    if (ieq(cmd, "OUTP:ALL?") || ieq(cmd, "OUTPUT:ALL?")) {
        usb_cdc_puts((g_ch[0].status & RSTAT_OUT_ON) ? "1," : "0,");
        usb_cdc_puts((g_ch[1].status & RSTAT_OUT_ON) ? "1\r\n" : "0\r\n");
        return;
    }
    if (ieq(cmd, "OUTP:ALL") || ieq(cmd, "OUTPUT:ALL")) {
        bool on = false;
        if (!parse_bool_arg(arg, &on)) { err_push(-100); return; }
        g_remote = true;
        bool ok0 = psu_set_output(0, on);
        bool ok1 = psu_set_output(1, on);
        if (!ok0 || !ok1) err_push(-221);
        return;
    }
    if (ieq(cmd, "OUTP:TRAC?") || ieq(cmd, "OUTP:TRAC:STAT?") || ieq(cmd, "OUTPUT:TRACK?")) {
        usb_cdc_puts(g_tracking ? "1\r\n" : "0\r\n");
        return;
    }
    if (ieq(cmd, "OUTP:TRAC") || ieq(cmd, "OUTP:TRAC:STAT") || ieq(cmd, "OUTPUT:TRACK")) {
        bool on = false;
        if (!parse_bool_arg(arg, &on)) { err_push(-100); return; }
        g_remote = true;
        psu_set_tracking(on);
        return;
    }
    if (ieq(cmd, "OUTP:PROT:CLE") || ieq(cmd, "OUTPUT:PROTECTION:CLEAR")) {
        g_remote = true;
        if (g_tracking) {
            psu_ack_alarms(0);
            psu_ack_alarms(1);
        } else {
            psu_ack_alarms(s_sel_ch);
        }
        return;
    }

    // --- Voltage / Current Setpoints & OVP / OCP ---
    if (ieq(cmd, "VOLT?") || ieq(cmd, "VOLT:LEV?") || ieq(cmd, "SOUR:VOLT?") || ieq(cmd, "VOLTAGE?")) {
        put_milli(psu_raw_to_mv(g_ch[s_sel_ch].v_set_raw));
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "VOLT") || ieq(cmd, "VOLT:LEV") || ieq(cmd, "SOUR:VOLT") || ieq(cmd, "VOLTAGE")) {
        int32_t mv = 0;
        int rc = parse_milli(arg, &mv, 'V');
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (mv < 0 || (uint32_t)mv > g_psu_id.nom_mv) { err_push(-222); return; }
        g_remote = true;
        psu_set_v_raw(s_sel_ch, psu_mv_to_raw((uint32_t)mv, PSU_RAW_MAX_SET));
        return;
    }
    if (ieq(cmd, "CURR?") || ieq(cmd, "CURR:LEV?") || ieq(cmd, "SOUR:CURR?") || ieq(cmd, "CURRENT?")) {
        put_milli(psu_raw_to_ma(g_ch[s_sel_ch].i_set_raw));
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "CURR") || ieq(cmd, "CURR:LEV") || ieq(cmd, "SOUR:CURR") || ieq(cmd, "CURRENT")) {
        int32_t ma = 0;
        int rc = parse_milli(arg, &ma, 'A');
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (ma < 0 || (uint32_t)ma > g_psu_id.nom_ma) { err_push(-222); return; }
        g_remote = true;
        psu_set_i_raw(s_sel_ch, psu_ma_to_raw((uint32_t)ma, PSU_RAW_MAX_SET));
        return;
    }
    if (ieq(cmd, "VOLT:PROT?") || ieq(cmd, "VOLT:PROT:LEV?") || ieq(cmd, "SOUR:VOLT:PROT?")) {
        put_milli(psu_raw_to_mv(g_ch[s_sel_ch].ovp_raw));
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "VOLT:PROT") || ieq(cmd, "VOLT:PROT:LEV") || ieq(cmd, "SOUR:VOLT:PROT")) {
        int32_t mv = 0;
        uint32_t max_ovp = (g_psu_id.nom_mv * 11U) / 10U;
        int rc = parse_milli(arg, &mv, 'V');
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (mv < 0 || (uint32_t)mv > max_ovp) { err_push(-222); return; }
        g_remote = true;
        psu_set_ovp_raw(s_sel_ch, psu_mv_to_raw((uint32_t)mv, PSU_RAW_MAX_PROT));
        return;
    }
    if (ieq(cmd, "CURR:PROT?") || ieq(cmd, "CURR:PROT:LEV?") || ieq(cmd, "SOUR:CURR:PROT?")) {
        put_milli(psu_raw_to_ma(g_ch[s_sel_ch].ocp_raw));
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "CURR:PROT") || ieq(cmd, "CURR:PROT:LEV") || ieq(cmd, "SOUR:CURR:PROT")) {
        int32_t ma = 0;
        uint32_t max_ocp = (g_psu_id.nom_ma * 11U) / 10U;
        int rc = parse_milli(arg, &ma, 'A');
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (ma < 0 || (uint32_t)ma > max_ocp) { err_push(-222); return; }
        g_remote = true;
        psu_set_ocp_raw(s_sel_ch, psu_ma_to_raw((uint32_t)ma, PSU_RAW_MAX_PROT));
        return;
    }

    if (ieq(cmd, "VOLT:SLEW?") || ieq(cmd, "SOUR:VOLT:SLEW?")) {
        uint16_t cps = 0;
        if (g_ch[s_sel_ch].riser_fw < 504U || !riser_get_u16_obj(s_sel_ch, 0x1F, &cps)) { err_push(-200); return; }
        uint32_t mv_s = (uint32_t)(((uint64_t)cps * g_psu_id.nom_mv + 12800ULL) / 25600ULL);
        put_milli(mv_s); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "VOLT:SLEW") || ieq(cmd, "SOUR:VOLT:SLEW")) {
        int32_t mv_s = 0;
        int rc = parse_milli(arg, &mv_s, 'V');
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (mv_s < 0 || mv_s > 100000) { err_push(-222); return; }
        if (g_ch[s_sel_ch].riser_fw < 504U) { err_push(-200); return; }
        uint32_t cps = (uint32_t)(((uint64_t)mv_s * 25600ULL + (g_psu_id.nom_mv / 2U)) / g_psu_id.nom_mv);
        if (mv_s > 0 && cps == 0) cps = 1;
        if (cps > 65535U) cps = 65535U;
        g_remote = true;
        if (!psu_set_v_slew(s_sel_ch, (uint16_t)cps)) { err_push(-200); return; }
        return;
    }
    if (ieq(cmd, "POW:LIM?") || ieq(cmd, "SOUR:POW:LIM?")) {
        uint16_t praw = 0;
        if (g_ch[s_sel_ch].riser_fw < 504U || !riser_get_u16_obj(s_sel_ch, 0x20, &praw)) { err_push(-200); return; }
        uint32_t p_full_mw = (uint32_t)(((uint64_t)g_psu_id.nom_mv * g_psu_id.nom_ma) / 1000ULL);
        uint32_t mw = (uint32_t)(((uint64_t)praw * p_full_mw + 5000ULL) / 10000ULL);
        put_milli(mw); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "POW:LIM") || ieq(cmd, "SOUR:POW:LIM")) {
        int32_t mw = 0;
        int rc = parse_milli(arg, &mw, 'W');
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (mw < 0 || (uint32_t)mw > g_psu_id.nom_mw) { err_push(-222); return; }
        if (g_ch[s_sel_ch].riser_fw < 504U) { err_push(-200); return; }
        uint32_t p_full_mw = (uint32_t)(((uint64_t)g_psu_id.nom_mv * g_psu_id.nom_ma) / 1000ULL);
        uint32_t praw = (uint32_t)(((uint64_t)mw * 10000ULL + (p_full_mw / 2U)) / p_full_mw);
        if (mw > 0 && praw == 0) praw = 1;
        if (praw > 4762U) praw = 4762U;
        g_remote = true;
        if (!psu_set_p_soft(s_sel_ch, (uint16_t)praw)) { err_push(-200); return; }
        return;
    }

    if (ieq(cmd, "APPL?") || ieq(cmd, "APPLY?")) {
        put_milli(psu_raw_to_mv(g_ch[s_sel_ch].v_set_raw)); usb_cdc_puts(",");
        put_milli(psu_raw_to_ma(g_ch[s_sel_ch].i_set_raw)); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "APPL") || ieq(cmd, "APPLY")) {
        char *comma = strchr(arg, ',');
        if (comma) *comma++ = '\0';
        int32_t mv = 0, ma = -1;
        int rc = parse_milli(arg, &mv, 'V');
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (mv < 0 || (uint32_t)mv > g_psu_id.nom_mv) { err_push(-222); return; }
        if (comma) {
            rc = parse_milli(comma, &ma, 'A');
            if (rc != 0) { err_push((int16_t)rc); return; }
            if (ma < 0 || (uint32_t)ma > g_psu_id.nom_ma) { err_push(-222); return; }
        }
        g_remote = true;
        psu_set_v_raw(s_sel_ch, psu_mv_to_raw((uint32_t)mv, PSU_RAW_MAX_SET));
        if (ma >= 0) psu_set_i_raw(s_sel_ch, psu_ma_to_raw((uint32_t)ma, PSU_RAW_MAX_SET));
        return;
    }

    // --- Measurements & Questionable Status ---
    if (ieq(cmd, "MEAS:ALL?") || ieq(cmd, "MEASURE:ALL?")) {
        emit_meas_stat_ch(s_sel_ch, false);
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:BOTH?")) {
        emit_meas_stat_ch(0, false);
        usb_cdc_puts("|");
        emit_meas_stat_ch(1, false);
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:STAT:BOTH?")) {
        emit_meas_stat_ch(0, true);
        usb_cdc_puts("|");
        emit_meas_stat_ch(1, true);
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "SETP:BOTH?")) {
        emit_setp_ch(0);
        usb_cdc_puts("|");
        emit_setp_ch(1);
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "PROT:BOTH?")) {
        put_milli(psu_raw_to_mv(g_ch[0].ovp_raw)); usb_cdc_puts(",");
        put_milli(psu_raw_to_ma(g_ch[0].ocp_raw)); usb_cdc_puts("|");
        put_milli(psu_raw_to_mv(g_ch[1].ovp_raw)); usb_cdc_puts(",");
        put_milli(psu_raw_to_ma(g_ch[1].ocp_raw)); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:VOLT?") || ieq(cmd, "MEAS:VOLT:DC?") || ieq(cmd, "MEASURE:VOLTAGE?")) {
        put_milli(psu_raw_to_mv(psu_meas_v_raw(s_sel_ch)));
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:CURR?") || ieq(cmd, "MEAS:CURR:DC?") || ieq(cmd, "MEASURE:CURRENT?")) {
        put_milli(psu_raw_to_ma(g_ch[s_sel_ch].i_act_raw));
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:POW?") || ieq(cmd, "MEAS:POW:DC?") || ieq(cmd, "MEASURE:POWER?")) {
        uint32_t mv = psu_raw_to_mv(psu_meas_v_raw(s_sel_ch));
        uint32_t ma = psu_raw_to_ma(g_ch[s_sel_ch].i_act_raw);
        uint32_t mw = (uint32_t)(((uint64_t)mv * (uint64_t)ma + 500U) / 1000U);
        put_milli(mw);
        usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:TEMP?") || ieq(cmd, "MEASURE:TEMPERATURE?")) {
        riser_telem_t t;
        if (!riser_get_telemetry(s_sel_ch, &t)) { err_push(-200); return; }
        usb_cdc_put_u32(t.temp_cal); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:VOLT:MIN?") || ieq(cmd, "MEASURE:VOLTAGE:MIN?")) {
        uint16_t vm = 0, ip = 0;
        if (!riser_get_peaks(s_sel_ch, &vm, &ip)) { err_push(-200); return; }
        put_milli(psu_raw_to_mv(vm)); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:CURR:PEAK?") || ieq(cmd, "MEASURE:CURRENT:PEAK?")) {
        uint16_t vm = 0, ip = 0;
        if (!riser_get_peaks(s_sel_ch, &vm, &ip)) { err_push(-200); return; }
        put_milli(psu_raw_to_ma(ip)); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:PEAK?") || ieq(cmd, "MEASURE:PEAK?")) {
        uint16_t vm = 0, ip = 0;
        if (!riser_get_peaks(s_sel_ch, &vm, &ip)) { err_push(-200); return; }
        put_milli(psu_raw_to_mv(vm)); usb_cdc_puts(",");
        put_milli(psu_raw_to_ma(ip)); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "MEAS:PEAK:CLE") || ieq(cmd, "MEASURE:PEAK:CLEAR")) {
        if (!riser_clear_peaks(s_sel_ch)) { err_push(-200); return; }
        return;
    }
    if (ieq(cmd, "STAT:QUES:COND?") || ieq(cmd, "STATUS:QUESTIONABLE:CONDITION?")) {
        uint8_t st = g_ch[s_sel_ch].status;
        uint32_t q = 0;
        if (st & RSTAT_OUT_ON) {
            q |= (1U << 8);
            q |= (st & RSTAT_CC) ? (1U << 1) : (1U << 0);
        }
        if (st & RSTAT_OVP) q |= (1U << 4);
        if (st & RSTAT_OCP) q |= (1U << 5);
        if (st & RSTAT_OPP) q |= (1U << 6);
        if (st & RSTAT_OT)  q |= (1U << 7);
        usb_cdc_put_u32(q); usb_cdc_puts("\r\n");
        return;
    }

    // --- Guarded Calibration Subsystem (Stage 3.4) ---
    if (ieq(cmd, "CAL:SEC:STAT?") || ieq(cmd, "CALIBRATION:SECURE:STATE?")) {
        scpi_tick();
        usb_cdc_puts(s_cal_locked ? "1\r\n" : "0\r\n");
        return;
    }
    if (ieq(cmd, "CAL:SEC:STAT") || ieq(cmd, "CALIBRATION:SECURE:STATE")) {
        char *comma = strchr(arg, ',');
        if (comma) *comma++ = '\0';
        while (*arg == ' ' || *arg == '\t') arg++;
        if (ieq(arg, "ON") || ieq(arg, "1")) {
            s_cal_locked = true;
            return;
        }
        if ((ieq(arg, "OFF") || ieq(arg, "0")) && comma) {
            while (*comma == ' ' || *comma == '\t') comma++;
            if (strcmp(comma, CAL_SEC_PIN) == 0) {
                s_cal_locked    = false;
                s_cal_unlock_ms = millis();
                return;
            }
            err_push(-222);
            return;
        }
        err_push(-100);
        return;
    }
    if (ieq(cmd, "CAL:RAW?")) {
        riser_telem_t t;
        if (!riser_get_telemetry(s_sel_ch, &t)) { err_push(-200); return; }
        const psu_ch_t *c = &g_ch[s_sel_ch];
        usb_cdc_put_u32(t.v_os16);    usb_cdc_puts(",");
        usb_cdc_put_u32(t.i_os16);    usb_cdc_puts(",");
        usb_cdc_put_u32(c->v_act_raw); usb_cdc_puts(",");
        put_i32(t.i_signed);          usb_cdc_puts(",");
        usb_cdc_put_u32(c->v_set_raw); usb_cdc_puts(",");
        usb_cdc_put_u32(c->i_set_raw); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "CAL:COEF?")) {
        int slot = parse_cal_slot(arg);
        if (slot < 0) { err_push(-100); return; }
        uint32_t g = 0; int32_t o = 0;
        if (!riser_get_cal(s_sel_ch, k_cal_slot_to_riser[slot], &g, &o)) { err_push(-200); return; }
        bool is_user = (g_cal_work.cal_mask[s_sel_ch] & (1U << slot)) != 0;
        usb_cdc_put_u32(g); usb_cdc_puts(",");
        put_i32(o);         usb_cdc_puts(is_user ? ",USER\r\n" : ",FACT\r\n");
        return;
    }
    if (ieq(cmd, "CAL:COEF")) {
        if (!cal_is_unlocked()) { err_push(-200); return; }
        if (g_ch[s_sel_ch].riser_fw < 500U) { err_push(-200); return; }
        char *c1 = strchr(arg, ',');
        char *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        if (!c1 || !c2) { err_push(-100); return; }
        *c1++ = '\0'; *c2++ = '\0';
        int slot = parse_cal_slot(arg);
        int32_t g_i = 0, o_i = 0;
        int rc1 = parse_i32_dec(c1, &g_i);
        int rc2 = parse_i32_dec(c2, &o_i);
        if (slot < 0) { err_push(-100); return; }
        if (rc1 != 0) { err_push((int16_t)rc1); return; }
        if (rc2 != 0) { err_push((int16_t)rc2); return; }
        if (g_i < 10000 || g_i > 120000 || o_i < -8000 || o_i > 8000) { err_push(-222); return; }
        g_remote = true;
        if (!riser_set_cal(s_sel_ch, k_cal_slot_to_riser[slot], (uint32_t)g_i, o_i)) { err_push(-200); return; }
        // M4: mutate working RAM cal only; *SAV cannot persist uncommitted trial calibration
        g_cal_work.cal[s_sel_ch][slot].gain   = (uint32_t)g_i;
        g_cal_work.cal[s_sel_ch][slot].offset = o_i;
        g_cal_work.cal_mask[s_sel_ch] |= (uint8_t)(1U << slot);
        return;
    }
    if (ieq(cmd, "CAL:QUAD?")) {
        int16_t ks = 0, ka = 0;
        if (!riser_get_quad(s_sel_ch, &ks, &ka)) { err_push(-200); return; }
        put_i32(ks); usb_cdc_puts(","); put_i32(ka); usb_cdc_puts("\r\n");
        return;
    }
    if (ieq(cmd, "CAL:QUAD")) {
        if (!cal_is_unlocked()) { err_push(-200); return; }
        char *c1 = strchr(arg, ',');
        if (!c1) { err_push(-100); return; }
        *c1++ = '\0';
        int32_t ks = 0, ka = 0;
        int rc1 = parse_i32_dec(arg, &ks);
        int rc2 = parse_i32_dec(c1, &ka);
        if (rc1 != 0) { err_push((int16_t)rc1); return; }
        if (rc2 != 0) { err_push((int16_t)rc2); return; }
        if (ks < -500 || ks > 500 || ka < -500 || ka > 500) { err_push(-222); return; }
        g_remote = true;
        if (!riser_set_quad(s_sel_ch, (int16_t)ks, (int16_t)ka)) { err_push(-200); return; }
        g_cal_work.cal_k2[s_sel_ch][0] = (int16_t)ks;
        g_cal_work.cal_k2[s_sel_ch][1] = (int16_t)ka;
        return;
    }
    if (ieq(cmd, "CAL:SAVE")) {
        if (!cal_is_unlocked()) { err_push(-200); return; }
        g_remote = true;
        nvm_commit_cal();
        if (!nvm_save()) err_push(-200);
        return;
    }
    if (ieq(cmd, "CAL:DEF")) {
        if (!cal_is_unlocked()) { err_push(-200); return; }
        g_remote = true;
        g_cal_work.cal_mask[s_sel_ch] = 0;
        memset(g_cal_work.cal[s_sel_ch], 0, sizeof(g_cal_work.cal[s_sel_ch]));
        g_cal_work.cal_k2[s_sel_ch][0] = 0;
        g_cal_work.cal_k2[s_sel_ch][1] = 0;
        // N2: commit ONLY the selected channel so CAL:DEF cannot persist uncommitted cal on the other channel
        nvm_commit_cal_ch(s_sel_ch);
        if (!riser_reset_factory_cal(s_sel_ch) || !nvm_save()) err_push(-200);
        return;
    }

    // --- Diagnostics ---
    if (ieq(cmd, "DIAG:STATE?")) {
        emit_ch_state(0);
        emit_ch_state(1);
        usb_cdc_puts("SYS: up_ms="); usb_cdc_put_u32(millis());
        usb_cdc_puts(" track=");     usb_cdc_put_u32(g_tracking ? 1 : 0);
        usb_cdc_puts(" rem=");       usb_cdc_put_u32(g_remote ? 1 : 0);
        usb_cdc_puts(" upd=");       usb_cdc_put_u32(updater_is_present() ? 1 : 0);
        usb_cdc_puts(" txdrop=");    usb_cdc_put_u32(usb_cdc_tx_drops());
        usb_cdc_puts(" usbrst=");    usb_cdc_put_u32(usb_cdc_reset_cnt());
        usb_cdc_puts(" rstbusy=");   usb_cdc_put_u32(usb_cdc_reset_busy_cnt());
        usb_cdc_puts("\r\nOK\r\n");
        return;
    }
    if (ieq(cmd, "DIAG:LCD?")) {
        char txt[12];
        uint16_t fl = 0;
        display_get_snapshot(0, txt, &fl);
        usb_cdc_puts("LCD1: \""); usb_cdc_puts(txt); usb_cdc_puts("\" fl=0x"); usb_cdc_put_hex16(fl); usb_cdc_puts("\r\n");
        display_get_snapshot(1, txt, &fl);
        usb_cdc_puts("LCD2: \""); usb_cdc_puts(txt); usb_cdc_puts("\" fl=0x"); usb_cdc_put_hex16(fl); usb_cdc_puts("\r\n");
        usb_cdc_puts("OK\r\n");
        return;
    }
    if (ieq(cmd, "DIAG:KEYS?")) {
        usb_cdc_puts("KEYS: p0=0x"); usb_cdc_put_hex32(LPC_GPIO[0].PIN);
        usb_cdc_puts(" p2=0x");      usb_cdc_put_hex32(LPC_GPIO[2].PIN);
        usb_cdc_puts(" held=0x");    usb_cdc_put_hex16(keypad_held_mask());
        usb_cdc_puts(" ab=");
        for (int i = 0; i < 4; i++) {
            if (i) usb_cdc_puts(",");
            usb_cdc_put_u32(keypad_get_enc_ab((enc_id_t)i));
        }
        usb_cdc_puts("\r\nOK\r\n");
        return;
    }
    if (ieq(cmd, "DIAG:RISER?")) {
        for (uint8_t ch = 0; ch < 2; ch++) {
            const psu_ch_t *c = &g_ch[ch];
            usb_cdc_puts(ch == 0 ? "CH1: fw=" : "CH2: fw=");
            usb_cdc_put_u32(c->riser_fw);
            usb_cdc_puts(" ram="); usb_cdc_put_u32(c->ram_booted ? 1 : 0);
            usb_cdc_puts(" err="); usb_cdc_put_u32(c->isp_err);
            riser_telem_t t;
            if (riser_get_telemetry(ch, &t)) {
                usb_cdc_puts(" pwm=");   usb_cdc_put_u32(t.pwm_bits);
                usb_cdc_puts(" vos16="); usb_cdc_put_u32(t.v_os16);
                usb_cdc_puts(" ios16="); usb_cdc_put_u32(t.i_os16);
                usb_cdc_puts(" isgn=");
                if (t.i_signed < 0) { usb_cdc_puts("-"); usb_cdc_put_u32((uint32_t)(-t.i_signed)); }
                else                { usb_cdc_put_u32((uint32_t)t.i_signed); }
                usb_cdc_puts(" temp=");  usb_cdc_put_u32(t.temp_cal);
                usb_cdc_puts(" tpwm=");  usb_cdc_put_u32(t.therm_pwm);
                usb_cdc_puts(" ref=");   usb_cdc_put_u32(t.ref_os16);
                usb_cdc_puts(" lp=");    usb_cdc_put_u32(t.loop_os16);
                if (c->riser_fw >= 505U) {
                    usb_cdc_puts(" wdt=");  usb_cdc_put_u32(t.wdt_reset);
                    usb_cdc_puts(" vmin="); usb_cdc_put_u32(t.v_min_raw);
                    usb_cdc_puts(" ipk=");  usb_cdc_put_u32(t.i_peak_raw);
                }
                if (c->riser_fw >= 506U) {
                    usb_cdc_puts(" ext=0x"); usb_cdc_put_hex8(c->extra);
                }
            }
            usb_cdc_puts("\r\n");
        }
        usb_cdc_puts("OK\r\n");
        return;
    }
    if (ieq(cmd, "DIAG:RISER:FAULT")) {
        if (ieq(arg, "OFF")) {
            g_remote = true;
            if (!riser_set_fault_inj(s_sel_ch, 0, 0)) err_push(-200);
            return;
        }
        if (!cal_is_unlocked()) { err_push(-200); return; }
        if (ieq(arg, "OPP")) {
            g_remote = true;
            if (!riser_set_fault_inj(s_sel_ch, 1U, 0)) err_push(-200);
            return;
        }
        if (ieq(arg, "WDT")) {
            // N12: refuse WDT fault injection while target channel is ON
            if (g_ch[s_sel_ch].out_req || (g_ch[s_sel_ch].status & RSTAT_OUT_ON)) {
                err_push(-200);
                return;
            }
            g_remote = true;
            if (!riser_set_fault_inj(s_sel_ch, 4U, 0)) err_push(-200);
            return;
        }
        char *c1 = strchr(arg, ',');
        if (c1) {
            *c1++ = '\0';
            int32_t tv = 0;
            if (ieq(arg, "OTP")) {
                int rc = parse_i32_dec(c1, &tv);
                if (rc != 0) { err_push((int16_t)rc); return; }
                // M2: hot-only OTP injection (< OTP_TRIP_THRES = 0x3300 = 13056)
                if (tv <= 0 || tv >= 13056) { err_push(-222); return; }
                g_remote = true;
                if (!riser_set_fault_inj(s_sel_ch, 2U, (uint16_t)tv)) err_push(-200);
                return;
            }
        }
        err_push(-100);
        return;
    }
    if (ieq(cmd, "DIAG:LINK:DROP")) {
        if (!cal_is_unlocked()) { err_push(-200); return; }
        int32_t ms = 0;
        int rc = parse_i32_dec(arg, &ms);
        if (rc != 0) { err_push((int16_t)rc); return; }
        if (ms < 100 || ms > 5000) { err_push(-222); return; }
        g_remote = true;
        riser_test_drop_link(s_sel_ch, (uint32_t)ms);
        return;
    }
    if (ieq(cmd, "DIAG:RISER:PWM")) {
        if (!cal_is_unlocked()) { err_push(-200); return; }
        // H2: refuse PWM reconfiguration while either output is ON
        if (g_ch[0].out_req || g_ch[1].out_req ||
            (g_ch[0].status & RSTAT_OUT_ON) || (g_ch[1].status & RSTAT_OUT_ON)) {
            err_push(-200);
            return;
        }
        int32_t bits = 0;
        int rc = parse_i32_dec(arg, &bits);
        if (rc != 0) { err_push((int16_t)rc); return; }
        if ((bits != 10 && bits != 12 && bits != 13 && bits != 14) || g_ch[s_sel_ch].riser_fw < 500U) {
            err_push(-222);
            return;
        }
        g_remote = true;
        if (!riser_set_u16_obj(s_sel_ch, 0x1A, (uint16_t)bits)) err_push(-300);
        return;
    }

    err_push(-100);
}

void scpi_init(void) {
    s_sel_ch = 0;
    s_cal_locked = true;
    err_clear();
    g_rwl = false;
}

void scpi_process_line(char *line) {
    // Support semicolon-chained SCPI commands (e.g. "INST:NSEL 1;VOLT 5.0;OUTP ON")
    char *p = line;
    while (p && *p) {
        char *semi = strchr(p, ';');
        if (semi) *semi = '\0';
        exec_one(p);
        p = semi ? (semi + 1) : NULL;
    }
    usb_cdc_discard_partial(); // NIT-3: discard any staged bytes lacking '\n'
}
