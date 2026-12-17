// STM32F072 USB FS device IP backend (RM0091 ch. 30), polled, no interrupts.
//
// Replaces the OTG-based usb_hw.c/usb_hw_ep.c for the F072 target. Implements
// the same usb_hw_* interface; the MCU-independent event dispatch lives in
// usb.c (usb_hw_dispatch).
//
// F072 IP facts that shape this layer:
//  - EPnR has no direction bit: RX and TX sides of one endpoint number are
//    independent (STAT_RX/STAT_TX, DTOG, BDT ADDR_RX/ADDR_TX).
//  - Packet memory is 16-bit wide; BDT and buffers live inside it.
//  - EPnR writes must preserve CTR/DTOG/STAT bits (HAL rule): toggle-only
//    bits (DTOG, STAT) are written 1 to flip and 0 to keep, CTR_x written 0
//    to clear else 1.
//  - SETUP packets complete as CTR_RX with the SETUP bit; OUT data as CTR_RX
//    without it; IN completion as CTR_TX.

#include "stm32f072xx.h"
#include "macros.h"
#include "usb.h"
#include "usb_internal.h"
#include "usb_dfu.h"
#include "log.h"
#include "semihosting.h"

// PMA layout: BDT (8 B/ep) then scratch buffers
#define P_BDT 0x000
#define P_EP0_TX 0x040
#define P_EP0_RX 0x080
#define P_EPX_TX(ep) (0x100 + (ep) * 0x40)
#define P_EPX_RX(ep) (0x140 + (ep) * 0x40)

#define EP_MAX_PKT 64
// raw 2-bit EPnR status values (the HAL header's EP_STAT_* are pre-shifted)
#define ST_DISABLED 0u
#define ST_STALL 1u
#define ST_NAK 2u
#define ST_VALID 3u

const usb_hw_info_t usb_hw_ifs[UsbNumIfs] = {
    {USB_BASE, 1024, 8, false}, // UsbIfFs: the F072 USB IP
    {0, 0, 0, false},           // UsbIfHs: not present
};

// per-endpoint arm state (which kind of packet the RX side expects)
static uint8_t arm_setup[8];
static uint16_t pending_addr;
static bool pending_addr_valid;

static volatile uint16_t *ep_reg(uint32_t ep)
{
    return (volatile uint16_t *)(USB_BASE + 4 * ep);
}

static uint16_t ep_read(uint32_t ep)
{
    return *ep_reg(ep);
}

// Set RX/TX status; rx/tx < 0 means "keep". Toggle-only bits: write 1 to flip.
static void ep_stat_set(uint32_t ep, int rx, int tx)
{
    uint16_t cur = ep_read(ep);
    uint16_t want = cur & EP_STATM_MASK;
    if (rx >= 0)
        want = (want & ~EP_STAT_RX_MASK) | ((uint16_t)rx << 12);
    if (tx >= 0)
        want = (want & ~EP_STAT_TX_MASK) | ((uint16_t)tx << 4);
    uint16_t toggles = (cur ^ want) & EP_STATM_MASK;
    *ep_reg(ep) = (cur & EP_STATIC_MASK) | toggles | EP_CTR_RX | EP_CTR_TX;
}

#define EP_DTOG_RX (1u << 14)
#define EP_DTOG_TX (1u << 6)

// Configure an endpoint register from any current state: type, address,
// both data toggles to DATA0 and the wanted RX/TX status. STAT and DTOG are
// toggle-on-write-1, so every value is written relative to the current one
// (a plain assignment only works from an all-zero register, and repeating
// it toggles the status back - that left EP0 DISABLED after reset).
// CTR_RX/CTR_TX are written 0: stale completions are discarded.
static void ep_config(uint32_t ep, uint16_t type, uint16_t rx, uint16_t tx)
{
    uint16_t cur = ep_read(ep);
    uint16_t v = type | (uint16_t)ep;
    v |= cur & (EP_DTOG_RX | EP_DTOG_TX);       // write 1 to a set toggle: -> 0
    v |= (cur ^ (rx << 12)) & EP_STAT_RX_MASK;  // flip to the wanted status
    v |= (cur ^ (tx << 4)) & EP_STAT_TX_MASK;
    *ep_reg(ep) = v;
}

// Clear one CTR flag. STAT and DTOG bits are written 0 (= unchanged): writing
// the current STAT value back would toggle it to DISABLED. The other CTR flag
// is written 1 (= unchanged).
static void ep_ctr_rx_clear(uint32_t ep)
{
    uint16_t cur = ep_read(ep);
    *ep_reg(ep) = (cur & EP_STATIC_MASK) | EP_CTR_TX; // CTR_RX=0
}

static void ep_ctr_tx_clear(uint32_t ep)
{
    uint16_t cur = ep_read(ep);
    *ep_reg(ep) = (cur & EP_STATIC_MASK) | EP_CTR_RX; // CTR_TX=0
}

static uint32_t ep_scratch_tx(uint32_t ep)
{
    return ep == 0 ? P_EP0_TX : P_EPX_TX(ep);
}
static uint32_t ep_scratch_rx(uint32_t ep)
{
    return ep == 0 ? P_EP0_RX : P_EPX_RX(ep);
}

static void pma_put(uint32_t off, const void *src, uint32_t len)
{
    const uint8_t *s = src;
    uint32_t pairs = len & ~1u;
    for (uint32_t i = 0; i < pairs; i += 2)
        PMA(off + i) = (uint16_t)s[i] | ((uint16_t)s[i + 1] << 8);
    if (len & 1u) // odd tail: halfword at len-2 covers the last two bytes
        PMA(off + pairs) = (uint16_t)s[pairs] | ((uint16_t)s[pairs + 1] << 8);
}

static void pma_get(uint32_t off, void *dst, uint32_t len)
{
    uint8_t *d = dst;
    uint32_t pairs = len & ~1u;
    for (uint32_t i = 0; i < pairs; i += 2) {
        uint16_t w = PMA(off + i);
        d[i] = (uint8_t)(w & 0xff);
        d[i + 1] = (uint8_t)(w >> 8);
    }
    if (len & 1u) {
        uint16_t w = PMA(off + pairs);
        d[pairs] = (uint8_t)(w & 0xff);
    }
}

static void usb_hw_reset_f0(usb_if_t usb_if)
{
    usb_t *usb = &usb_ifs[usb_if];
    for (uint32_t ep = 0; ep < 8; ep++) {
        if (ep == 0)
            ep_config(0, EP_TYPE_CONTROL, ST_VALID, ST_NAK);
        else
            ep_config(ep, EP_TYPE_BULK, ST_DISABLED, ST_DISABLED);
        arm_setup[ep] = 0;
    }
    // the usb_t endpoint arrays are sized by the interface configuration
    for (uint32_t ep = 0; ep < UsbNumOutEndpoints; ep++)
        usb->ep.out[ep].max_size = EP_MAX_PKT;
    for (uint32_t ep = 0; ep < UsbNumInEndpoints; ep++)
        usb->ep.in[ep].max_size = EP_MAX_PKT;
    pending_addr_valid = false;
    USB_DADDR = 1 << 7; // EF, address 0
}

void usb_hw_init(usb_if_t usb_if)
{
    (void)usb_if;
    RCC->APB1ENR |= RCC_APB1ENR_USBEN;
    USB_CNTR = 0; // power up, no force reset
    USB_BTABLE = P_BDT;
    for (uint32_t ep = 0; ep < 8; ep++) {
        BDT_ADDR_TX(ep) = ep_scratch_tx(ep);
        BDT_CNT_TX(ep) = 0;
        BDT_ADDR_RX(ep) = ep_scratch_rx(ep);
        BDT_CNT_RX(ep) = BDT_RX_SIZE_64B;
    }
    usb_hw_reset_f0(usb_if);

}

void usb_hw_connect(usb_if_t usb_if, bool enable)
{
    (void)usb_if;
    USB_BCDR = enable ? USB_BCDR_DPPU : 0;
}

bool usb_hw_is_connected(usb_if_t usb_if)
{
    (void)usb_if;
    return (USB_BCDR & USB_BCDR_DPPU) != 0;
}

void usb_hw_set_address(usb_if_t usb_if, uint16_t addr)
{
    (void)usb_if;
    // F0 IP: switch after the status stage completes (EP0 IN done)
    pending_addr = addr & 0x7f;
    pending_addr_valid = true;
    log_push(LogUSB_SetAddress, addr);
}

void usb_hw_ep_init(usb_if_t usb_if)
{
    (void)usb_if;
    usb_hw_reset_f0(usb_if);
}

void usb_hw_ep_out(usb_if_t usb_if, uint32_t ep, void *data, uint32_t setup, uint32_t pkt, uint32_t len)
{
    (void)pkt;
    usb_t *usb = &usb_ifs[usb_if];
    arm_setup[ep] = setup != 0;
    usb->ep.out[ep].p = data;
    usb->ep.out[ep].offset = 0;
    usb->ep.out[ep].len = len;
    usb->ep.out[ep].pkts = len ? (len + EP_MAX_PKT - 1) / EP_MAX_PKT : 0;
    usb->ep.out[ep].last_len = 0;
    BDT_CNT_RX(ep) = BDT_RX_SIZE_64B;
    ep_stat_set(ep, ST_VALID, -1);
}

bool usb_hw_ep_out_continue(usb_if_t usb_if, uint32_t ep, uint32_t setup, uint32_t pkt)
{
    (void)setup;
    (void)pkt;
    usb_t *usb = &usb_ifs[usb_if];
    if (!arm_setup[ep] && usb->ep.out[ep].pkts == 0)
        return false;
    if (usb->ep.out[ep].pkts)
        usb->ep.out[ep].pkts -= 1;
    BDT_CNT_RX(ep) = BDT_RX_SIZE_64B;
    ep_stat_set(ep, ST_VALID, -1);
    return true;
}

void usb_hw_ep_in(usb_if_t usb_if, uint8_t ep, const void *data, uint32_t len, bool short_data)
{
    usb_t *usb = &usb_ifs[usb_if];
    usb->ep.in[ep].p = (void *)data;
    usb->ep.in[ep].offset = 0;
    usb->ep.in[ep].len = len;
    usb->ep.in[ep].pkts = (len + EP_MAX_PKT - (short_data ? 0 : 1)) / EP_MAX_PKT;
    if (usb->ep.in[ep].pkts == 0)
        usb->ep.in[ep].pkts = 1; // zero-length packet (status stage / ZLP)
    usb_hw_ep_in_continue(usb_if, ep);
}

bool usb_hw_ep_in_continue(usb_if_t usb_if, uint8_t ep)
{
    usb_t *usb = &usb_ifs[usb_if];
    if (usb->ep.in[ep].pkts == 0)
        return false;
    usb->ep.in[ep].pkts -= 1;
    uint32_t remain = usb->ep.in[ep].len - usb->ep.in[ep].offset;
    uint32_t chunk = remain > EP_MAX_PKT ? EP_MAX_PKT : remain;
    if (chunk)
        pma_put(ep_scratch_tx(ep), (const uint8_t *)usb->ep.in[ep].p + usb->ep.in[ep].offset, chunk);
    usb->ep.in[ep].offset += chunk;
    BDT_CNT_TX(ep) = chunk;
    ep_stat_set(ep, -1, ST_VALID);
    return true;
}

void usb_hw_ep_in_stall(usb_if_t usb_if, uint8_t ep)
{
    (void)usb_if;
    ep_stat_set(ep, -1, ST_STALL);
}

// one OUT/SETUP packet completed on EPnR
static void f072_rx_done(usb_if_t usb_if, uint32_t ep)
{
    usb_t *usb = &usb_ifs[usb_if];
    uint16_t epr = ep_read(ep);
    if (ep >= UsbNumOutEndpoints) {
        // not an endpoint this configuration can receive on
        ep_ctr_rx_clear(ep);
        return;
    }
    uint32_t cnt = BDT_CNT_RX(ep) & 0x3ff;
    if (cnt > EP_MAX_PKT)
        cnt = EP_MAX_PKT;

    if (epr & EP_SETUP) {
        // SETUP packet into the armed buffer (8 bytes)
        if (usb->ep.out[ep].p)
            pma_get(ep_scratch_rx(ep), usb->ep.out[ep].p, cnt < 8 ? cnt : 8);
        ep_ctr_rx_clear(ep);
        ep_stat_set(ep, ST_VALID, -1);
        usb_hw_push_event(usb, ep, UsbEvSetup);
        return;
    }

    if (!arm_setup[ep]) {
        uint32_t remain = usb->ep.out[ep].len - usb->ep.out[ep].offset;
        uint32_t n = cnt < remain ? cnt : remain;
        if (n)
            pma_get(ep_scratch_rx(ep), (uint8_t *)usb->ep.out[ep].p + usb->ep.out[ep].offset, n);
        usb->ep.out[ep].offset += n;
        usb->ep.out[ep].last_len = cnt;
        bool more = cnt == EP_MAX_PKT && usb->ep.out[ep].offset < usb->ep.out[ep].len &&
                    usb->ep.out[ep].pkts > 0;
        ep_ctr_rx_clear(ep);
        ep_stat_set(ep, ST_VALID, -1);
        if (more) {
            usb->ep.out[ep].pkts -= 1;
            BDT_CNT_RX(ep) = BDT_RX_SIZE_64B;
        } else {
            usb_hw_push_event(usb, ep, UsbEvOut);
        }
        return;
    }

    // armed for SETUP but got a plain OUT (status ZLP / stray): drop it
    ep_ctr_rx_clear(ep);
    ep_stat_set(ep, ST_VALID, -1);
}

static void f072_poll(usb_if_t usb_if)
{
    usb_t *usb = &usb_ifs[usb_if];

    if (USB_ISTR & USB_ISTR_RESET) {
        USB_ISTR = (uint16_t)~USB_ISTR_RESET; // rc_w0: 0 clears, 1 no effect
        log_push(LogUSB_INT_UsbReset, USB_ISTR);
        usb_hw_reset_f0(usb_if);
#ifdef BOOTLOADER
        usb_dfu_usb_reset();
#endif
    }

    for (uint32_t ep = 0; ep < 8; ep++) {
        uint16_t r = ep_read(ep);
        if (r & EP_CTR_RX)
            f072_rx_done(usb_if, ep);
        r = ep_read(ep);
        if (r & EP_CTR_TX) {
            ep_ctr_tx_clear(ep);
            if (ep >= UsbNumInEndpoints)
                continue;
            if (ep == 0 && pending_addr_valid) {
                // SET_ADDRESS status stage done: switch address now
                USB_DADDR = (1 << 7) | pending_addr;
                pending_addr_valid = false;
            }
            bool more = usb_hw_ep_in_continue(usb_if, (uint8_t)ep);
            if (!more)
                usb_hw_push_event(usb, ep, UsbEvIn);
        }
    }
}

void usb_hw_process(usb_if_t usb_if)
{
    f072_poll(usb_if);
    usb_hw_dispatch(usb_if);
}