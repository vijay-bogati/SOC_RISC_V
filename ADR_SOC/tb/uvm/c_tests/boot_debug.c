/***************************************************************
 Project name                  : ADR SoC
 File Name                     : boot_debug.c
 Module/class Name             : main (test 'boot_debug')
 Author                        : Vijay Bogati
 Description                   : Boot under debugger control (boot pins 0): the boot ROM waits until the debugger writes the go word
***************************************************************/

// Run with +boot_pins=0. The boot ROM polls MB_BOOT_GO; the bench's debugger writes MB_BOOT_CHECK,
// reads it back and then writes MB_BOOT_GO over the system bus (Verilator: +boot_debug in tb_top;
// UVM: adr_boot_debug_test). Reaching main() shows the go word started the program.

#include "adr_lib.h"

int main(void) {
  adr_test_begin("ADR SoC boot under debugger control test");
  check_value("boot pins select the debugger", reg_read32(SYS_BASE + SYS_BOOT_PINS) & 3U, 0);
  check("debugger wrote the go word", reg_read64(UNCACHED(MAILBOX_BASE + MB_BOOT_GO)) == BOOT_GO_VALUE);
  check("debugger wrote the check word before go", reg_read64(UNCACHED(MAILBOX_BASE + MB_BOOT_CHECK)) == BOOT_CHECK_VALUE);
  reg_write64(UNCACHED(MAILBOX_BASE + MB_BOOT_GO), 0);  // a later boot with pins 0 must wait again
  return adr_test_end();
}
