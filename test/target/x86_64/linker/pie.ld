ENTRY(_start)
SECTIONS {
  . = SIZEOF_HEADERS;
  .dynsym : { *(.dynsym) }
  .dynstr : { *(.dynstr) }
  .hash : { *(.hash) }
  .gnu.hash : { *(.gnu.hash) }
  .rela.dyn 0x900 : { *(.rela.dyn) }
  .text 0x1000 : { *(.text) }
  .rodata 0x2000 : { *(.rodata) }
  .got 0x3000 : { *(.got) }
  .dynamic 0x3800 : { *(.dynamic) }
  .data 0x4000 : { *(.data) }
}
