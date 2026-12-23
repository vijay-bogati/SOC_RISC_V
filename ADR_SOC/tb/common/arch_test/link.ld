/***************************************************************
 Project name                  : ADR SoC
 File Name                     : link.ld
 Module/class Name             : -
 Author                        : Vijay Bogati
 Description                   : Linker script for RISC-V architecture tests in the ADR SoC SRAM
***************************************************************/
/* The boot ROM jumps to the start of SRAM, so the test entry (.text.init) goes first. The image
   must fit the 512 KiB SRAM; scripts/arch_test.py skips tests that do not. The environment's
   model code (.text.rvmodel) follows the data, so that changing the model macros does not move
   the test's data or signature. */
OUTPUT_ARCH("riscv")
ENTRY(rvtest_entry_point)

MEMORY
{
  sram (rwx) : ORIGIN = 0x80000000, LENGTH = 0x80000
}

PROVIDE(__stack_size = 0x1000);
PROVIDE(__num_harts = 1);

SECTIONS
{
  .text.init   ORIGIN(sram) : { *(.text.init) } > sram
  .text.rvtest . : { *(.text.rvtest) *(.text.rvtest.*) } > sram
  . = ALIGN(0x1000);
  .rodata . : { *(.rodata) *(.rodata.*) *(.srodata) *(.srodata.*) } > sram
  .data   . : { *(.data) *(.data.*) *(.sdata) *(.sdata.*) } > sram
  . = ALIGN(64);
  .tohost . : { *(.tohost) } > sram
  . = ALIGN(16);
  .bss . : {
    __bss_start = .;
    *(.sbss) *(.sbss.*) *(.bss) *(.bss.*) *(COMMON)
    . = ALIGN(16);
    __bss_end = .;
  } > sram
  . = ALIGN(16);
  __stack_bottom = .;
  . += __stack_size * __num_harts;
  __stack_top = .;
  . = ALIGN(0x1000);
  .text.rvmodel . : { *(.text.rvmodel) *(.text.rvmodel.*) *(.text) *(.text.*) } > sram
  . = ALIGN(0x1000);
  _end = .;
}
