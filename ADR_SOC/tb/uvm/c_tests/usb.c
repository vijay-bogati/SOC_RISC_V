/***************************************************************
 Project name                  : ADR SoC
 File Name                     : usb.c
 Module/class Name             : main (test 'usb')
 Author                        : Vijay Bogati
 Description                   : USB device test, against the simple host model in the testbench
***************************************************************/

// ADR SoC - USB device test, against the simple host model in the testbench.
// The host resets the bus when the device connects, sends a start of frame, a SETUP to
// endpoint 0 and an OUT to endpoint 1, then polls endpoint 1 with IN tokens. It only ACKs IN
// data with the expected bytes and CRC, so the "sent" status proves the data was right.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define USB USB_BASE

// This interrupt follows the receive FIFO, so it is masked here.
void adr_irq_clear(uint32_t id) {
  if (id == SRC_USB) reg_write32(USB + USB_INTR_ENABLE, 0);
}

static void test_registers(void) {
  reg_check32("the device starts disabled", USB + USB_CTRL, 0);
  reg_write32(USB + USB_BUFFER(5, 3), 0xA5C3F00FU);
  reg_check32("the packet buffer reads back", USB + USB_BUFFER(5, 3), 0xA5C3F00FU);
}

static void test_connect(void) {
  reg_write32(USB + USB_AV_SETUP, 0);
  reg_write32(USB + USB_AV_OUT, 1);
  reg_write32(USB + USB_RX_EN_SETUP, 1U << 0);
  reg_write32(USB + USB_RX_EN_OUT, 1U << 1);
  reg_write32(USB + USB_EP_OUT_ENABLE, 3);
  reg_write32(USB + USB_EP_IN_ENABLE, 3);
  reg_write32(USB + USB_CTRL, 1);  // connects the pull-up, which starts the host
  reg_check_mask32("the bus is sensed", USB + USB_STAT, USB_STAT_SENSE, USB_STAT_SENSE);
  reg_poll32(USB + USB_STAT, 0x7FF, 0x123);
  reg_check_mask32("a start of frame updates the frame number", USB + USB_STAT, 0x7FF, 0x123);
}

// The host sends bytes first, first + 1, ...; a packet buffer holds 4 per 32-bit word, low
// byte first, and is read in words, as software would.
static void test_receive(void) {
  reg_poll32(USB + USB_STAT, USB_STAT_RX_EMPTY, 0);
  reg_check_mask32("a SETUP packet arrives", USB + USB_STAT, USB_STAT_RX_EMPTY, 0);

  irq_enable_only(SRC_USB);
  reg_write32(USB + USB_INTR_ENABLE, USB_INTR_PKT_RECEIVED);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_USB);
  check("a received packet raises the interrupt", irq_count == 1 && irq_last_id == SRC_USB);

  uint32_t rx = reg_read32(USB + USB_RX_FIFO);
  check("the SETUP is on endpoint 0 with 8 bytes",
        (rx & USB_RX_SETUP) && USB_RX_EP(rx) == 0 && USB_RX_SIZE(rx) == 8 && USB_RX_BUFFER(rx) == 0);
  check("the SETUP data is right", mem_check8_words(USB + USB_BUFFER(USB_RX_BUFFER(rx), 0), 8, 0x40, 1));

  reg_poll32(USB + USB_STAT, USB_STAT_RX_EMPTY, 0);
  rx = reg_read32(USB + USB_RX_FIFO);
  check("an OUT packet arrives on endpoint 1 with 4 bytes",
        !(rx & USB_RX_SETUP) && USB_RX_EP(rx) == 1 && USB_RX_SIZE(rx) == 4 && USB_RX_BUFFER(rx) == 1);
  check("the OUT data is right", mem_check8_words(USB + USB_BUFFER(USB_RX_BUFFER(rx), 0), 4, 0x60, 1));
}

static void test_in(void) {
  reg_write32(USB + USB_BUFFER(2, 0), 0x13121110U);
  reg_write32(USB + USB_BUFFER(2, 1), 0x17161514U);
  reg_write32(USB + USB_CONFIG_IN(1), 2U | (8U << 8));
  reg_write32(USB + USB_CONFIG_IN(1), 2U | (8U << 8) | USB_CONFIG_RDY);
  reg_poll32(USB + USB_IN_SENT, 1U << 1, 1U << 1);
  reg_check_mask32("the host accepts the IN data", USB + USB_IN_SENT, 1U << 1, 1U << 1);
  reg_write32(USB + USB_IN_SENT, 1U << 1);
  reg_check_mask32("the sent flag clears", USB + USB_IN_SENT, 1U << 1, 0);
}

int main(void) {
  adr_test_begin("ADR SoC USB test");
  test_registers();
  test_connect();
  test_receive();
  test_in();
  return adr_test_end();
}
