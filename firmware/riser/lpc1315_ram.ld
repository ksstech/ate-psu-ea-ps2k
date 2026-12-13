/* LPC1315 RAM-Boot Riser Firmware: 0x10000300..0x10001FDF (7,392 B)
 * Avoids ROM ISP scratch RAM (0x1000017C..0x1000025B) and IAP top 32 B (0x10001FE0..0x10001FFF).
 */

MEMORY
{
    RAM (rwx) : ORIGIN = 0x10000300, LENGTH = 0x1CE0
}

ENTRY(ResetISR)

SECTIONS
{
    .text : ALIGN(4)
    {
        KEEP(*(.isr_vector))
        . = ALIGN(4);
        *(.after_vectors*)
        *(.text*)
        *(.rodata .rodata.* .constdata .constdata.*)
        . = ALIGN(4);
    } > RAM

    _sidata = LOADADDR(.data);

    .data : ALIGN(4)
    {
        _sdata = .;
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM

    .bss (NOLOAD) : ALIGN(4)
    {
        _bss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    _vStackTop = ORIGIN(RAM) + LENGTH(RAM);

    /DISCARD/ :
    {
        *(.ARM.exidx*)
        *(.ARM.extab*)
    }
}
