/***************************************************************
 Project name                  : ADR SoC
 File Name                     : debug.c
 Module/class Name             : main (test 'debug')
 Author                        : Vijay Bogati
 Description                   : Debug test, run with the UVM JTAG agent as debugger (UVM test adr_debug_test)
***************************************************************/

// ADR SoC - debug test.
// First boot: publish values in memory, then spin until the debugger halts the CPU,
// changes registers and resumes. Then check that the debugger's changes arrived.
// The debugger then resets the SoC. Second boot: confirm the reset and end the test.
//
// Memory is used as the mailbox because system bus access reaches SRAM directly.
// Each address is used by one side at a time, in cache lines the program has not read.
// Register and memory access only through the common API (adr_reg.h) on addresses from
// adr_soc_map.h.

#include "adr_lib.h"

#define MB  MAILBOX_BASE
#define SYS SYS_BASE
#define READY_VALUE  0x52454144UL
#define DONE_VALUE   0x444F4E45UL
#define SBA_PATTERN  0xDEADBEEF12345678UL
#define RESUME_VALUE 0x5A5AUL

extern char adr_spin[];

// s11 holds a value for the debugger to read. s10 and s9 are set by the debugger.
__attribute__((noinline)) static void wait_for_debugger(uint64_t *s10_out, uint64_t *s9_out) {
  register uint64_t s9_reg __asm__("s9");
  register uint64_t s10_reg __asm__("s10");
  __asm__ volatile(
      "li   s11, 0x1122334455667788\n"
      "li   s10, 0\n"
      "li   s9, 0\n"
      ".globl adr_spin\n"
      "adr_spin:\n"
      "beqz s10, adr_spin\n"
      : "=r"(s10_reg), "=r"(s9_reg)
      :
      : "s11");
  *s10_out = s10_reg;
  *s9_out = s9_reg;
}

int main(void) {
  adr_test_begin("ADR SoC debug test");
  uint64_t boot = reg_read64(MB + MB_BOOT_COUNT);
  reg_write64(MB + MB_BOOT_COUNT, boot + 1);

  if (boot == 0) {
    uint64_t s10_value, s9_value;
    reg_write64(MB + MB_SPIN, (uint64_t)adr_spin);
    reg_write64(MB + MB_READY, READY_VALUE);
    wait_for_debugger(&s10_value, &s9_value);

    check("debugger's register write released the program", s10_value == RESUME_VALUE);
    check("program buffer result is visible after resume", s9_value == 42);
    reg_check64("system bus write reached SRAM", MB + MB_SBA_TARGET, SBA_PATTERN);

    reg_write64(MB + MB_FAILURES, (uint64_t)adr_test_failures());
    console_flush();  // let the text finish before the reset
    reg_write64(MB + MB_DONE, DONE_VALUE);
    for (;;) {}
  }

  check("debug reset restarted the program from the boot ROM", boot == 1);
  reg_check64("first boot checks passed", MB + MB_FAILURES, 0);
  reg_check_mask32("reset cause reports the debug module", SYS + SYS_CAUSE, SYS_CAUSE_DEBUG,
                   SYS_CAUSE_DEBUG);
  return adr_test_end();
}
