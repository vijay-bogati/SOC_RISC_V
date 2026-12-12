/***************************************************************
 Project name                  : ADR SoC
 File Name                     : smoke.c
 Module/class Name             : main (test 'smoke')
 Author                        : Vijay Bogati
 Description                   : First bring-up test: CPU, SRAM, atomics, FPU, CSRs, fabric errors, PMP, UART
***************************************************************/

// ADR SoC - first bring-up test: CPU, SRAM, atomics, FPU, CSRs, fabric errors, PMP, UART.
// Memory and register access through the common API (adr_reg.h) on addresses from
// adr_soc_map.h; CPU instructions (arithmetic, FPU, lr/sc, CSRs) are written directly.

#include "adr_lib.h"

static void test_integer(void) {
  volatile uint64_t a = 0x123456789ULL, b = 0x1000ULL;
  check("64-bit multiply", a * b == 0x123456789000ULL);
  check("64-bit divide", (a * b) / b == a);
  check("remainder", (a % 0x10000ULL) == 0x6789ULL);
}

static volatile uint8_t mem_area[64];

static void test_memory(void) {
  const uint64_t area = (uint64_t)mem_area;
  mem_fill8(area, 64, 1, 3);
  check("byte write/read", mem_check8(area, 64, 1, 3));

  reg_write64(area, 0x1122334455667788ULL);
  check("byte lanes", reg_read8(area) == 0x88 && reg_read8(area + 7) == 0x11);
  reg_write16(area + 2, 0xBEEF);
  reg_check64("halfword merge", area, 0x11223344BEEF7788ULL);

  // A location far from this image: forces cache-line refills over the fabric.
  const uint64_t far = MAILBOX_BASE;
  for (int i = 0; i < 8192; i += 8) reg_write64(far + 8 * i, 0xA5A5000000000000ULL + (uint64_t)i);
  int ok = 1;
  for (int i = 0; i < 8192; i += 8) ok &= reg_read64(far + 8 * i) == 0xA5A5000000000000ULL + (uint64_t)i;
  check("cache refill across 64 KiB", ok);
}

static volatile uint64_t amo_d;
static volatile uint32_t amo_w;

static void test_atomics(void) {
  amo_d = 40;
  uint64_t old = amo64(AMO_ADD, (uint64_t)&amo_d, 2);
  check("amoadd.d", old == 40 && amo_d == 42);

  amo_w = 7;
  uint32_t oldw = amo32(AMO_SWAP, (uint64_t)&amo_w, 9);
  check("amoswap.w", oldw == 7 && amo_w == 9);

  uint64_t val, fail;
  amo_d = 100;
  __asm__ volatile(
      "1: lr.d %0, %2\n"
      "   addi %0, %0, 1\n"
      "   sc.d %1, %0, %2\n"
      "   bnez %1, 1b\n"
      : "=&r"(val), "=&r"(fail), "+A"(amo_d));
  check("lr.d/sc.d", amo_d == 101 && fail == 0);
}

static void test_float(void) {
  volatile double x = 1.5, y = 2.25;
  check("double multiply", (x * y) == 3.375);
  volatile float f = 7.0f;
  check("float divide", (f / 2.0f) == 3.5f);
  check("float to int", (int)(x * 4.0) == 6);
}

static void test_csrs(void) {
  uint64_t misa = READ_CSR(misa);
  const uint64_t want = (1UL << 63) | (1UL << ('I' - 'A')) | (1UL << ('M' - 'A')) |
                        (1UL << ('A' - 'A')) | (1UL << ('F' - 'A')) | (1UL << ('D' - 'A')) |
                        (1UL << ('C' - 'A')) | (1UL << ('S' - 'A')) | (1UL << ('U' - 'A'));
  check("misa reports RV64IMAFDC, S and U", (misa & want) == want);
}

// The CPU does not raise an exception on an AXI error response: its write-through
// cache path ignores the response code, so faults come only from PMP/PMA checks.
// A bad access therefore completes with the error target's fixed read data.
static void test_bus_errors(void) {
  const uint64_t error_target_data = 0xCA11AB1EBADCAB1EULL;
  const uint32_t empty_slot_data = 0xDEA110C8U;
  check("unmapped load gets error-target data, no hang", reg_read64(UNMAPPED_ADDR) == error_target_data);
  check("empty peripheral slot gets error data, no hang", reg_read32(EMPTY_SLOT_ADDR) == empty_slot_data);
}

// A locked PMP entry applies in machine mode too, so it stays set until reset.
static void test_pmp_fault(void) {
  const uint64_t load_access_fault = 5;
  const uint64_t region = UNMAPPED_ADDR;

  __asm__ volatile("csrw pmpaddr0, %0" : : "r"((region >> 2) | 0x1FFUL));
  __asm__ volatile("csrw pmpcfg0, %0" : : "r"(0x98UL));  // locked, NAPOT 4 KiB, no access
  trap_count = 0;
  trap_expect(load_access_fault);
  (void)reg_read64(region);
  trap_expect(TRAP_NONE);
  check("PMP-protected load traps with access fault",
        trap_count == 1 && trap_cause == load_access_fault);
}

// With the CPU's coprocessor port enabled but unconnected, this instruction hangs the CPU
// instead of trapping, and the run ends in a timeout.
static void test_illegal_instruction(void) {
  const uint64_t illegal_instruction = 2;

  trap_count = 0;
  trap_expect(illegal_instruction);
  __asm__ volatile(".word 0xFFFFFFFF");
  trap_expect(TRAP_NONE);
  check("illegal instruction traps",
        trap_count == 1 && trap_cause == illegal_instruction);
}

int main(void) {
  adr_test_begin("ADR SoC smoke test");
  test_integer();
  test_memory();
  test_atomics();
  test_float();
  test_csrs();
  test_bus_errors();
  test_illegal_instruction();
  test_pmp_fault();
  return adr_test_end();
}
