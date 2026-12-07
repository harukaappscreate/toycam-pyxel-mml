ENTRY(_start)

MEMORY
{
  RAM (rwx) : ORIGIN = 0x021f8000, LENGTH = 0x00002000
}

SECTIONS
{
  .text : ALIGN(4)
  {
    KEEP(*(.text.entry))
    *(.text .text.*)
  } > RAM

  .rodata : ALIGN(4)
  {
    *(.rodata .rodata.*)
  } > RAM

  .data : ALIGN(4)
  {
    *(.data .data.*)
  } > RAM
}
