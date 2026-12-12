/***************************************************************
 Project name                  : ADR SoC
 File Name                     : i2c.c
 Module/class Name             : main (test 'i2c')
 Author                        : Vijay Bogati
 Description                   : I2C-only test: the I2C part of uart_i2c, to check the I2C block quickly
***************************************************************/

// ADR SoC - I2C-only test: the I2C part of uart_i2c, to check the I2C block quickly.
// Checks reset values, write and read-back of the I2C registers, one transfer to the testbench
// device at address 0x50, the interrupt registers, and that the interrupt reaches the CPU
// through PLIC source 23. Keep it in step with the I2C part of uart_i2c.c.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
// It also shows the bench print, tb_print / tb_print_hex, after the first transfer.

#include "adr_lib.h"

#define I2C I2C_BASE

// The I2C source is level-triggered, so its events are cleared before the claim completes.
static volatile uint32_t irq_events;

void adr_irq_clear(uint32_t id) {
  if (id == SRC_I2C) {
    irq_events = reg_read32(I2C + I2C_IRQ_STATUS);
    reg_write32(I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE | I2C_IRQ_MISS_ACK);
  }
}

static void test_i2c(void) {
  // Reset values: idle, all FIFOs empty, prescale at its default of 1.
  reg_check32("I2C STATUS reset value: idle, FIFOs empty", I2C + I2C_STATUS, I2C_STATUS_IDLE);
  reg_check32("I2C PRESCALE reset value is 1", I2C + I2C_PRESCALE, 0x0001);
  reg_check32("I2C DATA reads 0 when nothing was received", I2C + I2C_DATA, 0);

  // PRESCALE is 16 bits wide: each pattern reads back, and the upper half reads 0.
  static const uint32_t prescale_patterns[] = {0xFFFF, 0xA55A, 0x5AA5, 0x0001, 0x8000};
  reg_rw_check32("I2C PRESCALE writes and reads back", I2C + I2C_PRESCALE, prescale_patterns, 5,
                 0xFFFFFFFF);
  reg_write32(I2C + I2C_PRESCALE, 0xFFFFFFFF);
  reg_check32("I2C PRESCALE upper 16 bits read 0", I2C + I2C_PRESCALE, 0xFFFF);

  // STATUS is read-only apart from write-1-to-clear flags, which are all clear here.
  reg_write32(I2C + I2C_STATUS, 0xFFFFFFFF);
  reg_check32("I2C STATUS unchanged by a write", I2C + I2C_STATUS, I2C_STATUS_IDLE);

  // One write and read-back through the bus, with a fast prescale.
  reg_write32(I2C + I2C_PRESCALE, 8);
  reg_write32(I2C + I2C_DATA, 0xC3 | I2C_DATA_LAST);
  reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | I2C_CMD_START | I2C_CMD_WRITE | I2C_CMD_STOP);
  int ok = reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
  reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | I2C_CMD_START | I2C_CMD_READ | I2C_CMD_STOP);
  ok = ok && reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
  uint32_t data = 0;
  for (int i = 0; i < 1000 && !(data & I2C_DATA_VALID); i++) data = reg_read32(I2C + I2C_DATA);
  check("I2C device at 0x50 returns the byte written",
        ok && (data & I2C_DATA_VALID) && (data & 0xFF) == 0xC3);
  // Example of the bench print (tb_print): straight into the simulation log, not over the UART.
  tb_print("I2C sanity: one byte written to and read back from the device at 0x50");
  tb_print_hex("I2C DATA register read back", data);
  reg_check_mask32("I2C no missed ACK on the transfer", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK, 0);
  reg_check32("I2C STATUS back to idle after the transfer", I2C + I2C_STATUS, I2C_STATUS_IDLE);
  reg_check32("I2C DATA reads 0 once the byte is taken", I2C + I2C_DATA, 0);
}

static void test_i2c_irq(void) {
  // Register access.
  reg_check32("I2C IRQ_ENABLE reset value is 0", I2C + I2C_IRQ_ENABLE, 0);
  static const uint32_t enable_patterns[] = {0xF, 0x5, 0xA, 0x1, 0x0};
  reg_rw_check32("I2C IRQ_ENABLE writes and reads back", I2C + I2C_IRQ_ENABLE, enable_patterns, 5,
                 0xFFFFFFFF);
  reg_write32(I2C + I2C_IRQ_ENABLE, 0xFFFFFFFF);
  reg_check32("I2C IRQ_ENABLE upper bits read 0", I2C + I2C_IRQ_ENABLE, 0xF);
  reg_write32(I2C + I2C_IRQ_ENABLE, 0);

  // The transfer in test_i2c left DONE set. Write 1 clears it; writing 0 does not.
  reg_check32("I2C IRQ_STATUS shows DONE after a transfer", I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE);
  reg_write32(I2C + I2C_IRQ_STATUS, 0);
  reg_check32("I2C IRQ_STATUS DONE kept on a write of 0", I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE);
  reg_write32(I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE);
  reg_check32("I2C IRQ_STATUS DONE cleared by a write of 1", I2C + I2C_IRQ_STATUS, 0);

  // RX_READY follows the read queue, and DONE comes with it.
  reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | I2C_CMD_START | I2C_CMD_READ | I2C_CMD_STOP);
  reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
  reg_poll32(I2C + I2C_IRQ_STATUS, I2C_IRQ_RX_READY, I2C_IRQ_RX_READY);
  reg_check32("I2C IRQ_STATUS shows RX_READY and DONE after a read", I2C + I2C_IRQ_STATUS,
              I2C_IRQ_RX_READY | I2C_IRQ_DONE);
  (void)reg_read32(I2C + I2C_DATA);
  reg_write32(I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE);
  reg_check32("I2C IRQ_STATUS clear once the byte is read", I2C + I2C_IRQ_STATUS, 0);

  // No interrupt while all events are disabled. The IRQ_ENABLE checks above enabled DONE while
  // DONE was set, so the line went high and the PLIC holds source 23 pending, even though it was
  // not enabled then. Claim and complete it before enabling interrupts.
  irq_enable_only(SRC_I2C);
  reg_write32(I2C + I2C_DATA, 0x11 | I2C_DATA_LAST);
  reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | I2C_CMD_START | I2C_CMD_WRITE | I2C_CMD_STOP);
  reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
  delay_loops(2000);
  CLEAR_CSR(mstatus, MSTATUS_MIE);
  check("I2C no interrupt while IRQ_ENABLE is 0", irq_count == 0);
  reg_write32(I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE);

  // Each enabled event reaches the CPU on PLIC source 23. A write to an absent device gives two
  // MISS_ACK events (the unmodified i2c_master still sends the data byte after the address is
  // not acknowledged, and each missed ACK raises the interrupt again), so that case accepts more
  // than one interrupt.
  static const struct { const char *name; uint32_t enable; uint32_t device; int exact; } cases[] = {
      {"I2C DONE interrupt reaches the CPU on source 23", I2C_IRQ_DONE, I2C_DEVICE, 1},
      {"I2C MISS_ACK interrupt reaches the CPU on source 23", I2C_IRQ_MISS_ACK, I2C_NO_DEVICE, 0},
  };
  for (int c = 0; c < 2; c++) {
    irq_count = 0;
    irq_last_id = 0;
    irq_events = 0;
    reg_write32(I2C + I2C_IRQ_ENABLE, cases[c].enable);
    SET_CSR(mie, 1UL << IRQ_M_EXT);
    SET_CSR(mstatus, MSTATUS_MIE);
    reg_write32(I2C + I2C_DATA, 0x3C | I2C_DATA_LAST);
    reg_write32(I2C + I2C_COMMAND, cases[c].device | I2C_CMD_START | I2C_CMD_WRITE | I2C_CMD_STOP);
    WAIT_FOR(irq_count != 0);
    reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
    CLEAR_CSR(mstatus, MSTATUS_MIE);
    CLEAR_CSR(mie, 1UL << IRQ_M_EXT);
    reg_write32(I2C + I2C_IRQ_ENABLE, 0);
    int count_ok = cases[c].exact ? (irq_count == 1) : (irq_count >= 1);
    check(cases[c].name, count_ok && irq_last_id == SRC_I2C && (irq_events & cases[c].enable));
  }
  reg_check_mask32("I2C STATUS miss_ack cleared through IRQ_STATUS", I2C + I2C_STATUS,
                   I2C_STATUS_MISS_ACK, 0);
  reg_write32(I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE);
  reg_check32("I2C IRQ_STATUS clear at the end", I2C + I2C_IRQ_STATUS, 0);
  irq_disable(SRC_I2C);
}

int main(void) {
  adr_test_begin("ADR SoC I2C test");
  test_i2c();
  test_i2c_irq();
  return adr_test_end();
}
