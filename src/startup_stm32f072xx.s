/* Cortex-M0 startup for STM32F072CB (bootloader port).
 *
 * Vector table at the flash base (0x08000000, so VTOR stays at its reset
 * value), reset handler (stack, .data copy, .bss zero, jump to main), weak
 * default handler. Everything is polled: only SysTick is hooked up.
 *
 * RAM convention shared with the application: __dfu_magic at 0x20003FF0,
 * stack top at 0x20003FF0 (stack grows down, magic above the initial SP).
 */
    .syntax unified
    .cpu cortex-m0
    .thumb

    .section .isr_vector, "a", %progbits
    .globl __vector_table
__vector_table:
    .word __stack_top          /* 0  initial MSP */
    .word Reset_Handler        /* 1  reset */
    .word Default_Handler      /* 2  NMI */
    .word HardFault_Recorded   /* 3  hard fault: record frame, then panic */
    .word 0                    /* 4  reserved */
    .word 0                    /* 5  reserved */
    .word 0                    /* 6  reserved */
    .word 0                    /* 7  reserved */
    .word Default_Handler      /* 8  reserved */
    .word Default_Handler      /* 9  reserved */
    .word 0                    /* 10 reserved */
    .word Default_Handler      /* 11 SVCall */
    .word Default_Handler      /* 12 debug monitor */
    .word 0                    /* 13 reserved */
    .word Default_Handler      /* 14 PendSV */
    .word SysTick_Handler      /* 15 SysTick */
    /* external interrupts 0..31; polled fw leaves them all defaulted */
    .rept 32
    .word Default_Handler
    .endr

    .section .text.Reset_Handler, "ax", %progbits
    .globl _start
    .globl Reset_Handler
    .type Reset_Handler, %function
_start:
Reset_Handler:
    /* stack pointer */
    ldr   r0, =__stack_top
    mov   sp, r0

    /* copy .data from flash to SRAM (Thumb-1: no post-indexed accesses) */
    ldr   r2, =__data_load
    ldr   r1, =__data_start
    ldr   r3, =__data_end
1:  cmp   r1, r3
    bcc   2f
    b     3f
2:  ldr   r0, [r2]
    str   r0, [r1]
    adds  r2, #4
    adds  r1, #4
    b     1b
3:
    /* zero .bss */
    ldr   r1, =__bss_start
    ldr   r3, =__bss_end
    movs  r0, #0
4:  cmp   r1, r3
    bcc   5f
    b     6f
5:  str   r0, [r1]
    adds  r1, #4
    b     4b
6:
    /* jump to C entry */
    bl    main

9:  b     9b

    .section .text.HardFault_Recorded, "ax", %progbits
    .globl HardFault_Recorded
    .type HardFault_Recorded, %function
HardFault_Recorded:
    ldr   r0, =0x20003FE0
    ldr   r1, [sp, #20]        /* stacked LR = caller of faulting fn */
    ldr   r2, [sp, #24]        /* stacked PC = faulting instruction */
    str   r1, [r0]
    str   r2, [r0, #4]
    b     HardFault_Handler

    .section .text.Default_Handler, "ax", %progbits
    .weak Default_Handler
    .type Default_Handler, %function
Default_Handler:
    b .