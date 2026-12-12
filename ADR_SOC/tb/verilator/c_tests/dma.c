/***************************************************************
 Project name                  : ADR SoC
 File Name                     : dma.c
 Module/class Name             : main (test 'dma')
 Author                        : Vijay Bogati
 Description                   : DMA test. The engine copies within SRAM
***************************************************************/

// ADR SoC - DMA test. The engine copies within SRAM.
// The CPU's data cache does not see DMA writes, so every destination is an address this
// program has not read before and each is read only after its copy has finished.
// test_coherency() reads a cached buffer on purpose, to show how software deals with this.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define DMA  DMA_BASE
#define BMON BMON_BASE
#define SRC_AREA TEST_AREA_A

// Every destination comes from mem_fresh(), so nothing it reads can already be in the cache.

// The handler removes the cause on the channel under test.
static uint32_t irq_channel;

void adr_irq_clear(uint32_t id) {
  if (id == SRC_DMA)
    reg_write32(DMA + DMA_CH(irq_channel) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
}

static void test_copies(void) {
  static const struct { const char *name; uint32_t src_off, dst_off, len; } copies[] = {
      {"DMA copies 256 aligned bytes", 0, 0, 256},
      {"DMA copies one byte", 16, 0, 1},
      {"DMA copies from an unaligned source", 3, 0, 100},
      {"DMA copies to an unaligned destination", 0, 5, 100},
      {"DMA copies with both unaligned", 7, 2, 301},
      {"DMA copy longer than one burst", 0, 0, 2048},
      // With different alignments, a burst can read one beat more than it writes, and one write
      // burst can need two read bursts. Over a long copy, neither must stop the engine.
      {"DMA long copy, source offset larger", 3, 0, 2000},
      {"DMA long copy, destination offset larger", 0, 5, 2000},
  };
  mem_fill8(SRC_AREA, 2048, 0x11, 7);
  for (int c = 0; c < 8; c++) {
    uint64_t src = SRC_AREA + copies[c].src_off;
    uint64_t dst = mem_fresh(copies[c].len + 16) + copies[c].dst_off;
    reg_write32_pair(DMA + DMA_CH(0) + DMA_SRC_LO, src);
    reg_write32_pair(DMA + DMA_CH(0) + DMA_DST_LO, dst);
    reg_write32(DMA + DMA_CH(0) + DMA_LEN, copies[c].len);
    reg_write32(DMA + DMA_CH(0) + DMA_CTRL, DMA_CTRL_START);
    int ok = reg_poll32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
    uint32_t status = reg_read32(DMA + DMA_CH(0) + DMA_STATUS);
    reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
    ok = ok && !(status & (DMA_STATUS_ERROR | DMA_STATUS_BUSY)) && mem_same(src, dst, copies[c].len);
    check(copies[c].name, ok);
  }

  // The copy must stop exactly at its length.
  uint64_t dst = mem_fresh(64);
  reg_write8(dst + 10, 0x5C);  // written through to memory, not allocated in the cache
  reg_write32_pair(DMA + DMA_CH(1) + DMA_SRC_LO, SRC_AREA);
  reg_write32_pair(DMA + DMA_CH(1) + DMA_DST_LO, dst);
  reg_write32(DMA + DMA_CH(1) + DMA_LEN, 10);
  reg_write32(DMA + DMA_CH(1) + DMA_CTRL, DMA_CTRL_START);
  int done = reg_poll32(DMA + DMA_CH(1) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  reg_write32(DMA + DMA_CH(1) + DMA_STATUS, DMA_STATUS_DONE);
  check("the byte after the length is untouched", done && reg_read8(dst + 10) == 0x5C);

  // A zero length finishes at once and touches nothing.
  reg_write32_pair(DMA + DMA_CH(2) + DMA_SRC_LO, SRC_AREA);
  reg_write32_pair(DMA + DMA_CH(2) + DMA_DST_LO, mem_fresh(16));
  reg_write32(DMA + DMA_CH(2) + DMA_LEN, 0);
  reg_write32(DMA + DMA_CH(2) + DMA_CTRL, DMA_CTRL_START);
  reg_check32("a zero length finishes without a transfer", DMA + DMA_CH(2) + DMA_STATUS,
              DMA_STATUS_DONE);
  reg_write32(DMA + DMA_CH(2) + DMA_STATUS, DMA_STATUS_DONE);
}

static void test_channels(void) {
  mem_fill8(SRC_AREA, 2048, 0x22, 7);
  uint64_t dst[NUM_DMA_CHANNELS];
  for (uint32_t ch = 0; ch < NUM_DMA_CHANNELS; ch++) {
    dst[ch] = mem_fresh(512);
    reg_write32_pair(DMA + DMA_CH(ch) + DMA_SRC_LO, SRC_AREA + 32 * ch);
    reg_write32_pair(DMA + DMA_CH(ch) + DMA_DST_LO, dst[ch]);
    reg_write32(DMA + DMA_CH(ch) + DMA_LEN, 400 + 8 * ch);
  }
  // Start them all together, so the channels compete.
  for (uint32_t ch = 0; ch < NUM_DMA_CHANNELS; ch++)
    reg_write32(DMA + DMA_CH(ch) + DMA_CTRL, DMA_CTRL_START);
  int busy_seen = (reg_read32(DMA + DMA_CH(3) + DMA_STATUS) & DMA_STATUS_BUSY) != 0;

  int ok = 1;
  for (uint32_t ch = 0; ch < NUM_DMA_CHANNELS; ch++) {
    ok &= reg_poll32(DMA + DMA_CH(ch) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
    ok &= !(reg_read32(DMA + DMA_CH(ch) + DMA_STATUS) & DMA_STATUS_ERROR);
    reg_write32(DMA + DMA_CH(ch) + DMA_STATUS, DMA_STATUS_DONE);
    ok &= mem_same(SRC_AREA + 32 * ch, dst[ch], 400 + 8 * ch);
  }
  check("a waiting channel reports busy", busy_seen);
  check("all 4 channels finish with correct data", ok);
}

// A cached line goes stale when DMA writes to it. Both ways of seeing the new data must work.
static void test_coherency(void) {
  const uint64_t old_value = 0x1111111111111111UL, new_value = 0x2222222222222222UL;
  reg_write64(SRC_AREA, new_value);
  uint64_t dst = mem_fresh(64);
  reg_write64(dst, old_value);
  int loaded = reg_read64(dst) == old_value;  // this read puts the line in the cache

  reg_write32_pair(DMA + DMA_CH(0) + DMA_SRC_LO, SRC_AREA);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_DST_LO, dst);
  reg_write32(DMA + DMA_CH(0) + DMA_LEN, 8);
  reg_write32(DMA + DMA_CH(0) + DMA_CTRL, DMA_CTRL_START);
  int done = reg_poll32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE);

  check("a cached read goes stale after DMA writes", done && loaded && reg_read64(dst) == old_value);
  check("the uncached alias sees the DMA data", reg_read64(UNCACHED(dst)) == new_value);
  dcache_invalidate();
  check("invalidating the cache shows the DMA data", reg_read64(dst) == new_value);
}

static void test_cpu_runs_during_dma(void) {
  mem_fill8(SRC_AREA, 2048, 0x33, 7);
  uint64_t dst = mem_fresh(2048);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_SRC_LO, SRC_AREA);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_DST_LO, dst);
  reg_write32(DMA + DMA_CH(0) + DMA_LEN, 2048);
  reg_write32(DMA + DMA_CH(0) + DMA_CTRL, DMA_CTRL_START);
  volatile uint64_t counter = 0;
  while (reg_read32(DMA + DMA_CH(0) + DMA_STATUS) & DMA_STATUS_BUSY) counter = counter + 1;
  reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE);
  check("the CPU keeps running during a copy", counter > 0);
  check("the copy is still correct", mem_same(SRC_AREA, dst, 2048));
}

static void test_errors(void) {
  // A source that answers with a bus error.
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_SRC_LO, UNMAPPED_ADDR);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_DST_LO, mem_fresh(64));
  reg_write32(DMA + DMA_CH(0) + DMA_LEN, 32);
  reg_write32(DMA + DMA_CH(0) + DMA_CTRL, DMA_CTRL_START);
  int done = reg_poll32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  check("a bad source finishes and reports an error",
        done && (reg_read32(DMA + DMA_CH(0) + DMA_STATUS) & DMA_STATUS_ERROR));
  check("the bus monitor records the DMA read error",
        (reg_read32(BMON + BMON_STATUS) & BMON_READ_ERROR_DMA) != 0);
  reg_check32("the bus monitor records the DMA address", BMON + BMON_ADDR_LO, (uint32_t)UNMAPPED_ADDR);
  reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
  reg_check32("status clears", DMA + DMA_CH(0) + DMA_STATUS, 0);

  // A destination that answers with a bus error.
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_SRC_LO, SRC_AREA);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_DST_LO, UNMAPPED_ADDR);
  reg_write32(DMA + DMA_CH(0) + DMA_LEN, 32);
  reg_write32(DMA + DMA_CH(0) + DMA_CTRL, DMA_CTRL_START);
  done = reg_poll32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  check("a bad destination finishes and reports an error",
        done && (reg_read32(DMA + DMA_CH(0) + DMA_STATUS) & DMA_STATUS_ERROR));
  check("the bus monitor records the DMA write error",
        (reg_read32(BMON + BMON_STATUS) & BMON_WRITE_ERROR_DMA) != 0);
  reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);

  // The engine must still work after errors.
  mem_fill8(SRC_AREA, 2048, 0x44, 7);
  uint64_t dst = mem_fresh(64 + 16);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_SRC_LO, SRC_AREA);
  reg_write32_pair(DMA + DMA_CH(0) + DMA_DST_LO, dst);
  reg_write32(DMA + DMA_CH(0) + DMA_LEN, 64);
  reg_write32(DMA + DMA_CH(0) + DMA_CTRL, DMA_CTRL_START);
  done = reg_poll32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  uint32_t status = reg_read32(DMA + DMA_CH(0) + DMA_STATUS);
  reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
  check("DMA works after an error",
        done && !(status & (DMA_STATUS_ERROR | DMA_STATUS_BUSY)) && mem_same(SRC_AREA, dst, 64));
}

static void test_interrupts(void) {
  static const char *const names[2] = {"DMA channel 2 finishing raises its interrupt",
                                       "DMA channel 3 finishing raises its interrupt"};
  for (uint32_t ch = 2; ch < 4; ch++) {
    irq_channel = ch;
    irq_enable_only(SRC_DMA);
    reg_write32_pair(DMA + DMA_CH(ch) + DMA_SRC_LO, SRC_AREA);
    reg_write32_pair(DMA + DMA_CH(ch) + DMA_DST_LO, mem_fresh(64));
    reg_write32(DMA + DMA_CH(ch) + DMA_LEN, 32);
    reg_write32(DMA + DMA_CH(ch) + DMA_CTRL, DMA_CTRL_START | DMA_CTRL_IRQ_EN);
    WAIT_FOR(irq_count != 0);
    irq_disable(SRC_DMA);
    reg_write32(DMA + DMA_CH(ch) + DMA_CTRL, 0);
    check(names[ch - 2], irq_count == 1 && irq_last_id == SRC_DMA);
  }
}

int main(void) {
  adr_test_begin("ADR SoC DMA test");
  test_copies();
  test_channels();
  test_coherency();
  test_cpu_runs_during_dma();
  test_errors();
  test_interrupts();
  return adr_test_end();
}
