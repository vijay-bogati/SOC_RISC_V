/***************************************************************
 Project name                  : ADR SoC
 File Name                     : ddr.c
 Module/class Name             : main (test 'ddr')
 Author                        : Vijay Bogati
 Description                   : DDR4 test: CPU, DMA and instruction fetch against LiteDRAM's memory model
***************************************************************/

// ADR SoC - DDR4 test, against LiteDRAM's memory model. The CPU, DMA and instruction fetch all
// reach it, cached and through the uncached alias.
// Register and memory access only through the common API (adr_reg.h) on addresses from
// adr_soc_map.h.

#include "adr_lib.h"

#define DDR     DDR_BASE             // cached
#define DDR_UC  UNCACHED(DDR_BASE)   // uncached alias
#define DMA     DMA_BASE
#define SRAM_AREA TEST_AREA_A

static void test_control(void) {
  reg_check_mask32("the controller starts under hardware control", DDR_CTRL_BASE + DDR_DFII_CONTROL,
                   1U, 1U);
}

static void test_access(void) {
  reg_write64(DDR_UC, 0x1122334455667788UL);
  reg_check64("uncached word reads back", DDR_UC, 0x1122334455667788UL);
  check("byte lanes", reg_read8(DDR_UC) == 0x88 && reg_read8(DDR_UC + 7) == 0x11);
  reg_write8(DDR_UC + 3, 0xAB);
  reg_check64("a byte write changes one byte", DDR_UC, 0x11223344AB667788UL);

  reg_write64(DDR + 0x100, 0xCAFE0000DEAD0001UL);
  reg_check64("a cached write reaches memory", DDR_UC + 0x100, 0xCAFE0000DEAD0001UL);

  reg_write64(DDR_UC + DDR_SIZE - 8, 0x5A5A5A5AA5A5A5A5UL);
  reg_check64("the last word works", DDR_UC + DDR_SIZE - 8, 0x5A5A5A5AA5A5A5A5UL);
  reg_check64("addresses don't wrap", DDR_UC, 0x11223344AB667788UL);
  reg_check64("just past the end gets error data", DDR + DDR_SIZE, 0xCA11AB1EBADCAB1EULL);
}

// Rows and banks: writes across a wide range, read back after all have been written.
static void test_spread(void) {
  for (uint64_t off = 0; off < DDR_SIZE; off += 0x20040) reg_write64(DDR_UC + off, 0xA000000000000000UL + off);
  int ok = 1;
  for (uint64_t off = 0; off < DDR_SIZE; off += 0x20040) ok &= reg_read64(DDR_UC + off) == 0xA000000000000000UL + off;
  check("writes across banks and rows read back", ok);
}

static void test_cache_refill(void) {
  for (uint64_t i = 0; i < 8192; i += 8) reg_write64(DDR + 0x10000 + i * 8, 0xB000000000000000UL + i);
  int ok = 1;
  for (uint64_t i = 0; i < 8192; i += 8) ok &= reg_read64(DDR + 0x10000 + i * 8) == 0xB000000000000000UL + i;
  check("cache refills over 64 KiB", ok);
}

static void test_dma(void) {
  for (uint64_t i = 0; i < 512; i++) reg_write64(SRAM_AREA + i * 8, 0xC000000000000000UL + i);
  // The unaligned copy's destination starts with a known pattern, so the bytes around it hold
  // defined values (DDR starts uninitialised) and can be checked for being left alone.
  for (uint64_t i = 0; i < 128; i++) reg_write64(DDR_UC + 0x50000 + i * 8, 0xEEEEEEEEEEEEEEEEUL);

  // Three copies on channel 0: SRAM to DDR, within DDR unaligned, and DDR (uncached) over a
  // cached DDR line.
  static const struct { uint64_t src, dst; uint32_t len; } copies[] = {
      {SRAM_AREA, DDR_BASE + 0x40000, 4096},
      {DDR_BASE + 0x40000, DDR_BASE + 0x50003, 1000},
      {UNCACHED(DDR_BASE) + 0x61000, DDR_BASE + 0x60000, 8},
  };
  int done[3];
  int loaded = 0;
  for (int c = 0; c < 3; c++) {
    if (c == 2) {
      // A cached line goes stale here just as it does in SRAM, and the same two remedies work.
      reg_write64(DDR + 0x60000, 1);
      loaded = reg_read64(DDR + 0x60000) == 1;
      reg_write64(DDR_UC + 0x61000, 2);
    }
    reg_write32_pair(DMA + DMA_CH(0) + DMA_SRC_LO, copies[c].src);
    reg_write32_pair(DMA + DMA_CH(0) + DMA_DST_LO, copies[c].dst);
    reg_write32(DMA + DMA_CH(0) + DMA_LEN, copies[c].len);
    reg_write32(DMA + DMA_CH(0) + DMA_CTRL, DMA_CTRL_START);
    reg_poll32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
    uint32_t status = reg_read32(DMA + DMA_CH(0) + DMA_STATUS);
    reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
    done[c] = (status & DMA_STATUS_DONE) && !(status & DMA_STATUS_ERROR);

    if (c == 0) {
      int ok = done[0];
      for (uint64_t i = 0; i < 512; i++) ok &= reg_read64(DDR_UC + 0x40000 + i * 8) == 0xC000000000000000UL + i;
      check("DMA copies from SRAM to DDR", ok);
    } else if (c == 1) {
      check("DMA copies within DDR, unaligned", done[1] && mem_same(DDR_UC + 0x40000, DDR_UC + 0x50003, 1000) &&
                                                reg_read8(DDR_UC + 0x50002) == 0xEE && reg_read8(DDR_UC + 0x503EB) == 0xEE);
    }
  }
  check("a cached read goes stale after DMA writes", done[2] && loaded && reg_read64(DDR + 0x60000) == 1);
  reg_check64("the uncached alias sees the DMA data", DDR_UC + 0x60000, 2);
  dcache_invalidate();
  reg_check64("invalidating the cache shows the DMA data", DDR + 0x60000, 2);
}

static void test_atomics(void) {
  const uint64_t target = DDR + 0x70000;
  reg_write64(target, 40);
  uint64_t old = amo64(AMO_ADD, target, 2);
  check("amoadd.d", old == 40 && reg_read64(DDR_UC + 0x70000) == 42);

  uint64_t val, fail;
  volatile uint64_t *word = (volatile uint64_t *)target;
  __asm__ volatile(
      "1: lr.d %0, %2\n"
      "   addi %0, %0, 1\n"
      "   sc.d %1, %0, %2\n"
      "   bnez %1, 1b\n"
      : "=&r"(val), "=&r"(fail), "+A"(*word));
  check("lr.d/sc.d", reg_read64(DDR_UC + 0x70000) == 43 && fail == 0);
}

// Two instructions written to DDR and called: addi a0, a0, 1; ret. The rest of the first 64 bytes
// is filled with ret too, because the fetch unit reads ahead of the code into uninitialised DDR.
static void test_execute(void) {
  reg_write32(DDR + 0x80000, 0x00150513U);
  reg_write32(DDR + 0x80004, 0x00008067U);
  for (uint64_t a = 0x80008; a < 0x80040; a += 4) reg_write32(DDR + a, 0x00008067U);
  __asm__ volatile("fence.i");
  uint64_t (*function)(uint64_t) = (uint64_t (*)(uint64_t))(DDR + 0x80000);
  check("code runs from DDR", function(41) == 42);
}

int main(void) {
  adr_test_begin("ADR SoC DDR4 test");
  test_control();
  test_access();
  test_spread();
  test_cache_refill();
  test_dma();
  test_atomics();
  test_execute();
  return adr_test_end();
}
