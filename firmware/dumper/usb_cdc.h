#ifndef USB_CDC_H_
#define USB_CDC_H_

#include <stdint.h>
#include <stdbool.h>

void usb_cdc_init(void);
bool usb_cdc_connected(void);
int  usb_cdc_getc(void);
bool usb_cdc_write(const uint8_t *buf, uint32_t len);
void usb_cdc_puts(const char *s);
void usb_cdc_put_hex8(uint8_t v);
void usb_cdc_put_hex16(uint16_t v);
void usb_cdc_put_hex32(uint32_t v);
void usb_cdc_put_u32(uint32_t v);
int      usb_cdc_poll_line(char *out, uint32_t max_len); // >0: line len, -1: none, -2: overflow
uint32_t usb_cdc_tx_drops(void);
uint32_t usb_cdc_reset_cnt(void);
uint32_t usb_cdc_reset_busy_cnt(void);
void     usb_cdc_discard_partial(void);

#endif
