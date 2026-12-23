/***************************************************************
 Project name                  : ADR SoC
 File Name                     : reset_traffic.c
 Module/class Name             : main (test 'reset_traffic')
 Author                        : Vijay Bogati
 Description                   : Resets during traffic: software, watchdog and debugger resets while DMA and Ethernet move data
***************************************************************/
// ADR SoC - resets during traffic (review G6). Each kind of reset arrives while the four DMA
// channels copy 32 KB each (SRAM and DDR, both ways) and Ethernet moves a frame. After each, the
// program checks the reset cause, that the interrupted blocks start idle, that no bus error was
// recorded, and that the fabric works again: DMA copies SRAM to DDR and back, Ethernet sends and
// receives a frame, the CPU reads and writes SRAM and DDR.
//   boot 1 (power on)  start traffic, software reset
//   boot 2             checks; start traffic, watchdog reset (a short load)
//   boot 3             checks; UVM bench: start traffic, debugger reset (request 3: the bench
//                      resets the SoC through the debug module about 1500 clocks later)
//   boot 4 (UVM)       checks
// The boot number and the failures so far are kept in the mailbox (SRAM keeps its contents
// through SoC resets). Ethernet uses the loopback or the VIP (board_mode); without either its
// checks are skipped.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
#include "adr_lib.h"

#define DMA  DMA_BASE
#define ETH  ETH_BASE
#define SYS  SYS_BASE
#define WDT  WDT_BASE
#define BMON BMON_BASE
#define MB   MAILBOX_BASE

#define MB_RT_BOOT     0x600   // boots so far
#define MB_RT_FAILURES 0x608   // failed checks of the earlier boots
#define RESET_NDM_REQUEST 3U   // ResetNdmRequest in adr_reset_test

#define TRAFFIC_LEN 0x8000                  // 32 KB per DMA channel: still running at the reset
#define CHECK_LEN   0x1000
#define SRAM_SRC    TEST_AREA_A
#define SRAM_DST    TEST_AREA_B
#define SRAM_BACK   (TEST_AREA_B + 0x8000)
#define DDR_SRC     (DDR_BASE + 0x400000)
#define DDR_DST     (DDR_BASE + 0x500000)
#define DDR_CHECK   (DDR_BASE + 0x600000)
#define ETH_TX      (TEST_AREA_A + 0x9000)
#define ETH_RX      (TEST_AREA_B + 0xA000)
#define ETH_LEN     1500
#define ETH_MODE    board_mode(LB_ETH)

// name = a + b (a check name built from two parts; check() prints it at once).
static const char *join(char *buf, uint32_t size, const char *a, const char *b) {
  uint32_t n = 0;
  while (*a && n + 1 < size) buf[n++] = *a++;
  while (*b && n + 1 < size) buf[n++] = *b++;
  buf[n] = 0;
  return buf;
}

// 64-bit stores: word i = seed * (i + 1), fast enough for 32 KB.
static void fill64(uint64_t addr, uint32_t len, uint64_t seed) {
  for (uint32_t i = 0; i < len / 8; i++) reg_write64(addr + 8 * i, seed * (i + 1));
}

static void dma_start(uint32_t ch, uint64_t src, uint64_t dst, uint32_t len) {
  reg_write32_pair(DMA + DMA_CH(ch) + DMA_SRC_LO, src);
  reg_write32_pair(DMA + DMA_CH(ch) + DMA_DST_LO, dst);
  reg_write32(DMA + DMA_CH(ch) + DMA_LEN, len);
  reg_write32(DMA + DMA_CH(ch) + DMA_CTRL, DMA_CTRL_START);
}

static void eth_frame(uint8_t seed) {
  mem_fill8(ETH_TX, ETH_LEN, seed, 7);
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, ETH_RX);
  reg_write32(ETH + ETH_RX_SIZE, 2048);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, ETH_TX);
  reg_write32(ETH + ETH_TX_LEN, ETH_LEN);
  reg_write32(ETH + ETH_TX_START, 1);
  // With the VIP the driver sends the same pattern into the chip; looped back it is the same frame.
  if (ETH_MODE == BOARD_VIP) (void)board_req(BRQ_ETH_SEND, seed | (uint32_t)ETH_LEN << 8);
}

// Everything the reset is to cut: four long DMA copies and an Ethernet frame each way.
static void start_traffic(uint32_t boot) {
  dma_start(0, SRAM_SRC, SRAM_DST, TRAFFIC_LEN);
  dma_start(1, SRAM_SRC, DDR_DST, TRAFFIC_LEN);
  dma_start(2, DDR_SRC, SRAM_DST + TRAFFIC_LEN, TRAFFIC_LEN);
  dma_start(3, DDR_SRC, DDR_DST + TRAFFIC_LEN, TRAFFIC_LEN);
  if (ETH_MODE != BOARD_NONE) eth_frame((uint8_t)(0x10 * boot));
}

// The checks after a reset of the given kind.
static void after_reset(const char *kind, uint32_t cause, uint8_t seed) {
  static char name[96];
  int idle = 1;
  for (uint32_t ch = 0; ch < NUM_DMA_CHANNELS; ch++)
    idle &= (reg_read32(DMA + DMA_CH(ch) + DMA_STATUS) & (DMA_STATUS_BUSY | DMA_STATUS_DONE)) == 0;

  join(name, sizeof(name), kind, ": the reset cause is right");
  reg_check_mask32(name, SYS + SYS_CAUSE, cause, cause);
  reg_write32(SYS + SYS_CAUSE, 0xF);
  join(name, sizeof(name), kind, ": the DMA channels start idle");
  check(name, idle);
  join(name, sizeof(name), kind, ": Ethernet starts idle");
  check(name, reg_read32(ETH + ETH_CTRL) == 0 &&
                  !(reg_read32(ETH + ETH_STATUS) & (ETH_ST_TX_BUSY | ETH_ST_RX_BUSY)));

  // The fabric works: DMA SRAM -> DDR -> SRAM, Ethernet, CPU.
  dma_start(0, SRAM_SRC, DDR_CHECK, CHECK_LEN);
  int ok = reg_poll32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  reg_write32(DMA + DMA_CH(0) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
  dma_start(1, DDR_CHECK, SRAM_BACK, CHECK_LEN);
  ok = ok && reg_poll32(DMA + DMA_CH(1) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  ok = ok && !(reg_read32(DMA + DMA_CH(1) + DMA_STATUS) & DMA_STATUS_ERROR);
  reg_write32(DMA + DMA_CH(1) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
  join(name, sizeof(name), kind, ": DMA copies SRAM to DDR and back");
  check(name, ok && mem_same(SRAM_SRC, UNCACHED(SRAM_BACK), CHECK_LEN));

  join(name, sizeof(name), kind, ": Ethernet sends and receives a frame");
  if (ETH_MODE == BOARD_NONE) {
    check_skip(name, "eth");
  } else {
    ok = reg_poll32(ETH + ETH_STATUS, ETH_ST_BLOCK_LOCK, ETH_ST_BLOCK_LOCK);
    eth_frame(seed);
    ok = ok && reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE | ETH_ST_RX_DONE, ETH_ST_TX_DONE | ETH_ST_RX_DONE);
    ok = ok && !(reg_read32(ETH + ETH_STATUS) & (ETH_ST_TX_ERROR | ETH_ST_RX_ERROR | ETH_ST_BAD_FRAME));
    ok = ok && reg_read32(ETH + ETH_RX_LEN) == ETH_LEN && mem_check8(UNCACHED(ETH_RX), ETH_LEN, seed, 7);
    check(name, ok);
    reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
    reg_write32(ETH + ETH_CTRL, 0);
  }

  reg_write64(UNCACHED(DDR_CHECK), 0x0123456789ABCDEFUL ^ seed);
  reg_write64(SRAM_BACK, 0xFEDCBA9876543210UL ^ seed);
  join(name, sizeof(name), kind, ": the CPU reads and writes SRAM and DDR");
  check(name, reg_read64(UNCACHED(DDR_CHECK)) == (0x0123456789ABCDEFUL ^ seed) &&
                  reg_read64(SRAM_BACK) == (0xFEDCBA9876543210UL ^ seed));
  join(name, sizeof(name), kind, ": no bus error recorded");
  reg_check32(name, BMON + BMON_STATUS, 0);
}

// Keeps this boot's failures for the last boot, then lets the reset come.
static void before_reset(void) {
  reg_write64(MB + MB_RT_FAILURES, reg_read64(MB + MB_RT_FAILURES) + (uint64_t)adr_test_failures());
  console_flush();
}

int main(void) {
  adr_test_begin("ADR SoC reset during traffic test");
  uint64_t boot = reg_read64(MB + MB_RT_BOOT) + 1;
  reg_write64(MB + MB_RT_BOOT, boot);

  if (boot == 1) {
    reg_check32("first boot reports a power-on reset", SYS + SYS_CAUSE, SYS_CAUSE_POWER_ON);
    reg_write32(SYS + SYS_CAUSE, 0xF);
    fill64(SRAM_SRC, TRAFFIC_LEN, 0x0123456789ABCDEFUL);
    fill64(UNCACHED(DDR_SRC), TRAFFIC_LEN, 0x0F1E2D3C4B5A6978UL);
    before_reset();
    start_traffic(1);
    reg_write32(SYS + SYS_RESET, SYS_SOFT_RESET_KEY);
    delay_loops(200000);
    check("software reset did not happen", 0);
  } else if (boot == 2) {
    after_reset("software reset during traffic", SYS_CAUSE_SOFTWARE, 0x52);
    before_reset();
    start_traffic(2);
    reg_write32(WDT + WDT_LOAD, 300);
    reg_write32(WDT + WDT_CTRL, 1);
    delay_loops(200000);
    check("watchdog reset did not happen", 0);
  } else if (boot == 3) {
    after_reset("watchdog reset during traffic", SYS_CAUSE_WATCHDOG, 0x63);
#ifdef ADR_TB_SYNC
    before_reset();
    adr_tb_request(RESET_NDM_REQUEST);  // answered at once; the debugger resets the SoC later
    start_traffic(3);
    delay_loops(200000);
    check("debugger reset did not happen", 0);
#else
    reg_check64("no earlier boot failed", MB + MB_RT_FAILURES, 0);
#endif
  } else if (boot == 4) {
    after_reset("debugger reset during traffic", SYS_CAUSE_DEBUG, 0x74);
    reg_check64("no earlier boot failed", MB + MB_RT_FAILURES, 0);
  } else {
    check("the test reached an expected boot", 0);
  }
  return adr_test_end();
}
