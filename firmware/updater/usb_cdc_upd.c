#include "usb_cdc.h"
#include "board_pins.h"
#include "app_usbd_cfg.h"
#include <string.h>

extern const USBD_HW_API_T   hw_api;
extern const USBD_CORE_API_T core_api;
extern const USBD_CDC_API_T  cdc_api;

static const USBD_API_T g_usbApi = {
    &hw_api,
    &core_api,
    0, 0, 0,
    &cdc_api,
    0,
    0x02221101,
};
const USBD_API_T *g_pUsbApi = &g_usbApi;

static USBD_HANDLE_T s_hUsb;
static USBD_HANDLE_T s_hCdc;
static uint8_t      *s_ep_rx_buf;

// 1024-byte RX ring handles 256-byte hex FLASH:WRITE lines (~540 B) without overrun
#define RX_RING_SZ   1024
#define RX_RING_MASK (RX_RING_SZ - 1)
static uint8_t           s_rx_ring[RX_RING_SZ];
static volatile uint16_t s_rx_head   = 0;
static volatile uint16_t s_rx_tail   = 0;
static volatile bool     s_rx_queued = false;
static volatile bool     s_tx_busy   = false;
static volatile bool     s_connected = false;

void USB_IRQHandler(void) {
    USBD_API->hw->ISR(s_hUsb);
}

USB_INTERFACE_DESCRIPTOR *find_IntfDesc(const uint8_t *pDesc, uint32_t intfClass) {
    USB_COMMON_DESCRIPTOR *pD = (USB_COMMON_DESCRIPTOR *)pDesc;
    while (pD->bLength) {
        if (pD->bDescriptorType == USB_INTERFACE_DESCRIPTOR_TYPE) {
            USB_INTERFACE_DESCRIPTOR *pI = (USB_INTERFACE_DESCRIPTOR *)pD;
            if (pI->bInterfaceClass == intfClass) return pI;
        }
        pD = (USB_COMMON_DESCRIPTOR *)((uint8_t *)pD + pD->bLength);
    }
    return 0;
}

static uint16_t rx_ring_free(void) {
    return (uint16_t)(RX_RING_SZ - 1 - ((s_rx_head - s_rx_tail) & RX_RING_MASK));
}

static ErrorCode_t bulk_in_hdlr(USBD_HANDLE_T hUsb, void *data, uint32_t event) {
    (void)hUsb; (void)data;
    if (event == USB_EVT_IN) s_tx_busy = false;
    return LPC_OK;
}

static ErrorCode_t bulk_out_hdlr(USBD_HANDLE_T hUsb, void *data, uint32_t event) {
    (void)data;
    if (event == USB_EVT_OUT) {
        uint32_t cnt = USBD_API->hw->ReadEP(hUsb, USB_CDC_OUT_EP, s_ep_rx_buf);
        s_rx_queued = false;
        for (uint32_t i = 0; i < cnt; i++) {
            uint16_t next = (s_rx_head + 1) & RX_RING_MASK;
            if (next != s_rx_tail) {
                s_rx_ring[s_rx_head] = s_ep_rx_buf[i];
                s_rx_head = next;
            }
        }
        s_connected = true;
    } else if (event == USB_EVT_OUT_NAK) {
        if (!s_rx_queued && rx_ring_free() >= 64) {
            USBD_API->hw->ReadReqEP(hUsb, USB_CDC_OUT_EP, s_ep_rx_buf, 64);
            s_rx_queued = true;
        }
    }
    return LPC_OK;
}

static ErrorCode_t on_set_line_code(USBD_HANDLE_T hCDC, CDC_LINE_CODING *lc) {
    (void)hCDC; (void)lc;
    s_connected = true;
    s_tx_busy = false;
    return LPC_OK;
}

static ErrorCode_t on_set_ctrl_line(USBD_HANDLE_T hCDC, uint16_t state) {
    (void)hCDC;
    s_connected = (state & 1) != 0;
    if (s_connected) s_tx_busy = false;
    return LPC_OK;
}

void usb_cdc_init(void) {
    USBD_API_INIT_PARAM_T usb_param;
    USBD_CDC_INIT_PARAM_T cdc_param;
    USB_CORE_DESCS_T desc;

    Chip_USB_Init();
    LPC_USB->USBClkCtrl = 0x12;
    while ((LPC_USB->USBClkSt & 0x12) != 0x12) {}

    memset(&usb_param, 0, sizeof(usb_param));
    usb_param.usb_reg_base = LPC_USB_BASE + 0x200;
    usb_param.max_num_ep   = 3;
    usb_param.mem_base     = USB_STACK_MEM_BASE;
    usb_param.mem_size     = USB_STACK_MEM_SIZE;

    desc.device_desc      = (uint8_t *)USB_DeviceDescriptor;
    desc.string_desc      = (uint8_t *)USB_StringDescriptor;
    desc.high_speed_desc  = (uint8_t *)USB_FsConfigDescriptor;
    desc.full_speed_desc  = (uint8_t *)USB_FsConfigDescriptor;
    desc.device_qualifier = 0;

    if (USBD_API->hw->Init(&s_hUsb, &desc, &usb_param) != LPC_OK) return;

    // Force clean USB detach before re-enumerating with Updater serial
    USBD_API->hw->Connect(s_hUsb, 0);
    delay_ms(300);

    memset(&cdc_param, 0, sizeof(cdc_param));
    cdc_param.mem_base         = usb_param.mem_base;
    cdc_param.mem_size         = usb_param.mem_size;
    cdc_param.cif_intf_desc    = (uint8_t *)find_IntfDesc(desc.full_speed_desc, CDC_COMMUNICATION_INTERFACE_CLASS);
    cdc_param.dif_intf_desc    = (uint8_t *)find_IntfDesc(desc.full_speed_desc, CDC_DATA_INTERFACE_CLASS);
    cdc_param.SetLineCode      = on_set_line_code;
    cdc_param.SetCtrlLineState = on_set_ctrl_line;

    if (USBD_API->cdc->init(s_hUsb, &cdc_param, &s_hCdc) != LPC_OK) return;

    s_ep_rx_buf = (uint8_t *)cdc_param.mem_base;
    USBD_API->core->RegisterEpHandler(s_hUsb, ((USB_CDC_IN_EP & 0x0F) << 1) + 1, bulk_in_hdlr, 0);
    USBD_API->core->RegisterEpHandler(s_hUsb, (USB_CDC_OUT_EP & 0x0F) << 1, bulk_out_hdlr, 0);

    NVIC_SetPriority(USB_IRQn, 2);
    NVIC_EnableIRQ(USB_IRQn);
    USBD_API->hw->Connect(s_hUsb, 1);
}

void usb_cdc_disconnect(void) {
    if (s_hUsb) {
        USBD_API->hw->Connect(s_hUsb, 0);
    }
    NVIC_DisableIRQ(USB_IRQn);
}

bool usb_cdc_connected(void) { return s_connected; }

int usb_cdc_getc(void) {
    if (s_rx_head == s_rx_tail) return -1;
    uint8_t c = s_rx_ring[s_rx_tail];
    s_rx_tail = (s_rx_tail + 1) & RX_RING_MASK;
    return c;
}

static bool usb_send_chunk(const uint8_t *buf, uint32_t len) {
    uint32_t t0 = millis();
    while (s_tx_busy) {
        if ((uint32_t)(millis() - t0) > 500) {
            s_tx_busy = false;
            return false;
        }
    }
    s_tx_busy = true;
    NVIC_DisableIRQ(USB_IRQn);
    USBD_API->hw->WriteEP(s_hUsb, USB_CDC_IN_EP, (uint8_t *)buf, len);
    NVIC_EnableIRQ(USB_IRQn);
    return true;
}

bool usb_cdc_write(const uint8_t *buf, uint32_t len) {
    if (!s_connected) return false;
    while (len > 0) {
        uint32_t chunk = (len > 64) ? 64 : (len == 64 ? 63 : len);
        if (!usb_send_chunk(buf, chunk)) return false;
        buf += chunk;
        len -= chunk;
    }
    return true;
}

void usb_cdc_puts(const char *s) {
    usb_cdc_write((const uint8_t *)s, (uint32_t)strlen(s));
}

static const char HEX[] = "0123456789ABCDEF";

void usb_cdc_put_hex8(uint8_t v) {
    uint8_t b[2] = { (uint8_t)HEX[v >> 4], (uint8_t)HEX[v & 0xF] };
    usb_cdc_write(b, 2);
}

void usb_cdc_put_hex16(uint16_t v) {
    usb_cdc_put_hex8((uint8_t)(v >> 8));
    usb_cdc_put_hex8((uint8_t)(v & 0xFF));
}

void usb_cdc_put_hex32(uint32_t v) {
    usb_cdc_put_hex16((uint16_t)(v >> 16));
    usb_cdc_put_hex16((uint16_t)(v & 0xFFFF));
}

void usb_cdc_put_u32(uint32_t v) {
    char tmp[12];
    int i = 0;
    if (v == 0) {
        tmp[i++] = '0';
    } else {
        char rev[12];
        int r = 0;
        while (v) { rev[r++] = (char)('0' + (v % 10)); v /= 10; }
        while (r--) tmp[i++] = rev[r];
    }
    usb_cdc_write((const uint8_t *)tmp, (uint32_t)i);
}

int usb_cdc_poll_line(char *out, uint32_t max_len) {
    static uint32_t pos = 0;
    int c;
    while ((c = usb_cdc_getc()) >= 0) {
        if (c == '\r' || c == '\n') {
            if (pos > 0) {
                out[pos] = '\0';
                int len = (int)pos;
                pos = 0;
                return len;
            }
        } else if (pos + 1 < max_len) {
            out[pos++] = (char)c;
        }
    }
    return -1;
}
