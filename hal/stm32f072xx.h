#pragma once
// Minimal STM32F072x8/xB register map for the bootloader port.
// Offsets and bit positions verified against ST CMSIS stm32f072xb.h and
// RM0091 (and against the working dprobe fw Zig register map).
// Only what the bootloader needs is defined here.
#include <stdint.h>

// ------------------------------------------------------------------ core

#define SCB_VTOR 0xE000ED08u
#define SCB_AIRCR 0xE000ED0Cu
#define SCB_AIRCR_VECTKEY (0x05FA0000u)
#define SCB_AIRCR_SYSRESETREQ (1u << 2)

typedef struct {
    volatile uint32_t CTRL;  // 0x10
    volatile uint32_t LOAD;  // 0x14
    volatile uint32_t VAL;   // 0x18
    volatile uint32_t CALIB; // 0x1C
} SysTick_TypeDef;
#define SysTick ((SysTick_TypeDef *)0xE000E010u)
#define SysTick_CTRL_ENABLE_Msk (1u << 0)
#define SysTick_CTRL_TICKINT_Msk (1u << 1)
#define SysTick_CTRL_CLKSOURCE_Msk (1u << 2)

typedef struct {
    volatile uint32_t CPUID;
    volatile uint32_t ICSR;
    volatile uint32_t VTOR;
    volatile uint32_t AIRCR;
    volatile uint32_t SCR;
    volatile uint32_t CCR;
    volatile uint32_t SHP[8];
    volatile uint32_t SHCSR; // 0x24
} SCB_TypeDef;
#define SCB ((SCB_TypeDef *)0xE000ED00u)
#define SCB_SHCSR_MEMFAULTENA_Msk (1u << 16)
#define SCB_SHCSR_BUSFAULTENA_Msk (1u << 17)
#define SCB_SHCSR_USGFAULTENA_Msk (1u << 18)

#define SYST_CSR 0xE000E010u
#define SYST_RVR 0xE000E014u
#define SYST_CVR 0xE000E018u
#define SYSTCSR_ENABLE (1u << 0)
#define SYSTCSR_TICKINT (1u << 1)
#define SYSTCSR_CLKSOURCE (1u << 2)

#define NVIC_ISER0 0xE000E100u

// ------------------------------------------------------------------ RCC

typedef struct {
    volatile uint32_t CR;       // 0x00
    volatile uint32_t CFGR;     // 0x04
    volatile uint32_t CIR;      // 0x08
    volatile uint32_t APB2RSTR; // 0x0C
    volatile uint32_t APB1RSTR; // 0x10
    volatile uint32_t AHBENR;   // 0x14
    volatile uint32_t APB2ENR;  // 0x18
    volatile uint32_t APB1ENR;  // 0x1C
    volatile uint32_t BDCR;     // 0x20
    volatile uint32_t CSR;      // 0x24
    volatile uint32_t AHBRSTR;  // 0x28
    volatile uint32_t CFGR2;    // 0x2C
    volatile uint32_t CFGR3;    // 0x30
    volatile uint32_t CR2;      // 0x34
} RCC_TypeDef;
#define RCC ((RCC_TypeDef *)0x40021000u)

// CR
#define RCC_CR_HSION (1u << 0)
#define RCC_CR_HSIRDY (1u << 1)
// CFGR: SW/SWS at bits 1:0 / 3:2; 0b11 = HSI48
#define RCC_CFGR_SW_MASK (0x3u << 0)
#define RCC_CFGR_SWS_MASK (0x3u << 2)
#define RCC_CFGR_SWS_HSI48 (0x3u << 2)
// AHBENR: IOPAEN/IOPBEN/IOPCEN at 17/18/19, TSCEN at 24
#define RCC_AHBENR_IOPAEN (1u << 17)
#define RCC_AHBENR_IOPBEN (1u << 18)
#define RCC_AHBENR_IOPCEN (1u << 19)
#define RCC_AHBENR_TSCEN (1u << 24)
// AHBRSTR: same bit positions as AHBENR
#define RCC_AHBRSTR_IOPBRST (1u << 18)
#define RCC_AHBRSTR_TSCRST (1u << 24)
// APB1ENR: USBEN at 23
#define RCC_APB1ENR_USBEN (1u << 23)
#define RCC_APB1ENR_CRSEN (1u << 27)
// CFGR3: USBSW at bit 7 (0 = HSI48 as USB clock, reset value)
// CR2: HSI48ON at 16, HSI48RDY at 17, HSI48CAL[31:24] factory trim
#define RCC_CR2_HSI48ON (1u << 16)
#define RCC_CR2_HSI48RDY (1u << 17)

// ------------------------------------------------------------------ FLASH

typedef struct {
    volatile uint32_t ACR;     // 0x00
    volatile uint32_t KEYR;    // 0x04
    volatile uint32_t OPTKEYR; // 0x08
    volatile uint32_t SR;      // 0x0C
    volatile uint32_t CR;      // 0x10
    volatile uint32_t AR;      // 0x14
    volatile uint32_t RSVD;    // 0x18
    volatile uint32_t OBR;     // 0x1C
} FLASH_TypeDef;
#define FLASH ((FLASH_TypeDef *)0x40022000u)

#define FLASH_ACR_LATENCY_MASK 0x7u
// KEYR unlock sequence
#define FLASH_KEY1 0x45670123u
#define FLASH_KEY2 0xCDEF89ABu
// CR
#define FLASH_CR_PG (1u << 0)
#define FLASH_CR_PER (1u << 1)
#define FLASH_CR_MER (1u << 2)
#define FLASH_CR_STRT (1u << 6)
#define FLASH_CR_LOCK (1u << 7) // RM0091 3.5.5 (bit 31 is the F7 position)
// aliases so the shared unlock/lock code compiles for both families
#define FLASH_CR_LOCK_Msk FLASH_CR_LOCK
// SR
#define FLASH_SR_BSY (1u << 0)
#define FLASH_SR_PGERR (1u << 2)
#define FLASH_SR_WRPRTERR (1u << 4)
#define FLASH_SR_EOP (1u << 5)
// F07x: erase granularity = 2 KB page; write protection = 4 KB sector.
// Bootloader occupies pages 0-1 (0x08000000-0x08000FFF, one WRP sector);
// the DFU target / application window starts at 0x08001000.
#define FLASH_PAGE_SIZE 0x800u
// bootloader window 0x08000000-0x08001FFF (4 pages / two 4K WRP sectors);
// measured ~8K text in ReleaseSafe, so the app starts one 8K step up
#define FLASH_APP_BASE  0x08002000u
#define FLASH_APP_END   0x08020000u
#define FLASH_SECTOR_TOTAL ((FLASH_APP_END - FLASH_APP_BASE) / FLASH_PAGE_SIZE)

// ------------------------------------------------------------------ CRS

typedef struct {
    volatile uint32_t CR;   // 0x00
    volatile uint32_t CFGR; // 0x04
    volatile uint32_t ISR;  // 0x08
    volatile uint32_t ICR;  // 0x0C
} CRS_TypeDef;
#define CRS ((CRS_TypeDef *)0x40006C00u)
#define CRS_CR_AUTOTRIMEN (1u << 6)
#define CRS_CR_CEN (1u << 5)

// ------------------------------------------------------------------ GPIO

typedef struct {
    volatile uint32_t MODER;   // 0x00
    volatile uint32_t OTYPER;  // 0x04
    volatile uint32_t OSPEEDR; // 0x08
    volatile uint32_t PUPDR;   // 0x0C
    volatile uint32_t IDR;     // 0x10
    volatile uint32_t ODR;     // 0x14
    volatile uint32_t BSRR;    // 0x18
    volatile uint32_t LCKR;    // 0x1C
    volatile uint32_t AFR[2];  // 0x20
} GPIO_TypeDef;
#define GPIOA ((GPIO_TypeDef *)0x48000000u)
#define GPIOB ((GPIO_TypeDef *)0x48000400u)
#define GPIOC ((GPIO_TypeDef *)0x48000800u)

// ------------------------------------------------------------------ TSC

typedef struct {
    volatile uint32_t CR;      // 0x00
    volatile uint32_t IER;     // 0x04
    volatile uint32_t ICR;     // 0x08
    volatile uint32_t ISR;     // 0x0C
    volatile uint32_t IOHCR;   // 0x10
    volatile uint32_t RSVD14;  // 0x14
    volatile uint32_t IOASCR;  // 0x18
    volatile uint32_t RSVD1C;  // 0x1C
    volatile uint32_t IOSCR;   // 0x20
    volatile uint32_t RSVD24;  // 0x24
    volatile uint32_t IOCCR;   // 0x28
    volatile uint32_t RSVD2C;  // 0x2C
    volatile uint32_t IOGCSR;  // 0x30
    volatile uint32_t IOGCR[8]; // 0x34: group x counter at [x - 1]
} TSC_TypeDef;
#define TSC ((TSC_TypeDef *)0x40024000u)

#define TSC_CR_TSCE (1u << 0)
#define TSC_CR_START (1u << 1)
#define TSC_ISR_EOAF (1u << 0)
#define TSC_ISR_MCEF (1u << 1)
// IO bit index = (group - 1) * 4 + (io - 1)
#define TSC_G3_IO2 (1u << 9)  // PB0 = TP4
#define TSC_G3_IO3 (1u << 10) // PB1 = TP5
#define TSC_G3_IO4 (1u << 11) // PB2 = sampling capacitor C3

// ------------------------------------------------------------------ USB (FS device IP)

// 16-bit registers: EP0R..EP7R at 0x00 + 4*n
#define USB_BASE 0x40005C00u
#define USB_PMA_BASE 0x40006000u // 1 KB packet memory, 16-bit access

#define EP0R (*(volatile uint16_t *)(USB_BASE + 0x00))
#define EP1R (*(volatile uint16_t *)(USB_BASE + 0x04))
#define EP2R (*(volatile uint16_t *)(USB_BASE + 0x08))
#define EP3R (*(volatile uint16_t *)(USB_BASE + 0x0C))
#define EP4R (*(volatile uint16_t *)(USB_BASE + 0x10))
#define EP5R (*(volatile uint16_t *)(USB_BASE + 0x14))
#define EP6R (*(volatile uint16_t *)(USB_BASE + 0x18))
#define EP7R (*(volatile uint16_t *)(USB_BASE + 0x1C))
#define USB_CNTR (*(volatile uint16_t *)(USB_BASE + 0x40))
#define USB_ISTR (*(volatile uint16_t *)(USB_BASE + 0x44))
#define USB_FNR (*(volatile uint16_t *)(USB_BASE + 0x48))
#define USB_DADDR (*(volatile uint16_t *)(USB_BASE + 0x4C))
#define USB_BTABLE (*(volatile uint16_t *)(USB_BASE + 0x50))
#define USB_BCDR (*(volatile uint16_t *)(USB_BASE + 0x58))

// EPnR bits
#define EP_CTR_RX (1u << 15)
#define EP_STAT_RX_MASK (0x3u << 12)
#define EP_SETUP (1u << 11)
#define EP_TYPE_MASK (0x3u << 9)
#define EP_KIND (1u << 8)
#define EP_CTR_TX (1u << 7)
#define EP_STAT_TX_MASK (0x3u << 4)
#define EP_EA_MASK 0x0Fu
// static bits written back unchanged (HAL rule)
#define EP_STATIC_MASK (EP_KIND | EP_TYPE_MASK | EP_EA_MASK)
#define EP_STATM_MASK (EP_STAT_RX_MASK | EP_STAT_TX_MASK)
// endpoint types
#define EP_TYPE_BULK (0u << 9)
#define EP_TYPE_CONTROL (1u << 9)
#define EP_TYPE_INTERRUPT (3u << 9)
// statuses
#define EP_STAT_DISABLED (0u << 12)
#define EP_STAT_STALL (1u << 12)
#define EP_STAT_NAK (2u << 12)
#define EP_STAT_VALID (3u << 12)

// CNTR
#define USB_CNTR_FRES (1u << 0)
#define USB_CNTR_PDWN (1u << 1)
#define USB_CNTR_CTTR (1u << 15)
// ISTR
#define USB_ISTR_RESET (1u << 10)
// BCDR
#define USB_BCDR_DPPU (1u << 15)

// Unique device ID (96 bits), RM0091 33.1
#define UID_BASE 0x1FFFF7ACu

// PMA half-word access
#define PMA(hw) (*(volatile uint16_t *)(USB_PMA_BASE + (hw)))

// Buffer descriptor table (inside PMA), 8 bytes per endpoint:
// halfword slots [0] TX addr, [1] TX count, [2] RX addr, [3] RX count/size.
// PMA() takes a BYTE offset, so halfword index k means +2*k bytes.
#define BDT_ADDR_TX(ep) PMA((ep) * 8 + 0)
#define BDT_CNT_TX(ep) PMA((ep) * 8 + 2)
#define BDT_ADDR_RX(ep) PMA((ep) * 8 + 4)
#define BDT_CNT_RX(ep) PMA((ep) * 8 + 6)
// RX count word: BL_SIZE bit15, NUM_BLOCK bits 14:10, received count bits 9:0
#define BDT_RX_SIZE_64B ((1u << 15) | (1u << 10))