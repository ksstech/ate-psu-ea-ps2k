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

typedef struct {
    char     model[17];
    char     serial[17];
    char     article[17];
    uint32_t nom_mv;  // e.g. 42000 mV
    uint32_t nom_ma;  // e.g. 6000 mA
    uint32_t nom_mw;  // e.g. 100000 mW
} psu_identity_t;

typedef struct {
    bool     comm_ok;
    uint16_t riser_fw;
    uint16_t riser_hw;
    uint16_t pmax_raw;

    bool     out_req;
    bool     ack_req;
    uint16_t v_set_raw;
    uint16_t i_set_raw;
    uint16_t ovp_raw;
    uint16_t ocp_raw;
    bool     ovp_dirty;
    bool     ocp_dirty;

    uint8_t  status;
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
void     riser_link_shutdown_all(void);

uint32_t psu_raw_to_mv(uint16_t raw);
uint32_t psu_raw_to_ma(uint16_t raw);
uint16_t psu_mv_to_raw(uint32_t mv, uint16_t max_raw);
uint16_t psu_ma_to_raw(uint32_t ma, uint16_t max_raw);

void     psu_set_v_raw(uint8_t ch, uint16_t raw);
void     psu_set_i_raw(uint8_t ch, uint16_t raw);
void     psu_set_ovp_raw(uint8_t ch, uint16_t raw);
void     psu_set_ocp_raw(uint8_t ch, uint16_t raw);
void     psu_set_output(uint8_t ch, bool on);
void     psu_ack_alarms(uint8_t ch);
void     psu_set_tracking(bool on);

#endif
