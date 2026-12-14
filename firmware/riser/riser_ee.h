#ifndef RISER_EE_H_
#define RISER_EE_H_

#include <stdint.h>

/* LPC1315 internal factory EEPROM layout (read-only; never written by OpenRiser) */
#define EE_ID_START        0x01U
#define EE_CAL_START       0x26U
#define EE_SETPOINT_START  0x6EU

typedef struct __attribute__((packed)) {
    char     model_name[14];
    uint16_t hw_rev;
    uint16_t stock_fw_ver;
    uint16_t max_out_power; /* (V_raw * I_raw) >> 16 ceiling */
} riser_ee_id_t;

typedef struct __attribute__((packed)) {
    uint32_t gain;
    int32_t  offset;
} riser_cal_pair_t;

typedef enum {
    CAL_VOLT_SET = 0,
    CAL_CURR_SET,
    CAL_AUX1_SET,
    CAL_AUX2_SET,
    CAL_VOLT_READ,
    CAL_CURR_READ,
    CAL_TEMP_READ,
    CAL_REF_READ,
    CAL_MAX_VAL
} riser_cal_id_t;

typedef struct __attribute__((packed)) {
    riser_cal_pair_t cal[CAL_MAX_VAL];
} riser_ee_cal_t;

typedef struct __attribute__((packed)) {
    uint16_t rsv0;
    uint16_t rsv1;
    uint16_t rsv2;
    uint16_t rsv3;
    uint16_t voltage;
    uint16_t current;
    uint16_t ovp;
    uint16_t ocp;
    uint16_t rsv4;
} riser_ee_sp_t;

#endif /* RISER_EE_H_ */
