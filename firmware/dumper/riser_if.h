#ifndef RISER_IF_H_
#define RISER_IF_H_

#include <stdint.h>
#include <stdbool.h>

void riser_init(void);
void riser_hold_all(void);
void riser_norm_dump(uint8_t ch);
void riser_isp_enter(uint8_t ch);
void riser_isp_read(uint8_t ch, uint32_t addr, uint32_t len);

uint16_t crc16_ccitt(const uint8_t *buf, uint32_t len);
void     emit_hex_line(uint32_t addr, const uint8_t *buf, uint32_t len);

#endif
