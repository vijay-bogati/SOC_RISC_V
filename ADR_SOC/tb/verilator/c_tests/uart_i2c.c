/***************************************************************
 Project name                  : ADR SoC
 File Name                     : uart_i2c.c
 Module/class Name             : main (test 'uart_i2c')
 Author                        : Vijay Bogati
 Description                   : Register sanity test for the UARTs and I2C
***************************************************************/

// ADR SoC - register sanity test for the UARTs and I2C: write each writable register,
// read it back, and check reset values and read-only behaviour. Also checks the I2C
// interrupt registers and that the interrupt reaches the CPU through PLIC source 23.
// UART0 carries the test output, so it only gets checks that leave its baud rate and line
// format unchanged. UART1 and I2C get full write and read-back of their registers, and one
// I2C transfer to the testbench device at address 0x50 proves the registers drive the bus.
// The I2C part is the same as i2c.c; keep the two in step.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define U0  UART0_BASE
#define U1  UART1_BASE
#define I2C I2C_BASE

// The I2C source is level-triggered, so its events are cleared before the claim completes.
static volatile uint32_t irq_events;

void adr_irq_clear(uint32_t id) {
  if (id == SRC_I2C) {
    irq_events = reg_read32(I2C + I2C_IRQ_STATUS);
    reg_write32(I2C + I2C_IRQ_STATUS, I2C_IRQ_DONE | I2C_IRQ_MISS_ACK);
  }
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// UART0: the console. Its divisor and line format must stay as adr_test_begin set them.
// The UART registers are 8 bits wide, so only the low byte is compared.
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_uart0(void) {
  static const uint32_t ier_patterns[] = {0x05, 0x0A, 0x00};

  reg_check_mask32("UART0 LCR reads back 8N1 as set at start", U0 + UART_LCR, 0xFF, 0x03);
  reg_rw_check32("UART0 IER writes and reads back", U0 + UART_IER, ier_patterns, 3, 0xFF);

  // Let the last character leave before opening the divisor latch, then read it unchanged.
  console_flush();
  reg_write32(U0 + UART_LCR, UART_LCR_8N1 | UART_LCR_DLAB);
  uint32_t dll = reg_read32(U0 + UART_DLL) & 0xFF;
  uint32_t dlm = reg_read32(U0 + UART_DLM) & 0xFF;
  reg_write32(U0 + UART_LCR, UART_LCR_8N1);
  check_value("UART0 divisor low byte reads 2", dll, 0x02);
  check_value("UART0 divisor high byte reads 0", dlm, 0x00);
  reg_check_mask32("UART0 LCR back to 8N1 after the divisor read", U0 + UART_LCR, 0xFF, 0x03);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// UART1: nothing depends on it here, so every writable register is exercised.
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_uart1(void) {
  // Bit 6 (break) and bit 7 (divisor latch) are left out of the LCR patterns:
  // break drives the loopback line low, and bit 7 changes the register decode.
  static const uint32_t lcr_patterns[] = {0x00, 0x3F, 0x15, 0x2A, 0x03};
  static const uint32_t ier_patterns[] = {0x01, 0x02, 0x04, 0x08, 0x0F, 0x00};
  // Bit 4 is internal loopback, left out so the testbench loopback stays in use.
  static const uint32_t mcr_patterns[] = {0x01, 0x02, 0x04, 0x08, 0x0F, 0x00};
  static const uint32_t div_patterns[] = {0xFF, 0xA5, 0x5A, 0x01, 0x00};

  reg_rw_check32("UART1 LCR writes and reads back", U1 + UART_LCR, lcr_patterns, 5, 0xFF);
  reg_rw_check32("UART1 IER writes and reads back", U1 + UART_IER, ier_patterns, 6, 0xFF);
  reg_rw_check32("UART1 MCR writes and reads back", U1 + UART_MCR, mcr_patterns, 6, 0xFF);

  reg_write32(U1 + UART_LCR, UART_LCR_8N1 | UART_LCR_DLAB);
  // Unlike a 16550, this UART decodes only DLL and DLM for reads while the divisor latch is
  // open: an LCR read takes its unmapped-register branch and returns 0.
  uint64_t traps_before = trap_count;
  uint32_t lcr_open = reg_read32(U1 + UART_LCR) & 0xFF;
  uint64_t lcr_traps = trap_count - traps_before;
  check_value("UART1 LCR reads 0 with the divisor latch open (not decoded)", lcr_open, 0x00);
  uart_puts("        traps on that read: ");
  uart_puthex(lcr_traps);
  uart_puts("\n");
  reg_rw_check32("UART1 divisor low byte writes and reads back", U1 + UART_DLL, div_patterns, 5, 0xFF);
  reg_rw_check32("UART1 divisor high byte writes and reads back", U1 + UART_DLM, div_patterns, 5, 0xFF);
  // The two divisor bytes are separate registers.
  reg_write32(U1 + UART_DLL, 0x02);
  reg_write32(U1 + UART_DLM, 0x7E);
  uint32_t dll = reg_read32(U1 + UART_DLL) & 0xFF;
  uint32_t dlm = reg_read32(U1 + UART_DLM) & 0xFF;
  check("UART1 divisor bytes hold separate values", dll == 0x02 && dlm == 0x7E);
  reg_write32(U1 + UART_DLM, 0x00);
  reg_write32(U1 + UART_LCR, UART_LCR_8N1);
  reg_check_mask32("UART1 LCR reads back with the divisor latch closed", U1 + UART_LCR, 0xFF, 0x03);

  // This UART has no scratch register: writes are ignored and reads return 0.
  reg_write32(U1 + UART_SCR, 0xA5);
  reg_check_mask32("UART1 scratch register reads 0", U1 + UART_SCR, 0xFF, 0x00);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// I2C
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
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
  adr_test_begin("ADR SoC UART and I2C register test");
  test_uart0();
  test_uart1();
  test_i2c();
  test_i2c_irq();
  return adr_test_end();
}
