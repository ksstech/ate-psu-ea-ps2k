#include "usb_cdc.h"
#include "app_board.h"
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

#define RX_RING_SZ   512
#define RX_RING_MASK (RX_RING_SZ - 1)
#define TX_RING_SZ   1024
#define TX_RING_MASK (TX_RING_SZ - 1)
static uint8_t           s_rx_ring[RX_RING_SZ];
static volatile uint16_t s_rx_head     = 0;
static volatile uint16_t s_rx_tail     = 0;
static volatile bool     s_rx_queued   = false;
static uint8_t           s_tx_ring[TX_RING_SZ];
static uint8_t           s_tx_pkt[64];
static volatile uint16_t s_tx_head     = 0;
static volatile uint16_t s_tx_tail     = 0;
static volatile bool     s_tx_busy     = false;
static volatile uint32_t s_tx_drop_cnt        = 0;
static volatile uint32_t s_usb_reset_cnt      = 0;
static volatile uint32_t s_usb_reset_busy_cnt = 0;
static volatile bool     s_connected          = false;
static volatile bool     s_prev_dtr           = false;
#define TX_LINE_SZ 256U
static uint8_t           s_line_buf[TX_LINE_SZ];
static uint16_t          s_line_len           = 0;
static uint32_t          s_line_ovf_bytes     = 0;
static bool              s_line_ovf           = false;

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

static uint16_t tx_ring_free(void) {
    return (uint16_t)(TX_RING_SZ - 1U - ((s_tx_head - s_tx_tail) & TX_RING_MASK));
}

static void usb_tx_kick_locked(void) {
    if (s_tx_busy || !s_connected) return;
    uint16_t avail = (uint16_t)((s_tx_head - s_tx_tail) & TX_RING_MASK);
    if (avail == 0U) return;
    // Cap at 63 B to avoid 64-byte full-packet ZLP ambiguity
    uint32_t chunk = (avail > 63U) ? 63U : (uint32_t)avail;
    for (uint32_t i = 0; i < chunk; i++) {
        s_tx_pkt[i] = s_tx_ring[s_tx_tail];
        s_tx_tail = (uint16_t)((s_tx_tail + 1U) & TX_RING_MASK);
    }
    s_tx_busy = true;
    USBD_API->hw->WriteEP(s_hUsb, USB_CDC_IN_EP, s_tx_pkt, chunk);
}

static ErrorCode_t bulk_in_hdlr(USBD_HANDLE_T hUsb, void *data, uint32_t event) {
    (void)hUsb; (void)data;
    if (event == USB_EVT_IN) {
        s_tx_busy = false;
        usb_tx_kick_locked();
    }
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

static ErrorCode_t on_usb_reset(USBD_HANDLE_T hUsb) {
    (void)hUsb;
    // N16 + NIT-1: recover armed TX/RX state on USB bus reset and count armed resets
    s_usb_reset_cnt++;
    if (s_tx_busy) s_usb_reset_busy_cnt++;
    s_tx_busy   = false;
    s_tx_head   = s_tx_tail;
    s_rx_queued = false;
    s_prev_dtr  = false;
    s_connected = false;
    return LPC_OK;
}

static ErrorCode_t on_set_line_code(USBD_HANDLE_T hCDC, CDC_LINE_CODING *lc) {
    (void)hCDC; (void)lc;
    s_connected = true;
    return LPC_OK;
}

static ErrorCode_t on_set_ctrl_line(USBD_HANDLE_T hCDC, uint16_t state) {
    (void)hCDC;
    bool dtr = (state & 1U) != 0U;
    if (s_prev_dtr && !dtr) {
        s_tx_head = s_tx_tail; // N5: flush queued TX only on DTR 1->0; never clear armed s_tx_busy
    }
    s_prev_dtr  = dtr;
    s_connected = dtr;
    if (dtr) usb_tx_kick_locked();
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
    usb_param.usb_reg_base    = LPC_USB_BASE + 0x200;
    usb_param.max_num_ep      = 3;
    usb_param.mem_base        = USB_STACK_MEM_BASE;
    usb_param.mem_size        = USB_STACK_MEM_SIZE;
    usb_param.USB_Reset_Event = on_usb_reset;

    desc.device_desc      = (uint8_t *)USB_DeviceDescriptor;
    desc.string_desc      = (uint8_t *)USB_StringDescriptor;
    desc.high_speed_desc  = (uint8_t *)USB_FsConfigDescriptor;
    desc.full_speed_desc  = (uint8_t *)USB_FsConfigDescriptor;
    desc.device_qualifier = 0;

    if (USBD_API->hw->Init(&s_hUsb, &desc, &usb_param) != LPC_OK) return;

    // Clean USB bus detach/re-attach so host switches cleanly from UPDATER1
    USBD_API->hw->Connect(s_hUsb, 0);
    delay_ms(200);

    memset(&cdc_param, 0, sizeof(cdc_param));
    cdc_param.mem_base         = usb_param.mem_base;
    cdc_param.mem_size         = usb_param.mem_size;
    cdc_param.cif_intf_desc    = (uint8_t *)find_IntfDesc(desc.full_speed_desc, CDC_COMMUNICATION_INTERFACE_CLASS);
    cdc_param.dif_intf_desc    = (uint8_t *)find_IntfDesc(desc.full_speed_desc, CDC_DATA_INTERFACE_CLASS);
    cdc_param.SetLineCode      = on_set_line_code;
    cdc_param.SetCtrlLineState = on_set_ctrl_line;

    if (USBD_API->cdc->init(s_hUsb, &cdc_param, &s_hCdc) != LPC_OK) return;
    if (cdc_param.mem_size < 64U) return; // A1: verify remaining USB stack memory for 64 B RX buffer

    s_ep_rx_buf = (uint8_t *)cdc_param.mem_base;
    USBD_API->core->RegisterEpHandler(s_hUsb, ((USB_CDC_IN_EP & 0x0F) << 1) + 1, bulk_in_hdlr, 0);
    USBD_API->core->RegisterEpHandler(s_hUsb, (USB_CDC_OUT_EP & 0x0F) << 1, bulk_out_hdlr, 0);

    NVIC_SetPriority(USB_IRQn, 2);
    NVIC_EnableIRQ(USB_IRQn);
    USBD_API->hw->Connect(s_hUsb, 1);
}

void usb_cdc_disconnect(void) {
    if (s_hUsb) USBD_API->hw->Connect(s_hUsb, 0);
    NVIC_DisableIRQ(USB_IRQn);
}

bool usb_cdc_connected(void) { return s_connected; }

uint32_t usb_cdc_tx_drops(void)       { return s_tx_drop_cnt; }
uint32_t usb_cdc_reset_cnt(void)      { return s_usb_reset_cnt; }
uint32_t usb_cdc_reset_busy_cnt(void) { return s_usb_reset_busy_cnt; }

// NIT-3: discard and count any staged fragment lacking '\n' at end of SCPI line
void usb_cdc_discard_partial(void) {
    uint32_t n = (uint32_t)s_line_len + s_line_ovf_bytes;
    if (n > 0U) {
        s_tx_drop_cnt += n;
        s_line_len       = 0;
        s_line_ovf_bytes = 0;
        s_line_ovf       = false;
    }
}

int usb_cdc_getc(void) {
    if (s_rx_head == s_rx_tail) return -1;
    uint8_t c = s_rx_ring[s_rx_tail];
    s_rx_tail = (s_rx_tail + 1) & RX_RING_MASK;
    return c;
}

// Commit staged response line atomically into TX ring (N4 + NIT-2: whole line or exact byte drop)
static bool usb_cdc_commit_line(void) {
    if (s_line_ovf) {
        s_tx_drop_cnt   += (uint32_t)s_line_len + s_line_ovf_bytes;
        s_line_len       = 0;
        s_line_ovf_bytes = 0;
        s_line_ovf       = false;
        return false;
    }
    if (s_line_len == 0U) return true;
    bool ok = true;
    NVIC_DisableIRQ(USB_IRQn);
    if (!s_connected || (uint32_t)s_line_len > (uint32_t)tx_ring_free()) {
        s_tx_drop_cnt += s_line_len;
        ok = false;
    } else {
        for (uint16_t i = 0; i < s_line_len; i++) {
            s_tx_ring[s_tx_head] = s_line_buf[i];
            s_tx_head = (uint16_t)((s_tx_head + 1U) & TX_RING_MASK);
        }
    }
    usb_tx_kick_locked();
    NVIC_EnableIRQ(USB_IRQn);
    s_line_len = 0;
    return ok;
}

// Non-blocking line-atomic TX enqueue (H3 + A1 + N4): stages until '\n', commits whole line or drops
bool usb_cdc_write(const uint8_t *buf, uint32_t len) {
    if (len == 0U) return false;
    if (!s_connected) {
        s_line_len       = 0;
        s_line_ovf_bytes = 0;
        s_line_ovf       = false;
        return false;
    }
    bool ok = true;
    for (uint32_t i = 0; i < len; i++) {
        uint8_t b = buf[i];
        if (!s_line_ovf && s_line_len < TX_LINE_SZ) {
            s_line_buf[s_line_len++] = b;
        } else {
            s_line_ovf = true;
            s_line_ovf_bytes++;
        }
        if (b == '\n') {
            if (!usb_cdc_commit_line()) ok = false;
        }
    }
    return ok;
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

// Returns >0 on complete line, -1 if incomplete, -2 on overflow (discarded, never truncated)
int usb_cdc_poll_line(char *out, uint32_t max_len) {
    static uint32_t pos = 0;
    static bool     ovf = false;
    int c;
    while ((c = usb_cdc_getc()) >= 0) {
        if (c == '\r' || c == '\n') {
            if (ovf) {
                ovf = false;
                pos = 0;
                return -2;
            }
            if (pos > 0) {
                out[pos] = '\0';
                int len = (int)pos;
                pos = 0;
                return len;
            }
        } else if (!ovf) {
            if (pos + 1 < max_len) {
                out[pos++] = (char)c;
            } else {
                ovf = true;
            }
        }
    }
    return -1;
}
