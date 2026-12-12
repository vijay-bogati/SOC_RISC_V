/***************************************************************
 Project name                  : ADR SoC
 File Name                     : amo.c
 Module/class Name             : main (test 'amo')
 Author                        : Vijay Bogati
 Description                   : Atomics outside SRAM and DDR4: error response, no write, no hang (NEG-06..NEG-10)
***************************************************************/

// ADR SoC - atomics to targets that don't support them (ADR_TEST_PLAN NEG-06 to NEG-10).
// Only SRAM and DDR4 carry out an AXI atomic. Every other target has an ATOP filter in front,
// which answers with SLVERR on B and on the R beat and never passes the write on. The CPU's
// write-through cache sends every RISC-V AMO as AtomicLoad or AtomicSwap (both have an R beat;
// it never sends AtomicStore), takes the R data, which the filter sets to 0, as the old value,
// and does not trap on the error. Each AMO is followed by a plain load from the same target and
// a report line, so a hang shows which access stopped.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define BMON BMON_BASE
#define OPERAND 0x5A5A5A5A5A5A5A5AULL  // any write reaching the target changes it

int main(void) {
  adr_test_begin("ADR SoC atomics outside SRAM and DDR4 (NEG-06..NEG-10)");

  // With no debugger attached, dmcontrol.dmactive is 0, and the debug module holds its registers in
  // reset (RISC-V Debug 0.13; dm_csrs clears data_q every clock), so a hart write to abstract data 0
  // does not stick and the register reads 0. Checked before the AMOs, which then run against 0.
  static const struct {
    const char *name;
    uint64_t addr;
    int wide;      // 64-bit AMOs, else 32-bit
    int writable;  // set to `value` first, else only read
    uint64_t value;
  } targets[] = {
      {"NEG-06 APB system control SCRATCH1", SYS_BASE + SYS_SCRATCH1, 0, 1, 0x13572468UL},
      {"NEG-07 PLIC source 1 priority", PLIC_BASE + PLIC_PRIORITY(1), 0, 1, 5},
      {"NEG-08 boot ROM", ROM_BASE, 0, 0, 0},
      {"NEG-09 CLINT MTIMECMP", CLINT_BASE + CLINT_MTIMECMP, 1, 1, 0x7FFFFFFFFFFF0000ULL},
      {"NEG-10 debug memory data 0", DEBUG_MEM_BASE + DEBUG_DATA0, 0, 0, 0},
  };
  static const char *const op_name[3] = {"amoswap", "amoadd", "amoor"};

  for (int t = 0; t < 5; t++) {
    const uint64_t addr = targets[t].addr;
    const int wide = targets[t].wide;
    if (t == 4) {
      reg_write32(addr, 0x2468ACE0U);
      FENCE();
      reg_check32("NEG-10 debug memory data 0: held at 0 while the debug module is inactive", addr, 0);
    }

    // Set (or read) a known value.
    if (targets[t].writable) {
      if (wide) reg_write64(addr, targets[t].value);
      else      reg_write32(addr, (uint32_t)targets[t].value);
      FENCE();
    }
    uint64_t expect = wide ? reg_read64(addr) : reg_read32(addr);
    check_parts(targets[t].name, 0, "known value in place",
                !targets[t].writable || expect == targets[t].value);

    // Each AMO must return 0, leave the target unchanged and let the following load complete.
    reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
    FENCE();
    for (int op = AMO_SWAP; op <= AMO_OR; op++) {
      uint64_t old = wide ? amo64(op, addr, OPERAND) : amo32(op, addr, (uint32_t)OPERAND);
      FENCE();
      uint64_t now = wide ? reg_read64(addr) : reg_read32(addr);  // reaching here means no hang
      check_parts(targets[t].name, op_name[op], "returns 0 (error R beat)", old == 0);
      check_parts(targets[t].name, op_name[op], "leaves the target unchanged", now == expect);
    }

    // The bus error monitor must record the error at this target's address.
    uint32_t status = reg_read32(BMON + BMON_STATUS);
    check_parts(targets[t].name, 0, "bus monitor: CPU write error recorded",
                (status & BMON_WRITE_ERROR_CPU) != 0);
    check_parts(targets[t].name, 0, "bus monitor: CPU read error recorded (R beat)",
                (status & BMON_READ_ERROR_CPU) != 0);
    check_parts(targets[t].name, 0, "bus monitor: no other initiator's error",
                (status & ~(BMON_READ_ERROR_CPU | BMON_WRITE_ERROR_CPU)) == 0);
    uint64_t recorded = ((uint64_t)reg_read32(BMON + BMON_ADDR_HI) << 32) | reg_read32(BMON + BMON_ADDR_LO);
    check_parts(targets[t].name, 0, "bus monitor: address of the first AMO recorded", recorded == addr);
    if (recorded != addr) {
      uart_puts("        recorded address ");
      uart_puthex(recorded);
      uart_puts("\n");
    }
    reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  }

  // Atomics still work where they are supported: the CPU is not left in a bad state.
  static volatile uint32_t sram_word = 7;
  uint32_t old = amo32(AMO_ADD, (uint64_t)&sram_word, 3);
  check("SRAM amoadd.w still works after the errors", old == 7 && sram_word == 10);
  return adr_test_end();
}
