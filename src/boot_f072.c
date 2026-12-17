// STM32F072CB USB DFU bootloader entry (dprobe).
//
// Boot decision: the application sets __dfu_magic (0x20003FF0) before a
// software reset to request DFU mode; anything else boots the application at
// 0x08001000 (vectors + VTOR there) when it looks valid. In DFU mode the
// device enumerates as a control-only DFU interface and resets into the new
// image once a download has manifested.
//
// Clocks: HSI48 @ 48 MHz (no crystal on this board), CRS auto-trim from the
// USB SOF stream keeps it in tolerance for full-speed USB.

#include "mcu.h"
#include "macros.h"
#include "systick.h"
#include "semihosting.h"
#include "flash.h"
#include "usb.h"
#include "usb_dfu.h"

extern char __dfu_magic; // linker symbol at 0x20003FF0

#define DFU_MAGIC 0x44465513u
#define APP_BASE  0x08002000u

static void rcc_init()
{
    // 48 MHz needs one flash wait state; set before raising the clock
    FLASH->ACR = (FLASH->ACR & ~FLASH_ACR_LATENCY_MASK) | 1u;

    RCC->CR2 |= RCC_CR2_HSI48ON;
    while (!(RCC->CR2 & RCC_CR2_HSI48RDY))
        ;
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW_MASK) | 0x3u; // SW = HSI48
    while ((RCC->CFGR & RCC_CFGR_SWS_MASK) != RCC_CFGR_SWS_HSI48)
        ;
    // trim HSI48 from the USB SOF stream once connected (CRS is an APB1
    // peripheral: without its clock enable the CR write is ignored)
    RCC->APB1ENR |= RCC_APB1ENR_CRSEN;
    CRS->CR = CRS_CR_AUTOTRIMEN | CRS_CR_CEN;
}

static bool app_valid(void)
{
    uint32_t sp = *(volatile uint32_t *)APP_BASE;
    uint32_t rv = *(volatile uint32_t *)(APP_BASE + 4u) & ~1u;
    return (sp & 0xFF000000u) == 0x20000000u && rv >= APP_BASE && rv < FLASH_APP_END;
}

__attribute__((noreturn)) static void jump_to_app(void)
{
    uint32_t sp = *(volatile uint32_t *)APP_BASE;
    // Thumb bit must be SET on the branch target: on ARMv6-M (M0/M0+) a
    // branch to an even address switches to ARM state -> INVSTATE fault,
    // which escalates straight to HardFault (no UsageFault on M0).
    uint32_t rv = *(volatile uint32_t *)(APP_BASE + 4u) | 1u;

    SysTick->CTRL = 0; // stop the tick; no interrupts are enabled anyway
    SCB->VTOR = APP_BASE;
    __asm volatile ("msr msp, %0" :: "r"(sp));
    ((void (*)(void))rv)();
    __builtin_unreachable();
}

// Called by the DFU state machine (usb_dfu.c) after a manifest / detach:
// run the freshly written application.
void bootloader_run_fw(void)
{
    if (app_valid())
        jump_to_app();
    while (true)
        ;
}

void main(void)
{
    rcc_init();
    panic_init();
    systick_init();

    volatile uint32_t *magic = (volatile uint32_t *)&__dfu_magic;
    bool enter_dfu = (*magic == DFU_MAGIC);
    *magic = 0;

    if (!enter_dfu && app_valid())
        jump_to_app();

    flash_init();
    usb_init(UsbIfFs);
    usb_connect(UsbIfFs, true);

    bool resetting = false;
    uint32_t reset_at = 0;
    for (;;) {
        usb_process(UsbIfFs);
        if (usb_dfu_completed && !resetting) {
            // whole image written and manifested. The GETSTATUS reply that
            // set the flag is only queued in packet memory: keep servicing
            // USB briefly so the host receives it (and the status stage
            // completes), then reset into the new image. Resetting at once
            // made dfu-util report "unable to read DFU status after
            // completion".
            resetting = true;
            reset_at = systick_ms() + 50;
        }
        if (resetting && (int32_t)(systick_ms() - reset_at) >= 0) {
            SCB->AIRCR = SCB_AIRCR_VECTKEY | SCB_AIRCR_SYSRESETREQ;
            while (true)
                ;
        }
    }
}