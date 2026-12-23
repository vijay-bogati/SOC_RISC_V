/***************************************************************
 Project name                  : ADR SoC
 File Name                     : sba_reset.c
 Module/class Name             : main (test 'sba_reset')
 Author                        : Vijay Bogati
 Description                   : Warm reset while a debugger system bus access is open (bug B21), with the UVM JTAG agent (UVM test adr_sba_reset_test)
***************************************************************/

// First boot: request 1 makes the bench's debugger start a system bus read whose response the
// bench holds back, then the program resets the SoC by software. The warm reset waits for the
// access (adr_rst_gen DrainSba), times out and goes ahead; RESET_CAUSE records the drain timeout
// (bit 4). Second boot: the program checks the cause, puts a pattern where the debugger reads,
// and request 2 makes the bench check sbcs (sbbusy clear, sberror 7) and a new access.
// Failures of the first boot are carried in the mailbox, which survives system resets.

#include "adr_lib.h"

#define SYS SYS_BASE
#define HOLD_REQUEST  1U
#define CHECK_REQUEST 2U
#define SBA_WORD      UNCACHED(MAILBOX_BASE + 0x400)   // SramWord in adr_soc_sba_reset_seq
#define SBA_PATTERN   0x5BA50000C0FFEE21UL              // SbaResetPattern there
#define CAUSE_DRAIN_TIMEOUT (1U << 4)

int main(void) {
  adr_test_begin("ADR SoC warm reset during a debugger bus access");
  if (reg_read32(SYS + SYS_CAUSE) & SYS_CAUSE_POWER_ON) {
    reg_write32(SYS + SYS_CAUSE, 0x1F);
    reg_write64(MAILBOX_BASE + MB_FAILURES, 0);
    adr_tb_request(HOLD_REQUEST);
    reg_write64(MAILBOX_BASE + MB_FAILURES, (uint64_t)adr_test_failures());
    console_flush();
    reg_write32(SYS + SYS_RESET, SYS_SOFT_RESET_KEY);
    delay_loops(200000);
    check("software reset happened", 0);
    return adr_test_end();
  }
  reg_check32("the reset was by software, after a drain timeout", SYS + SYS_CAUSE,
              SYS_CAUSE_SOFTWARE | CAUSE_DRAIN_TIMEOUT);
  reg_write64(SBA_WORD, SBA_PATTERN);
  adr_tb_request(CHECK_REQUEST);
  int failed = adr_test_end() + (int)reg_read64(MAILBOX_BASE + MB_FAILURES);
  return failed;
}
