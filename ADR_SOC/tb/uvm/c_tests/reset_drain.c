/***************************************************************
 Project name                  : ADR SoC
 File Name                     : reset_drain.c
 Module/class Name             : Reset drain test
 Author                        : Vijay Bogati
 Description                   : Warm resets: a debugger access that ends while the bus drains, and a DDR4 port that never drains
***************************************************************/

// UVM bench only (tb/uvm/c_tests), UVM test adr_reset_drain_test. Three boots:
// 1. request 1 opens a debugger bus read that ends 100 clocks into the drain; software reset;
// 2. the cause shows no drain timeout, request 2 checks the read ended without an error;
//    request 3 makes the DDR4 port never report idle; software reset;
// 3. the reset went ahead after the timeout, and the cause records it (bit 4).
// Failures of earlier boots are carried in the mailbox, which survives system resets.
#include "adr_lib.h"

#define SYS SYS_BASE
#define CAUSE_DRAIN_TIMEOUT (1U << 4)
#define SBA_WORD    UNCACHED(MAILBOX_BASE + 0x400)   // SramWord in adr_soc_sba_reset_seq
#define SBA_PATTERN 0x5BA50000C0FFEE21UL              // SbaResetPattern there

static int reset_now(void) {
  uint64_t failed = reg_read64(MAILBOX_BASE + MB_FAILURES) + (uint64_t)adr_test_failures();
  reg_write64(MAILBOX_BASE + MB_FAILURES, failed);
  reg_write64(MAILBOX_BASE + MB_BOOT_COUNT, reg_read64(MAILBOX_BASE + MB_BOOT_COUNT) + 1);
  reg_write32(SYS + SYS_CAUSE, 0x1F);
  console_flush();
  reg_write32(SYS + SYS_RESET, SYS_SOFT_RESET_KEY);
  delay_loops(200000);
  check("software reset happened", 0);
  return adr_test_end();
}

int main(void) {
  adr_test_begin("ADR SoC warm reset drain test");
  if (reg_read32(SYS + SYS_CAUSE) & SYS_CAUSE_POWER_ON) {
    reg_write64(MAILBOX_BASE + MB_FAILURES, 0);
    reg_write64(MAILBOX_BASE + MB_BOOT_COUNT, 0);
    adr_tb_request(1);
    return reset_now();
  }
  if (reg_read64(MAILBOX_BASE + MB_BOOT_COUNT) == 1) {
    reg_check32("access ended during the drain: no timeout recorded", SYS + SYS_CAUSE, SYS_CAUSE_SOFTWARE);
    reg_write64(SBA_WORD, SBA_PATTERN);
    adr_tb_request(2);
    adr_tb_request(3);
    return reset_now();
  }
  check_value("this is the third boot", reg_read64(MAILBOX_BASE + MB_BOOT_COUNT), 2);
  reg_check32("DDR4 port never idle: reset after the timeout", SYS + SYS_CAUSE,
              SYS_CAUSE_SOFTWARE | CAUSE_DRAIN_TIMEOUT);
  return adr_test_end() + (int)reg_read64(MAILBOX_BASE + MB_FAILURES);
}
