#ifndef APP_USBD_CFG_H_
#define APP_USBD_CFG_H_

#include "lpc_types.h"
#include "error.h"

/* LPC1752 NXP USBD library fixed build parameters (must precede usbd_rom_api.h) */
#define USB_MAX_IF_NUM          8
#define USB_MAX_EP_NUM          16
#define USB_MAX_PACKET0         64
#define USB_FS_MAX_BULK_PACKET  64
#define USB_HS_MAX_BULK_PACKET  USB_FS_MAX_BULK_PACKET
#define USB_DFU_XFER_SIZE       2048

#include "usbd_rom_api.h"

/* CDC-ACM interface and endpoint assignments */
#define USB_CDC_CIF_NUM         0
#define USB_CDC_DIF_NUM         1
#define USB_CDC_IN_EP           0x81
#define USB_CDC_OUT_EP          0x01
#define USB_CDC_INT_EP          0x82

/* Dedicated 2 KB USBD stack buffer above main RAM (_vStackTop = 0x10003000) */
#define USB_STACK_MEM_BASE      0x10003000
#define USB_STACK_MEM_SIZE      0x0800

extern const uint8_t USB_DeviceDescriptor[];
extern uint8_t       USB_FsConfigDescriptor[];
extern const uint8_t USB_StringDescriptor[];
extern const uint8_t USB_DeviceQualifier[];

extern USB_INTERFACE_DESCRIPTOR *find_IntfDesc(const uint8_t *pDesc, uint32_t intfClass);

#endif /* APP_USBD_CFG_H_ */
