/* a program that takes turns at one address beside the main one: a stage, the menus, the Chao world */
PHDRS { program PT_LOAD FLAGS(7); }
ENTRY(program_base)
SECTIONS
{
  .head program_base : { KEEP(*(.head)) } :program
  . = ALIGN(32);
  .text : { *(.text .text.*) } :program
  .rodata : { *(.rodata .rodata.*) } :program
  . = ALIGN(32);
  .data : { *(.data .data.* .ARM.exidx* .ARM.extab*) } :program
  .bss (NOLOAD) : { *(.bss .bss.* COMMON) } :program
  /DISCARD/ : { *(.note* .comment .ARM.attributes) }
}
