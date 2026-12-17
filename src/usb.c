#include "usb.h"
#include "usb_internal.h"
#include "semihosting.h"
#ifndef STM32F072xx
#include "stm32f7xx.h"
#include "usb_hw.h"
#endif
#if USB_INTERFACE_CMSIS_DAP
#include "usb_cmsis_dap.h"
#endif

usb_t usb_ifs[UsbNumIfs];

void usb_init(usb_if_t usb_if)
{
    usb_hw_init(usb_if);
}

void usb_connect(usb_if_t usb_if, bool enable)
{
    usb_hw_connect(usb_if, enable);
}

void usb_process(usb_if_t usb_if)
{
    usb_hw_process(usb_if);
}

void usb_hw_push_event(usb_t *usb, uint8_t ep, usb_ev_id_t ev)
{
    uint8_t wptr = usb->ev.wptr;
    uint8_t wptr_next = (usb->ev.wptr + 1) % USB_MAX_NUM_EV;
    usb->ev.data[wptr_next].ev = UsbEvNone;
    usb->ev.data[wptr] = (usb_ev_t){.ep = ep, .ev = ev};
    usb->ev.wptr = wptr_next;
}

// MCU-independent event dispatch, shared by the OTG and F072 backends.
void usb_hw_dispatch(usb_if_t usb_if)
{
    usb_t *usb = &usb_ifs[usb_if];
    uint8_t rptr = usb->ev.rptr;
    usb_ev_t ev = usb->ev.data[rptr];
    if (ev.ev == UsbEvNone)
        return;
    usb->ev.rptr = (rptr + 1) % USB_MAX_NUM_EV;

    switch ((usb_ev_id_t)ev.ev) {
    case UsbEvSetup:
        if (ev.ep != 0)
            PANIC("SETUP received on unexpected endpoint");
#ifndef STM32F072xx
        if (usb_hw_ifs[usb_if].use_dma) {
            // There is possibility that multiple SETUP data may have been received
            // Only the last is valid, so ignore all earlier data
            const usb_hw_info_t *hw = &usb_hw_ifs[usb_if];
            USB_OTG_OUTEndpointTypeDef *hw_ep_out = HW_EP_OUT(hw->base, 0);
            uint32_t setup_cnt = 3 -
                ((hw_ep_out->DOEPTSIZ & USB_OTG_DOEPTSIZ_STUPCNT_Msk) >> USB_OTG_DOEPTSIZ_STUPCNT_Pos);
            if (setup_cnt > 1)
                usb->ep0.setup[0] = usb->ep0.setup[setup_cnt - 1];
        }
#endif
        usb_ep0_setup(usb_if, false);
        break;
    case UsbEvOut:
        switch (ev.ep) {
        case UsbEpOut0Ctrl:
            usb_ep0_out(usb_if);
            break;
#if USB_INTERFACE_CMSIS_DAP
        case UsbEpOutCmsisDap:
            usb_cmsis_dap_ep_out(usb_if);
            break;
#endif
        default:
            TODO();
            break;
        }
        break;
    case UsbEvIn:
        switch (ev.ep) {
        case UsbEpIn0Ctrl:
            break;
#if USB_INTERFACE_CMSIS_DAP
        case UsbEpInCmsisDap:
            usb_cmsis_dap_ep_in(usb_if);
            break;
#endif
        default:
            TODO();
            break;
        }
        break;

    default:
        TODO();
    }
}
