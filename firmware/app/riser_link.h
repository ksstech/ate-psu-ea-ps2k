#ifndef APP_RISER_LINK_H_
#define APP_RISER_LINK_H_

#include <stdbool.h>
#include <stdint.h>

#define PSU_RAW_MAX_SET   25600U // 100.0%
#define PSU_RAW_MAX_PROT  28160U // 110.0%

// Riser 0x17 status byte bits (verified in Stage 2 V4.06 disassembly)
#define RSTAT_OUT_ON      (1U << 0)
#define RSTAT_CC          (1U << 2)
#define RSTAT_OVP         (1U << 4)
#define RSTAT_OCP         (1U << 5)
#define RSTAT_OPP         (1U << 6)
#define RSTAT_OT          (1U << 7)
#define RSTAT_ALARM_MASK  (RSTAT_OVP | RSTAT_OCP | RSTAT_OPP | RSTAT_OT)

// 0x16 control byte bits (bit 7 identifies OpenFront >= 0.5.2)
#define RCTRL_OUT_ON      (1U << 0)
#define RCTRL_ACK         (1U << 1)
#define RCTRL_OPEN_FRONT  (1U << 7)

// Riser 0x17 byte 6 extra status flags (OpenRiser >= v5.06)
#define REXTRA_SYNC_REQ   (1U << 0) // Fresh boot/reset awaiting front re-sync ack
#define REXTRA_WDT_BOOT   (1U << 1) // Previous reset was caused by WWDT
#define REXTRA_COMM_LOST  (1U << 2) // Latched comms timeout on riser
#define REXTRA_FAULT_INJ  (1U << 3) // Guarded fault injection active
#define REXTRA_NTC_FAULT  (1U << 4) // NTC open/short plausibility fault

typedef struct {
    char     model[17];
    char     serial[17];
    char     article[17];
    uint32_t nom_mv;  // e.g. 42000 mV
    uint32_t nom_ma;  // e.g. 6000 mA
    uint32_t nom_mw;  // e.g. 100000 mW
} psu_identity_t;

typedef struct {
    uint16_t v_os16;
    uint16_t i_os16;
    uint16_t ref_os16;
    uint16_t loop_os16;
    int32_t  i_signed;
    uint16_t temp_cal;
    uint16_t therm_pwm;
    uint16_t wdt_reset;
    uint16_t v_min_raw;
    uint16_t i_peak_raw;
    uint8_t  pwm_bits;
} riser_telem_t;

typedef struct {
    bool     comm_ok;
    bool     ram_booted;
    uint8_t  isp_err;
    uint16_t riser_fw;
    uint16_t riser_hw;
    uint16_t pmax_raw;

    bool     out_req;
    bool     ack_req;
    bool     ack_wait_fresh;  // N15: waiting for post-ACK fresh 0x17 frame
    uint32_t ack_poll_rx_cnt; // N15: rx_ok_cnt of poll that carried RCTRL_ACK
    uint16_t v_set_raw;
    uint16_t i_set_raw;
    uint16_t ovp_raw;
    uint16_t ocp_raw;
    uint16_t v_slew_cps;
    uint16_t p_soft_raw;
    bool     ovp_dirty;
    bool     ocp_dirty;

    uint8_t  status;
    uint8_t  extra;        // Riser 0x17 byte 6 flags (OpenRiser >= v5.06)
    bool     synced_once;  // True once initial boot sync completed
    bool     reset_fault;  // Latched on unexpected mid-run riser reset (H1)
    bool     comm_fault;   // Latched on comm loss while active (M1)
    uint32_t drop_until_ms;// Guarded test hook: pause UART polls until millis() reaches this
    uint16_t v_act_raw;
    uint16_t i_act_raw;
    uint32_t rx_ok_cnt;
    uint32_t rx_err_cnt;
    uint32_t last_rx_ms;
} psu_ch_t;

extern psu_identity_t g_psu_id;
extern psu_ch_t       g_ch[2];
extern bool           g_tracking;
extern bool           g_remote;

void     riser_link_init(void);
void     riser_link_poll(void);
bool     riser_wait_opc(uint32_t timeout_ms);
void     riser_link_shutdown_all(void);

uint32_t psu_raw_to_mv(uint16_t raw);
uint32_t psu_raw_to_ma(uint16_t raw);
uint16_t psu_mv_to_raw(uint32_t mv, uint16_t max_raw);
uint16_t psu_ma_to_raw(uint32_t ma, uint16_t max_raw);
uint16_t psu_meas_v_raw(uint8_t ch);

void     psu_set_v_raw(uint8_t ch, uint16_t raw);
void     psu_set_i_raw(uint8_t ch, uint16_t raw);
void     psu_set_ovp_raw(uint8_t ch, uint16_t raw);
void     psu_set_ocp_raw(uint8_t ch, uint16_t raw);
bool     psu_set_v_slew(uint8_t ch, uint16_t cps);
bool     psu_set_p_soft(uint8_t ch, uint16_t p_raw);
bool     psu_set_output(uint8_t ch, bool on);
void     psu_ack_alarms(uint8_t ch);
void     psu_set_tracking(bool on);
bool     psu_nvm_save_settings(void);
void     psu_nvm_apply_settings(void);

bool     riser_get_obj(uint8_t ch, uint8_t obj, uint8_t *payload, uint32_t max_len, uint32_t *out_len);
bool     riser_get_u16_obj(uint8_t ch, uint8_t obj, uint16_t *out);
bool     riser_set_u16_obj(uint8_t ch, uint8_t obj, uint16_t val);
bool     riser_get_cal(uint8_t ch, uint8_t idx, uint32_t *gain, int32_t *offset);
bool     riser_set_cal(uint8_t ch, uint8_t idx, uint32_t gain, int32_t offset);
bool     riser_get_quad(uint8_t ch, int16_t *k2_vset, int16_t *k2_vact);
bool     riser_set_quad(uint8_t ch, int16_t k2_vset, int16_t k2_vact);
bool     riser_set_fault_inj(uint8_t ch, uint16_t flags, uint16_t temp_raw);
bool     riser_get_peaks(uint8_t ch, uint16_t *v_min_raw, uint16_t *i_peak_raw);
bool     riser_clear_peaks(uint8_t ch);
bool     riser_reset_factory_cal(uint8_t ch);
void     riser_apply_nvm_cal(uint8_t ch);
bool     riser_sync_channel(uint8_t ch);
void     riser_test_drop_link(uint8_t ch, uint32_t duration_ms);
bool     riser_get_telemetry(uint8_t ch, riser_telem_t *out);

#endif
