ENTRY(_start)
SECTIONS {
  .text 0x401000 : { *(.text*) }
  .eh_frame_hdr 0x402000 : { *(.eh_frame_hdr) }
  .eh_frame : { *(.eh_frame) }
  .got 0x403000 : { *(.got) }
  .data 0x404000 : { *(.data) }
  .init_array : { KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) }
  .fini_array : { KEEP(*(.fini_array)) }
}
