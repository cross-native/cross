ENTRY(main)
SECTIONS
{
  . = 0x80001000;
  .text : { *(.text.*) *(.vectors) }
  /DISCARD/ : { *(.reginfo) *(.MIPS.abiflags) *(.pdr) *(.gnu.attributes) }
}
