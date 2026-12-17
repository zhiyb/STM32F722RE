// STM32F072CB USB DFU bootloader entry (dprobe).
//
// Boot decision: DFU mode when the application set __dfu_magic (0x20003FF0)
// before a software reset, when touch pad TP5 (PB1) is held at reset, or when
// there is no valid application; otherwise the application at 0x08002000
// runs. In DFU mode the device enumerates as a control-only DFU interface and
// resets into the new image once a download has manifested. While in DFU
// mode, LED D10 is lit red and every other LED is off.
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

// ---------------------------------------------------------------- TP5 touch
//
// The finger is already on the pad at reset, so there is no idle baseline to
// compare against. Instead TP5 (PB1) is compared with TP4 (PB0), the other
// channel of the same TSC group (same sampling capacitor, C3 on PB2): idle,
// PB1/PB0 = 1.27 on both boards measured; a held finger drops PB1 to ~2000
// (ratio ~0.3). TP5 counts as touched when its count is below TP4's, the
// average of 4 acquisitions each. Same TSC setup as the firmware (tsc.zig).

static void delay_ms(uint32_t ms)
{
    uint32_t t = systick_ms();
    while (systick_ms() - t < ms)
        ;
}

static void gpio_af3(GPIO_TypeDef *port, uint32_t pin, bool open_drain)
{
    port->MODER = (port->MODER & ~(3u << (2 * pin))) | (2u << (2 * pin));
    if (open_drain)
        port->OTYPER |= 1u << pin;
    port->AFR[pin / 8] = (port->AFR[pin / 8] & ~(0xFu << (4 * (pin % 8)))) | (3u << (4 * (pin % 8)));
}

// One acquisition of a group 3 channel; 0 on max-count error or timeout.
static uint32_t tsc_acquire(uint32_t chan)
{
    delay_ms(2); // IODEF = 0: the IOs are driven low in between (discharge)
    TSC->IOCCR = chan;
    TSC->ICR = TSC_ISR_EOAF | TSC_ISR_MCEF;
    TSC->CR |= TSC_CR_START;
    uint32_t t = systick_ms();
    while (!(TSC->ISR & TSC_ISR_EOAF))
        if (systick_ms() - t > 20)
            return 0;
    uint32_t isr = TSC->ISR;
    TSC->ICR = TSC_ISR_EOAF | TSC_ISR_MCEF;
    if (isr & TSC_ISR_MCEF)
        return 0;
    return TSC->IOGCR[2] & 0x3FFFu;
}

static bool tp5_touched(void)
{
    uint32_t ahbenr = RCC->AHBENR;
    RCC->AHBENR |= RCC_AHBENR_IOPBEN | RCC_AHBENR_TSCEN;
    // RM0091 16.3.7: sampling IO open-drain, channel IOs push-pull, all AF3
    gpio_af3(GPIOB, 0, false);
    gpio_af3(GPIOB, 1, false);
    gpio_af3(GPIOB, 2, true);
    TSC->IOHCR &= ~(TSC_G3_IO2 | TSC_G3_IO3 | TSC_G3_IO4); // no hysteresis
    TSC->IOSCR = TSC_G3_IO4;
    TSC->IOGCSR = 1u << 2; // group 3 only
    // PGCLK = HCLK/8, CTPH = 4, CTPL = 2 cycles, MCV = 16383 (as tsc.zig)
    TSC->CR = (0x3u << 28) | (0x1u << 24) | (0x3u << 12) | (0x6u << 5) | TSC_CR_TSCE;

    uint32_t tp4 = 0, tp5 = 0;
    bool ok = true;
    for (int i = 0; i < 4 && ok; i++) {
        uint32_t a = tsc_acquire(TSC_G3_IO2);
        uint32_t b = tsc_acquire(TSC_G3_IO3);
        ok = a != 0 && b != 0;
        tp4 += a;
        tp5 += b;
    }

    // hand TSC and GPIOB to the application in their reset state
    RCC->AHBRSTR |= RCC_AHBRSTR_TSCRST | RCC_AHBRSTR_IOPBRST;
    RCC->AHBRSTR &= ~(RCC_AHBRSTR_TSCRST | RCC_AHBRSTR_IOPBRST);
    RCC->AHBENR = ahbenr;
    // a failed measurement boots the application as usual
    return ok && tp5 < tp4;
}

// DFU mode indication: D10 red. D10 is an RGB LED of the charlieplexed
// group on PB3..PB6 (common anode PB4, red cathode PB5 through 330R); the
// other LED pins stay at their reset state (input, Hi-Z), so nothing else
// lights.
static void led_dfu_on(void)
{
    RCC->AHBENR |= RCC_AHBENR_IOPBEN;
    GPIOB->BSRR = (1u << 4) | (1u << (5 + 16)); // PB4 high, PB5 low
    GPIOB->MODER = (GPIOB->MODER & ~((3u << 8) | (3u << 10))) | (1u << 8) | (1u << 10);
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
    // GPIOB (DFU LED) back to its reset state for the application
    RCC->AHBRSTR |= RCC_AHBRSTR_IOPBRST;
    RCC->AHBRSTR &= ~RCC_AHBRSTR_IOPBRST;
    SCB->VTOR = APP_BASE;
    __asm volatile ("msr msp, %0" :: "r"(sp));
    ((void (*)(void))rv)();
    __builtin_unreachable();
}

// Called by the DFU state machine (usb_dfu.c) on DFU_DETACH or a USB bus
// reset after a DFU session: run the application. Through a system reset,
// not a direct jump: the reset drops the USB pull-up (BCDR.DPPU), so the
// host sees a disconnect and enumerates the application. A direct jump left
// the device connected and the host kept talking to a stale DFU device. The
// DFU magic is already cleared, so the reset boots the application.
void bootloader_run_fw(void)
{
    if (!app_valid())
        return; // nothing to run: stay in DFU mode
    SCB->AIRCR = SCB_AIRCR_VECTKEY | SCB_AIRCR_SYSRESETREQ;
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
    if (!enter_dfu)
        enter_dfu = tp5_touched(); // TP5 held at reset: stay in DFU

    if (!enter_dfu && app_valid())
        jump_to_app();

    led_dfu_on();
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