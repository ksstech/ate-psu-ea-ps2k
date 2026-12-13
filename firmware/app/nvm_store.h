#ifndef APP_NVM_STORE_H_
#define APP_NVM_STORE_H_

#include <stdbool.h>
#include <stdint.h>

// User calibration overlay (used in Stage 3.4; reserved here for stable NVM layout)
typedef struct {
    uint32_t gain;
    int32_t  offset;
} nvm_cal_pair_t;

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint16_t version;
    uint16_t flags;
    uint16_t v_set_raw[2];
    uint16_t i_set_raw[2];
    uint16_t ovp_raw[2];
    uint16_t ocp_raw[2];
    uint8_t  tracking;
    uint8_t  cal_mask[2];     // bit 0..3: Vset, Iset, Vact, Iact user cal active
    uint8_t  rsv0;
    nvm_cal_pair_t cal[2][4]; // 64 bytes (2 ch x 4 pairs)
    int16_t  cal_k2[2][2];    // 8 bytes: [ch][0]=vset_k2, [ch][1]=vact_k2 (0 in legacy slots)
    uint16_t v_slew_cps[2];   // 4 bytes: slew counts/s per ch (0 in legacy slots = instant)
    uint16_t p_soft_raw[2];   // 4 bytes: soft power cap raw per ch (0 in legacy slots = off)
    uint8_t  pad[256 - 112 - 4];
    uint32_t crc32;
} nvm_record_t;

_Static_assert(sizeof(nvm_record_t) == 256, "nvm_record_t must be 256 B (1 IAP page)");

typedef struct {
    uint8_t        cal_mask[2];
    nvm_cal_pair_t cal[2][4];
    int16_t        cal_k2[2][2];
} nvm_cal_work_t;

extern nvm_record_t   g_nvm;      // Committed NVM record (only CAL:SAVE / CAL:DEF updates cal fields)
extern nvm_cal_work_t g_cal_work; // Working RAM calibration (mutated by CAL:COEF / CAL:QUAD)
extern uint32_t       g_nvm_slot;

void nvm_init(void);
void nvm_commit_cal(void);
void nvm_commit_cal_ch(uint8_t ch);
bool nvm_save(void);
void nvm_load_defaults(nvm_record_t *rec);

#endif
