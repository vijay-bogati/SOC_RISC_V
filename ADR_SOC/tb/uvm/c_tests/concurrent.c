/***************************************************************
 Project name                  : ADR SoC
 File Name                     : concurrent.c
 Module/class Name             : main (test 'concurrent')
 Author                        : Vijay Bogati
 Description                   : Concurrency test (UVM bench): CPU, DMA, Ethernet, USB, timer interrupts and the debugger on the fabric at once
***************************************************************/
// ADR SoC - concurrency test, UVM bench only (review G3). Every initiator of the fabric works at the
// same time, and every result is checked:
//   debugger  system bus writes and reads of SRAM over JTAG (adr_soc_sba_load_seq), started by
//             request 2 and running in the background while the program works in rounds;
//   per round DMA: 4 channels at once (SRAM to SRAM, SRAM to DDR, DDR to SRAM, DDR to DDR);
//             Ethernet: one frame out and one frame in (the VIP is the link partner);
//             CPU: a checksum over 16 KB of SRAM read uncached, so every load is a bus read;
//   all along a timer interrupt every 2000 clocks, re-armed by the handler; USB: the host's
//             SETUP, OUT and IN transfers (IN armed after the host's bus reset).
// The rounds go on until the debugger's done word appears (at least 2, at most ROUNDS_MAX).
// The CPU's data cache does not see what other initiators write: buffers they write are read
// through the uncached alias, and DDR buffers are only ever touched uncached by the CPU.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
#include "adr_lib.h"

#define DMA  DMA_BASE
#define ETH  ETH_BASE
#define USB  USB_BASE
#define TIM  TIMER_BASE

#define CONC_SBA_START 2U                        // request: start the system bus load
#define SBA_AREA       (MAILBOX_BASE + 0x800)    // LoadArea in adr_soc_sba_load_seq
#define SBA_PROG_WORD  (SBA_AREA + 0x100)
#define SBA_DONE_WORD  (SBA_AREA + 0x108)
#define SBA_PROG_VALUE 0x5EEDC0DE01234567UL
#define SBA_DONE_VALUE 0xD0E0000000000000UL
#define SBA_WORDS      16

#define ROUNDS_MAX 16
#define COPY_LEN   1024
#define ETH_LEN    512
#define SUM_AREA   (TEST_AREA_A + 0x4000)        // 16 KB the CPU sums
#define SUM_LEN    0x4000
#define DMA_SRC    TEST_AREA_A                   // DMA source in SRAM
#define ETH_TX     (TEST_AREA_A + 0x1000)        // Ethernet transmit buffer
#define DDR_SRC    (DDR_BASE + 0x100000)         // DMA source in DDR
#define DDR_DST1   (DDR_BASE + 0x200000)         // channel 1 destinations, one 4 KB step per round
#define DDR_DST3   (DDR_BASE + 0x300000)         // channel 3 destinations
#define TICK       2000                          // timer interrupt period, clocks

static volatile uint32_t ticks;
static volatile int      ticking;

// Timer 0 compare: count the tick and re-arm while the rounds run.
void adr_irq_clear(uint32_t id) {
  if (id == SRC_TIMER0) {
    reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
    reg_write32(TIM + TIMER(0) + TIMER_COUNT, 0);
    ticks++;
    if (ticking) reg_write32(TIM + TIMER(0) + TIMER_CTRL, TIMER_CTRL_ENABLE);
  }
}

static uint64_t sba_pattern(uint32_t i) {
  return ((uint64_t)(0xC0C00000U | i) << 32) | (uint32_t)~(0x01010101U * i);
}

// A position-weighted sum, so a word read twice or out of order changes it.
static uint64_t checksum(void) {
  uint64_t sum = 0;
  for (uint32_t i = 0; i < SUM_LEN / 8; i++) sum += reg_read64(UNCACHED(SUM_AREA) + 8 * i) * (i + 1);
  return sum;
}

static void dma_start(uint32_t ch, uint64_t src, uint64_t dst) {
  reg_write32_pair(DMA + DMA_CH(ch) + DMA_SRC_LO, src);
  reg_write32_pair(DMA + DMA_CH(ch) + DMA_DST_LO, dst);
  reg_write32(DMA + DMA_CH(ch) + DMA_LEN, COPY_LEN);
  reg_write32(DMA + DMA_CH(ch) + DMA_CTRL, DMA_CTRL_START);
}

static int dma_finish(uint32_t ch) {
  int ok = reg_poll32(DMA + DMA_CH(ch) + DMA_STATUS, DMA_STATUS_DONE, DMA_STATUS_DONE);
  ok = ok && !(reg_read32(DMA + DMA_CH(ch) + DMA_STATUS) & DMA_STATUS_ERROR);
  reg_write32(DMA + DMA_CH(ch) + DMA_STATUS, DMA_STATUS_DONE | DMA_STATUS_ERROR);
  return ok;
}

static void usb_prepare(void) {
  reg_write32(USB + USB_AV_SETUP, 0);
  reg_write32(USB + USB_AV_OUT, 1);
  reg_write32(USB + USB_RX_EN_SETUP, 1U << 0);
  reg_write32(USB + USB_RX_EN_OUT, 1U << 1);
  reg_write32(USB + USB_EP_OUT_ENABLE, 3);
  reg_write32(USB + USB_EP_IN_ENABLE, 3);
  reg_write32(USB + USB_BUFFER(2, 0), 0x13121110U);  // the IN data the host expects
  reg_write32(USB + USB_BUFFER(2, 1), 0x17161514U);
  reg_write32(USB + USB_CTRL, 1);  // connects the pull-up, which starts the host
}

// The IN endpoint is armed only after the host's bus reset: a link reset clears every rdy bit
// (USB rule, usbdev.sv), so armed before connecting the device would NAK every IN. The first
// packet received (the SETUP) comes after that reset.
static int usb_in_armed;
static void usb_arm_in_after_reset(void) {
  if (usb_in_armed || (reg_read32(USB + USB_STAT) & USB_STAT_RX_EMPTY)) return;
  reg_write32(USB + USB_CONFIG_IN(1), 2U | (8U << 8));
  reg_write32(USB + USB_CONFIG_IN(1), 2U | (8U << 8) | USB_CONFIG_RDY);
  usb_in_armed = 1;
}

// The host's SETUP (8 bytes from 0x40) and OUT (4 bytes from 0x60) arrived and its IN took the data.
static int usb_done(void) {
  reg_poll32(USB + USB_STAT, USB_STAT_RX_EMPTY, 0);
  usb_arm_in_after_reset();
  int ok = reg_poll32(USB + USB_STAT, USB_STAT_RX_EMPTY, 0);
  uint32_t rx = reg_read32(USB + USB_RX_FIFO);
  ok = ok && (rx & USB_RX_SETUP) && USB_RX_EP(rx) == 0 && USB_RX_SIZE(rx) == 8 &&
       mem_check8_words(USB + USB_BUFFER(USB_RX_BUFFER(rx), 0), 8, 0x40, 1);
  ok = ok && reg_poll32(USB + USB_STAT, USB_STAT_RX_EMPTY, 0);
  rx = reg_read32(USB + USB_RX_FIFO);
  ok = ok && !(rx & USB_RX_SETUP) && USB_RX_EP(rx) == 1 && USB_RX_SIZE(rx) == 4 &&
       mem_check8_words(USB + USB_BUFFER(USB_RX_BUFFER(rx), 0), 4, 0x60, 1);
  ok = ok && reg_poll32(USB + USB_IN_SENT, 1U << 1, 1U << 1);
  reg_write32(USB + USB_IN_SENT, 1U << 1);
  return ok;
}

int main(void) {
  adr_test_begin("ADR SoC concurrency test");
  if (board_mode(LB_ETH) != BOARD_VIP) {
    check("the VIP is the Ethernet link partner (UVM bench, no loopbacks)", 0);
    return adr_test_end();
  }

  // ---- Data, references, the debugger's word ----
  mem_fill8(DMA_SRC, COPY_LEN, 0x11, 7);
  mem_fill8(UNCACHED(DDR_SRC), COPY_LEN, 0x22, 7);
  mem_fill8(UNCACHED(SUM_AREA), SUM_LEN, 0x33, 5);
  const uint64_t sum_ref = checksum();
  reg_write64(UNCACHED(SBA_PROG_WORD), SBA_PROG_VALUE);
  reg_write64(UNCACHED(SBA_DONE_WORD), 0);

  // ---- Start everything that runs on its own ----
  usb_prepare();
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN);
  int ok_lock = reg_poll32(ETH + ETH_STATUS, ETH_ST_BLOCK_LOCK, ETH_ST_BLOCK_LOCK);
  ticking = 1;
  irq_enable_only(SRC_TIMER0);
  reg_write32(TIM + TIMER(0) + TIMER_COUNT, 0);
  reg_write32(TIM + TIMER(0) + TIMER_CMP, TICK);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, TIMER_CTRL_ENABLE);
  adr_tb_request(CONC_SBA_START);

  // ---- Rounds ----
  int ok_dma = 1, ok_eth = 1, ok_sum = 1;
  uint32_t rounds = 0, rounds_during_sba = 0;
  while (rounds < ROUNDS_MAX) {
    uint64_t dst0 = mem_fresh(COPY_LEN), dst2 = mem_fresh(COPY_LEN), rx = mem_fresh(1024);
    uint64_t dst1 = DDR_DST1 + 0x1000UL * rounds, dst3 = DDR_DST3 + 0x1000UL * rounds;
    uint8_t  seed = (uint8_t)(0x40 + rounds);
    usb_arm_in_after_reset();
    int sba_running = reg_read64(UNCACHED(SBA_DONE_WORD)) == 0;

    // Ethernet: a receive buffer, one frame out, and the VIP's frame in.
    mem_fill8(ETH_TX, ETH_LEN, seed, 7);
    reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
    reg_write32_pair(ETH + ETH_RX_ADDR_LO, rx);
    reg_write32(ETH + ETH_RX_SIZE, 1024);
    reg_write32(ETH + ETH_RX_START, 1);
    reg_write32_pair(ETH + ETH_TX_ADDR_LO, ETH_TX);
    reg_write32(ETH + ETH_TX_LEN, ETH_LEN);
    reg_write32(ETH + ETH_TX_START, 1);
    // DMA: all four channels at once
    dma_start(0, DMA_SRC, dst0);
    dma_start(1, DMA_SRC, dst1);
    dma_start(2, DDR_SRC, dst2);
    dma_start(3, DDR_SRC, dst3);
    (void)board_req(BRQ_ETH_SEND, (uint32_t)(seed ^ 0x80) | ETH_LEN << 8);
    // CPU: its own bus reads while the others run
    ok_sum &= checksum() == sum_ref;

    for (uint32_t ch = 0; ch < NUM_DMA_CHANNELS; ch++) ok_dma &= dma_finish(ch);
    ok_dma &= mem_same(DMA_SRC, UNCACHED(dst0), COPY_LEN) && mem_same(DMA_SRC, UNCACHED(dst1), COPY_LEN) &&
              mem_same(UNCACHED(DDR_SRC), UNCACHED(dst2), COPY_LEN) &&
              mem_same(UNCACHED(DDR_SRC), UNCACHED(dst3), COPY_LEN);

    int eth = reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE | ETH_ST_RX_DONE, ETH_ST_TX_DONE | ETH_ST_RX_DONE);
    uint32_t status = reg_read32(ETH + ETH_STATUS);
    eth = eth && !(status & (ETH_ST_TX_ERROR | ETH_ST_RX_ERROR | ETH_ST_BAD_FRAME));
    eth = eth && reg_read32(ETH + ETH_RX_LEN) == ETH_LEN && mem_check8(UNCACHED(rx), ETH_LEN, seed ^ 0x80, 7);
    uint32_t sent = board_req(BRQ_ETH_LAST_TX, seed | ETH_LEN << 8 | (rounds + 1) << 20);
    eth = eth && (sent & 0xFFFF) == (ETH_TX_SEEN | ETH_TX_FCS_OK | ETH_TX_DATA_OK) && (sent >> 16) == ETH_LEN;
    ok_eth &= eth;

    rounds++;
    if (sba_running) rounds_during_sba++;
    if (rounds >= 2 && reg_read64(UNCACHED(SBA_DONE_WORD)) != 0) break;
  }

  // ---- Results ----
  WAIT_FOR(reg_read64(UNCACHED(SBA_DONE_WORD)) != 0);
  uint64_t done = reg_read64(UNCACHED(SBA_DONE_WORD));
  int sba_writes_ok = 1;
  for (uint32_t i = 0; i < SBA_WORDS; i++) sba_writes_ok &= reg_read64(UNCACHED(SBA_AREA) + 8 * i) == sba_pattern(i);
  ticking = 0;
  irq_disable(SRC_TIMER0);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
  uint32_t ticks_seen = ticks;
  int ok_usb = usb_done();

  check("Ethernet: the receive side locks onto the blocks", ok_lock);
  check("DMA: 4 channels at once, SRAM and DDR, right in every round", ok_dma);
  check("Ethernet: a frame out and a frame in, right in every round", ok_eth);
  check("CPU: its checksum is right in every round", ok_sum);
  check("debugger: system bus writes and reads right under load", done == SBA_DONE_VALUE);
  check("debugger: its writes are in SRAM", sba_writes_ok);
  check("the debugger's traffic overlapped at least 2 rounds", rounds_during_sba >= 2);
  check("timer interrupts kept coming during the rounds", ticks_seen >= 2 * rounds);
  check("USB: SETUP and OUT arrive and the IN data is taken", ok_usb);
  tb_print_hex("rounds", rounds);
  tb_print_hex("rounds with the debugger", rounds_during_sba);
  tb_print_hex("timer interrupts", ticks_seen);
  reg_write32(ETH + ETH_CTRL, 0);
  return adr_test_end();
}
