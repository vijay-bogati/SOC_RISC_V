/***************************************************************
 Project name                  : ADR SoC
 File Name                     : eth.c
 Module/class Name             : main (test 'eth')
 Author                        : Vijay Bogati
 Description                   : Ethernet test. The testbench loops transmit back to receive at the SerDes interface
***************************************************************/

// ADR SoC - Ethernet test. The testbench loops transmit back to receive at the SerDes interface.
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

static void test_loopback(void) {
  check("registers start idle",
        (reg_read32(ETH + ETH_STATUS) & ETH_ST_CLEAR) == 0 && reg_read32(ETH + ETH_CTRL) == 0);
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
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  uint32_t status = reg_read32(ETH + ETH_STATUS);
  check("a frame loops back", (status & ETH_ST_TX_DONE) && (status & ETH_ST_RX_DONE));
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
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("an unaligned frame loops back",
        reg_read32(ETH + ETH_RX_LEN) == 100 && mem_check8(RX_VIEW + 0x400, 100, 0x22, 7));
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
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("a short frame is padded to 60 bytes",
        reg_read32(ETH + ETH_RX_LEN) == 60 && mem_check8(RX_VIEW, 20, 0x33, 7) &&
            mem_all8(RX_VIEW + 20, 40, 0));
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
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("a small buffer cuts the frame at its end",
        reg_read32(ETH + ETH_RX_LEN) == 64 && mem_check8(RX_VIEW, 64, 0x44, 7) &&
            mem_all8(RX_VIEW + 64, 16, 0xFF));
  reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE, ETH_ST_TX_DONE);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

static void test_receive_off(void) {
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN);
  mem_fill8(TX_AREA, 64, 0x55, 7);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 64);
  reg_write32(ETH + ETH_TX_START, 1);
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
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_ETH);
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN);
  check("receive done raises the interrupt", irq_count == 1 && irq_last_id == SRC_ETH);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

static void test_bus_errors(void) {
  // A transmit buffer that answers with a bus error.
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, UNMAPPED_ADDR);
  reg_write32(ETH + ETH_TX_LEN, 32);
  reg_write32(ETH + ETH_TX_START, 1);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_TX_DONE, ETH_ST_TX_DONE);
  reg_check_mask32("a bad transmit address reports an error", ETH + ETH_STATUS, ETH_ST_TX_ERROR,
                   ETH_ST_TX_ERROR);
  reg_check_mask32("the bus monitor records the read error", BMON + BMON_STATUS,
                   BMON_READ_ERROR_ETH, BMON_READ_ERROR_ETH);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);

  // That frame still goes out, carrying the bus's error data. Collect it, so it isn't taken
  // for the next frame. A driver must treat a transmit error as a frame sent with bad data.
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
  reg_write32(ETH + ETH_RX_SIZE, 1024);
  reg_write32(ETH + ETH_RX_START, 1);
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  reg_check_mask32("a frame sent after a bus error still arrives", ETH + ETH_STATUS,
                   ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);

  // A receive buffer that answers with a bus error.
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, UNMAPPED_ADDR);
  reg_write32(ETH + ETH_RX_SIZE, 256);
  reg_write32(ETH + ETH_RX_START, 1);
  mem_fill8(TX_AREA, 64, 0x77, 7);
  reg_write32_pair(ETH + ETH_TX_ADDR_LO, TX_AREA);
  reg_write32(ETH + ETH_TX_LEN, 64);
  reg_write32(ETH + ETH_TX_START, 1);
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
  reg_poll32(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE);
  check("it still works after errors",
        reg_read32(ETH + ETH_RX_LEN) == 64 && mem_check8(RX_VIEW, 64, 0x88, 7));
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
}

int main(void) {
  adr_test_begin("ADR SoC Ethernet test");
  test_loopback();
  test_short_frame();
  test_small_buffer();
  test_receive_off();
  test_interrupt();
  test_bus_errors();
  return adr_test_end();
}
