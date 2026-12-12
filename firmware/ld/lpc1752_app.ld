/* LPC1752 application linker script for PS2000T REV_1.02 (0x2000..0xAFFF = 36 KB) */
MEMORY
{
  FLASH (rx) : ORIGIN = 0x00002000, LENGTH = 0x9000
  RAM (rwx)  : ORIGIN = 0x10000000, LENGTH = 0x3000
}

/* 0x10003000..0x100037FF reserved for NXP USBD stack buffer (USB_STACK_MEM_BASE). */
/* _vStackTop = 0x10003000 encodes as Thumb 0x3000 0x1000 (harmless adds/asrs for PS2000T). */

ENTRY(ResetISR)

SECTIONS
{
  .text : ALIGN(4)
  {
    KEEP(*(.isr_vector))
    *(.after_vectors*)
    *(.text*)
    *(.rodata*)
    . = ALIGN(4);
    __data_section_table = .;
    LONG(LOADADDR(.data));
    LONG(ADDR(.data));
    LONG(SIZEOF(.data));
    __data_section_table_end = .;
    __bss_section_table = .;
    LONG(ADDR(.bss));
    LONG(SIZEOF(.bss));
    __bss_section_table_end = .;
    . = ALIGN(4);
  } > FLASH

  .data : ALIGN(4)
  {
    *(.data*)
    . = ALIGN(4);
  } > RAM AT > FLASH

  .bss (NOLOAD) : ALIGN(4)
  {
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
  } > RAM

  _vStackTop = ORIGIN(RAM) + LENGTH(RAM);
}
