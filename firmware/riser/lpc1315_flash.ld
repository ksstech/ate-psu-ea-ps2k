/* LPC1315 Internal Flash Riser Firmware: 0x0000..0x7FFF (32 KB, Sectors 0..7)
 * Hard-pins NO CRP (0xFFFFFFFF) at exact offset 0x02FC so UART ISP / SWD can never lock out.
 * Reserves top 32 B of SRAM (0x10001FE0..0x10001FFF) for ROM IAP (EEPROM reads).
 */

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = 0x8000
    RAM   (rwx) : ORIGIN = 0x10000000, LENGTH = 0x1FE0
}

ENTRY(ResetISR)

SECTIONS
{
    .vectors 0x00000000 : ALIGN(4)
    {
        KEEP(*(.isr_vector))
        . = ALIGN(4);
        *(.after_vectors*)
        . = ALIGN(4);
    } > FLASH

    ASSERT(. <= 0x000002FC, "Vectors/after_vectors overflowed into CRP address 0x02FC")

    .crp 0x000002FC :
    {
        _crp_start = .;
        KEEP(*(.crp))
        _crp_end = .;
    } > FLASH

    ASSERT(_crp_start == 0x000002FC && _crp_end == 0x00000300, "CRP word MUST occupy 0x02FC..0x02FF")

    .text 0x00000300 : ALIGN(4)
    {
        *(.text*)
        *(.rodata .rodata.* .constdata .constdata.*)
        . = ALIGN(4);
        _etext = .;
    } > FLASH

    _sidata = LOADADDR(.data);

    .data : ALIGN(4)
    {
        _sdata = .;
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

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
