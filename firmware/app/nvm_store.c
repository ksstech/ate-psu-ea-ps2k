#include "nvm_store.h"
#include "app_board.h"
#include "riser_link.h"
#include <string.h>

// Sector 15 (0xF000..0xFFFF, 4 KB) = 16 wear-leveled 256-byte IAP slots
#define NVM_SECTOR     15U
#define NVM_BASE       0x0000F000UL
#define NVM_SLOTS      16U
#define NVM_MAGIC      0x5053324BUL // "PS2K"
#define NVM_VERSION    1U

typedef void (*iap_fn_t)(uint32_t cmd[5], uint32_t res[5]);
#define IAP_ROM ((iap_fn_t)0x1FFF1FF1UL)

nvm_record_t   g_nvm __attribute__((aligned(4)));
nvm_cal_work_t g_cal_work;
uint32_t       g_nvm_slot = NVM_SLOTS; // NVM_SLOTS means no valid slot yet

static uint32_t crc32_buf(const uint8_t *p, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return ~crc;
}

static bool slot_is_blank(uint32_t slot) {
    const volatile uint32_t *p = (const volatile uint32_t *)(uintptr_t)(NVM_BASE + slot * 256U);
    for (uint32_t i = 0; i < 64U; i++) {
        if (p[i] != 0xFFFFFFFFUL) return false;
    }
    return true;
}

static bool slot_valid(uint32_t slot, nvm_record_t *out) {
    nvm_record_t tmp;
    const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)(NVM_BASE + slot * 256U);
    uint8_t *dst = (uint8_t *)&tmp;
    for (uint32_t i = 0; i < 256U; i++) dst[i] = src[i];
    if (tmp.magic != NVM_MAGIC || tmp.version != NVM_VERSION) return false;
    if (crc32_buf((const uint8_t *)&tmp, 252U) != tmp.crc32) return false;
    if (out) *out = tmp;
    return true;
}

void nvm_load_defaults(nvm_record_t *rec) {
    memset(rec, 0, sizeof(*rec));
    rec->magic   = NVM_MAGIC;
    rec->version = NVM_VERSION;
    for (int ch = 0; ch < 2; ch++) {
        rec->v_set_raw[ch] = 0;
        rec->i_set_raw[ch] = 2560; // 10% Inom default
        rec->ovp_raw[ch]   = PSU_RAW_MAX_PROT;
        rec->ocp_raw[ch]   = PSU_RAW_MAX_PROT;
    }
}

void nvm_init(void) {
    nvm_load_defaults(&g_nvm);
    g_nvm_slot = NVM_SLOTS;
    uint32_t best_seq = 0;
    for (uint32_t s = 0; s < NVM_SLOTS; s++) {
        nvm_record_t cand;
        if (slot_valid(s, &cand) && cand.seq >= best_seq) {
            best_seq   = cand.seq;
            g_nvm      = cand;
            g_nvm_slot = s;
        }
    }
    // Seed working RAM calibration from committed NVM record (M4)
    memcpy(g_cal_work.cal_mask, g_nvm.cal_mask, sizeof(g_cal_work.cal_mask));
    memcpy(g_cal_work.cal,      g_nvm.cal,      sizeof(g_cal_work.cal));
    memcpy(g_cal_work.cal_k2,   g_nvm.cal_k2,   sizeof(g_cal_work.cal_k2));
}

void nvm_commit_cal_ch(uint8_t ch) {
    if (ch > 1U) return;
    g_nvm.cal_mask[ch] = g_cal_work.cal_mask[ch];
    memcpy(g_nvm.cal[ch],    g_cal_work.cal[ch],    sizeof(g_nvm.cal[ch]));
    memcpy(g_nvm.cal_k2[ch], g_cal_work.cal_k2[ch], sizeof(g_nvm.cal_k2[ch]));
}

void nvm_commit_cal(void) {
    nvm_commit_cal_ch(0);
    nvm_commit_cal_ch(1);
}

static uint32_t iap_locked(uint32_t cmd[5], uint32_t res[5]) {
    wdt_feed();
    __disable_irq();
    IAP_ROM(cmd, res);
    __enable_irq();
    wdt_feed();
    return res[0];
}

bool nvm_save(void) {
    uint32_t cclk_khz = SystemCoreClock / 1000U;
    uint32_t next_slot = NVM_SLOTS;
    for (uint32_t s = 0; s < NVM_SLOTS; s++) {
        if (slot_is_blank(s)) {
            next_slot = s;
            break;
        }
    }

    uint32_t cmd[5] = {0}, res[5] = {0};
    if (next_slot == NVM_SLOTS) {
        // All 16 slots used: erase strictly Sector 15 and wrap to slot 0
        cmd[0] = 50; cmd[1] = NVM_SECTOR; cmd[2] = NVM_SECTOR; cmd[3] = 0; cmd[4] = 0;
        if (iap_locked(cmd, res) != 0) return false;
        cmd[0] = 52; cmd[1] = NVM_SECTOR; cmd[2] = NVM_SECTOR; cmd[3] = cclk_khz; cmd[4] = 0;
        if (iap_locked(cmd, res) != 0) return false;
        next_slot = 0;
    }

    g_nvm.magic   = NVM_MAGIC;
    g_nvm.version = NVM_VERSION;
    g_nvm.seq     = g_nvm.seq + 1U;
    g_nvm.crc32   = crc32_buf((const uint8_t *)&g_nvm, 252U);

    uint32_t dst_addr = NVM_BASE + next_slot * 256U;
    cmd[0] = 50; cmd[1] = NVM_SECTOR; cmd[2] = NVM_SECTOR; cmd[3] = 0; cmd[4] = 0;
    if (iap_locked(cmd, res) != 0) return false;

    cmd[0] = 51;
    cmd[1] = dst_addr;
    cmd[2] = (uint32_t)(uintptr_t)&g_nvm;
    cmd[3] = 256U;
    cmd[4] = cclk_khz;
    if (iap_locked(cmd, res) != 0) return false;

    if (!slot_valid(next_slot, NULL)) return false;
    g_nvm_slot = next_slot;
    return true;
}
