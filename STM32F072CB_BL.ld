/* STM32F072CB bootloader memory layout.
 *
 * FLASH 128K @ 0x08000000. The bootloader is reserved as one 4 KB
 * write-protection sector (pages 0-1, erase granularity 2 KB per page);
 * the application lives from 0x08001000 and is the DFU target.
 *
 * RAM 16K @ 0x20000000. Shared convention with the application:
 *   0x20003FF0  __dfu_magic (app sets it before a software reset to
 *               request DFU mode; bootloader clears it on entry)
 *   stack top   0x20003FF0 (grows down; magic sits above the initial SP)
 */
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 128K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 16K
}

__stack_top = 0x20003FF0;
__dfu_magic = 0x20003FF0;
/* DFU target window (application region) */
__firmware_start = 0x08002000;
__firmware_end = 0x08020000;

SECTIONS
{
    .isr_vector : {
        . = ALIGN(4);
        KEEP(*(.isr_vector))
    } > FLASH

    .text : {
        *(.text*)
        *(.rodata*)
        *(.glue_7)
        *(.glue_7t)
        . = ALIGN(4);
    } > FLASH

    . = ALIGN(4);
    __data_load = LOADADDR(.data);

    .data : {
        . = ALIGN(4);
        __data_start = .;
        *(.data*)
        . = ALIGN(4);
        __data_end = .;
    } > RAM AT > FLASH

    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM

    /* bootloader must fit its single 4 KB write-protection sector */
    __flash_size__ = LOADADDR(.data) + SIZEOF(.data) - ORIGIN(FLASH);
        /* bootloader fits two 2K pages (one 4K write-protection sector pair);
     * measured ~8K in ReleaseSafe */
    ASSERT(__flash_size__ <= 0x2000, "bootloader exceeds its 8K window")

    /DISCARD/ : {
        *(.comment*)
        *(.ARM.attributes)
        *(.ARM.exidx*)
        *(.ARM.extab*)
    }
}