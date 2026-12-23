/***************************************************************
 Project name                  : ADR SoC
 File Name                     : eth.c
 Module/class Name             : main (test 'eth')
 Author                        : Vijay Bogati
 Description                   : Ethernet test. The testbench loops transmit back to receive at the SerDes interface
***************************************************************/

// ADR SoC - Ethernet test. With the Ethernet loopback the board loops transmit back to receive at
// the SerDes interface. On the UVM bench without it, the VIP is the link partner (board_mode in
// adr_lib.h): for each frame the chip sends, its driver sends the chip the same pattern, and its
// monitor checks the chip's frame (length, data and padding, FCS). Without either (Verilator,
// LOOPBACK=none) every check after the first is skipped.
// The CPU's data cache does not see what the MAC writes, so receive buffers are read uncached.
// Frames are byte patterns: byte i = seed + 7 * i (mem_fill8 / mem_check8).
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define ETH  ETH_BASE
#define BMON BMON_BASE
#define TX_AREA TEST_AREA_A
#define RX_AREA TEST_AREA_B
#define RX_VIEW UNCACHED(RX_AREA)

void adr_irq_clear(uint32_t id) {
  if (id == SRC_ETH) reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Board: loopback or VIP link partner
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
#define ETH_MODE board_mode(LB_ETH)
static uint32_t eth_frames;  // frames the chip has been told to send (VIP mode)

// The chip has just been told to send a frame of len bytes, byte i = seed + 7 * i. Looped back,
// it also arrives at the receive side; with the VIP, the driver sends the chip the same frame.
static void eth_feed(uint8_t seed, uint32_t len) {
  if (ETH_MODE == BOARD_VIP) {
    eth_frames++;
    (void)board_req(BRQ_ETH_SEND, seed | len << 8);
  }
}

// VIP mode: the chip's last frame reached the VIP monitor with a good FCS, the pattern, zero
// padding and wire_len bytes before the FCS. Looped back, the receive checks cover this.
static int eth_sent_ok(uint8_t seed, uint32_t len, uint32_t wire_len) {
  if (ETH_MODE != BOARD_VIP) return 1;
  uint32_t r = board_req(BRQ_ETH_LAST_TX, seed | len << 8 | eth_frames << 20);
  return (r & 0xFFFF) == (ETH_TX_SEEN | ETH_TX_FCS_OK | ETH_TX_DATA_OK) && (r >> 16) == wire_len;
}

static void test_loopback(void) {
  check("registers start idle",
        (reg_read32(ETH + ETH_STATUS) & ETH_ST_CLEAR) == 0 && reg_read32(ETH + ETH_CTRL) == 0);
  if (ETH_MODE == BOARD_NONE) {
    static const char *const names[] = {
        "the receive side locks onto the blocks", "a frame loops back", "no bus errors on a good frame",
        "the received length is right", "the received data is right", "status clears", "an unaligned frame loops back",
        "a short frame is padded to 60 bytes", "a small buffer cuts the frame at its end",
        "with receive off, nothing is received", "receive done raises the interrupt",
        "a bad transmit address reports an error and drops the frame",
        "the bus monitor records the read error", "a frame read with a bus error is not sent",
        "the next good frame arrives whole", "a good frame after the oversized one arrives whole",
        "the dropped flag clears", "an oversized frame is dropped, done, with no bus error",
        "an oversized frame is not sent", "a bad receive address reports an error",
        "the bus monitor records the write error", "it still works after errors"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) check_skip(names[i], "eth");
    return;
  }
  reg_poll32(ETH + ETH_STATUS, ETH_ST_BLOCK_LOCK, ETH_ST_BLOCK_LOCK);
  reg_check_mask32("the receive side locks onto the blocks", ETH + ETH_STATUS,
                   ETH_ST_BLOCK_LOCK | ETH_ST_HIGH_BER, ETH_ST_BLOCK_LOCK);
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN);

  mem_fill8(TX_AREA, 128, 0x11, 7);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
  reg_write32(ETH + ETH_RX_SIZE, 1024);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 128);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x11, 128);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  uint32_t status = reg_read32(ETH + ETH_STATUS);
  check("a frame loops back", (status & ETH_ST_TX_DONE) && (status & ETH_ST_RX_DONE) && eth_sent_ok(0x11, 128, 128));
  check("no bus errors on a good frame", !(status & (ETH_ST_TX_ERROR | ETH_ST_RX_ERROR)));
  reg_check32("the received length is right", ETH + ETH_RX_LEN, 128);
  check("the received data is right", mem_check8(RX_VIEW, 128, 0x11, 7));
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  reg_check_mask32("status clears", ETH + ETH_STATUS, ETH_ST_CLEAR, 0);

  // Bursts from an address that isn't aligned to the bus width.
  mem_fill8(TX_AREA + 3, 100, 0x22, 7);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA + 0x400);
  reg_write32(ETH + ETH_RX_SIZE, 1024);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA + 3);
  reg_write32(ETH + ETH_TX_LEN, 100);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x22, 100);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("an unaligned frame loops back",
        reg_read32(ETH + ETH_RX_LEN) == 100 && mem_check8(RX_VIEW + 0x400, 100, 0x22, 7) &&
            eth_sent_ok(0x22, 100, 100));
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

static void test_short_frame(void) {
  mem_fill8(TX_AREA, 20, 0x33, 7);
  mem_set8(RX_VIEW, 64, 0xFF);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
  reg_write32(ETH + ETH_RX_SIZE, 1024);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 20);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x33, 20);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("a short frame is padded to 60 bytes",
        reg_read32(ETH + ETH_RX_LEN) == 60 && mem_check8(RX_VIEW, 20, 0x33, 7) &&
            mem_all8(RX_VIEW + 20, 40, 0) && eth_sent_ok(0x33, 20, 60));
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

static void test_small_buffer(void) {
  mem_fill8(TX_AREA, 200, 0x44, 7);
  mem_set8(RX_VIEW, 80, 0xFF);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
  reg_write32(ETH + ETH_RX_SIZE, 64);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 200);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x44, 200);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("a small buffer cuts the frame at its end",
        reg_read32(ETH + ETH_RX_LEN) == 64 && mem_check8(RX_VIEW, 64, 0x44, 7) &&
            mem_all8(RX_VIEW + 64, 16, 0xFF) && eth_sent_ok(0x44, 200, 200));
  reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE, ETH_ST_TX_DONE);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

static void test_receive_off(void) {
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN);
  mem_fill8(TX_AREA, 64, 0x55, 7);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 64);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x55, 64);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE, ETH_ST_TX_DONE);
  delay_loops(2000);
  reg_check_mask32("with receive off, nothing is received", ETH + ETH_STATUS,
                   ETH_ST_RX_DONE | ETH_ST_RX_BUSY, 0);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN);
}

static void test_interrupt(void) {
  irq_enable_only(SRC_ETH);
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN | ETH_CTRL_RX_IRQ);
  mem_fill8(TX_AREA, 64, 0x66, 7);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
  reg_write32(ETH + ETH_RX_SIZE, 1024);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 64);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x66, 64);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_ETH);
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN);
  check("receive done raises the interrupt", irq_count == 1 && irq_last_id == SRC_ETH);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

// Looped back, with a receive armed: a good 64-byte frame must now arrive whole. This shows the
// receive side was live during a "not sent" check, so that check is not vacuous, and that no part
// of the dropped frame is left in the receive path.
static void loop_rx_live(uint8_t seed, const char *name) {
  mem_fill8(TX_AREA, 64, seed, 7);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 64);
  reg_write32(ETH + ETH_TX_START, 1);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check(name, (reg_read32(ETH + ETH_STATUS) & ETH_ST_RX_ERROR) == 0 &&
              reg_read32(ETH + ETH_RX_LEN) == 64 && mem_check8(RX_VIEW, 64, seed, 7));
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

static void test_bus_errors(void) {
  // A transmit buffer that answers with a bus error.
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, UNMAPPED_ADDR);
  reg_write32(ETH + ETH_TX_LEN, 32);
  reg_write32(ETH + ETH_TX_START, 1);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE, ETH_ST_TX_DONE);
  reg_check_mask32("a bad transmit address reports an error and drops the frame", ETH + ETH_STATUS,
                   ETH_ST_TX_ERROR | ETH_ST_TX_DROPPED, ETH_ST_TX_ERROR | ETH_ST_TX_DROPPED);
  reg_check_mask32("the bus monitor records the read error", BMON + BMON_STATUS,
                   BMON_READ_ERROR_ETH, BMON_READ_ERROR_ETH);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);

  // That frame is dropped, not sent (fix 69). Looped back, nothing arrives; with the VIP, the
  // frame numbers of the good frame at the end would be off by one if it had been sent.
  if (ETH_MODE == BOARD_LOOP) {
    reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
    reg_write32(ETH + ETH_RX_SIZE, 1024);
    reg_write32(ETH + ETH_RX_START, 1);
    delay_loops(4000);
    reg_check_mask32("a frame read with a bus error is not sent", ETH + ETH_STATUS, ETH_ST_RX_DONE, 0);
    loop_rx_live(0xA1, "the next good frame arrives whole");
  }
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  reg_check_mask32("the dropped flag clears", ETH + ETH_STATUS, ETH_ST_TX_DROPPED, 0);

  // A frame longer than the 4096-byte transmit FIFO is dropped too, and done waits for that
  // verdict (fixes 74 and 75). No bus error here.
  mem_fill8(TX_AREA, 4200, 0x99, 7);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  if (ETH_MODE == BOARD_LOOP) {  // armed, so "not sent" below is a real check
    reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
    reg_write32(ETH + ETH_RX_SIZE, 1024);
    reg_write32(ETH + ETH_RX_START, 1);
  }
  reg_write32(ETH + ETH_TX_LEN, 4200);
  reg_write32(ETH + ETH_TX_START, 1);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE, ETH_ST_TX_DONE);
  reg_check_mask32("an oversized frame is dropped, done, with no bus error", ETH + ETH_STATUS,
                   ETH_ST_TX_DONE | ETH_ST_TX_ERROR | ETH_ST_TX_DROPPED | ETH_ST_TX_BUSY,
                   ETH_ST_TX_DONE | ETH_ST_TX_DROPPED);
  if (ETH_MODE == BOARD_LOOP) {
    delay_loops(4000);
    reg_check_mask32("an oversized frame is not sent", ETH + ETH_STATUS, ETH_ST_RX_DONE, 0);
  }
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  if (ETH_MODE == BOARD_LOOP) loop_rx_live(0xA2, "a good frame after the oversized one arrives whole");

  // A receive buffer that answers with a bus error.
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, UNMAPPED_ADDR);
  reg_write32(ETH + ETH_RX_SIZE, 256);
  reg_write32(ETH + ETH_RX_START, 1);
  mem_fill8(TX_AREA, 64, 0x77, 7);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 64);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x77, 64);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  reg_check_mask32("a bad receive address reports an error", ETH + ETH_STATUS, ETH_ST_RX_ERROR,
                   ETH_ST_RX_ERROR);
  reg_check_mask32("the bus monitor records the write error", BMON + BMON_STATUS,
                   BMON_WRITE_ERROR_ETH, BMON_WRITE_ERROR_ETH);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);

  // It still works after errors.
  mem_fill8(TX_AREA, 64, 0x88, 7);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
  reg_write32(ETH + ETH_RX_SIZE, 1024);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 64);
  reg_write32(ETH + ETH_TX_START, 1);
  eth_feed(0x88, 64);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("it still works after errors",
        reg_read32(ETH + ETH_RX_LEN) == 64 && mem_check8(RX_VIEW, 64, 0x88, 7) && eth_sent_ok(0x88, 64, 64));
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

int main(void) {
  adr_test_begin("ADR SoC Ethernet test");
  test_loopback();
  if (ETH_MODE == BOARD_NONE) return adr_test_end();
  test_short_frame();
  test_small_buffer();
  test_receive_off();
  test_interrupt();
  test_bus_errors();
  return adr_test_end();
}
