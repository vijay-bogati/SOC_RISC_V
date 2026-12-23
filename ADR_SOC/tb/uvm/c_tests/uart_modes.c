/***************************************************************
 Project name                  : ADR SoC
 File Name                     : uart_modes.c
 Module/class Name             : UART mode test
 Author                        : Vijay Bogati
 Description                   : UART1 registers, FIFO-off characters, trigger levels, modem status and break, in internal loopback
***************************************************************/
// UVM bench only (tb/uvm/c_tests). The line formats are in uart_formats_56 and uart_formats_78.
// - read-back of every register with DLAB 0 and 1 (bug B30);
// - characters of 5 to 8 bits with the FIFOs off;
// - receive trigger levels 8 and 14, and the character timeout interrupt below the level;
// - modem outputs looped to the modem inputs, their change bits and the modem interrupt;
// - break sent by the transmitter.
#include "uart_loop.h"

static void test_fifo_off(void) {
  static const char *const bits_name[4] = {"5 bits", "6 bits", "7 bits", "8 bits"};
  // FIFOs off: the holding register path masks the character itself.
  for (uint32_t w = 0; w < 4; w++) {
    int ok = 1;
    setup(w, 0);
    (void)burst(1, (1U << (w + 5)) - 1, &ok);
    check_parts(bits_name[w], "FIFO off", "data", ok);
  }
}

static void test_triggers(void) {
  static const uint32_t fcr[2] = {FCR_TRIG_8, FCR_TRIG_14};
  static const uint32_t level[2] = {8, 14};
  for (int t = 0; t < 2; t++) {
    setup(UART_LCR_8N1, FIFO_ON | fcr[t]);
    for (uint32_t i = 0; i < level[t] - 1; i++) reg_write32(U1 + UART_THR, 0x40 + i);
    wait_tx_idle();
    delay_loops(400);
    reg_write32(U1 + UART_IER, UART_IER_RX_DATA);
    check("below the trigger level: no receive data interrupt", iir() != IIR_RDA);
    check_value("below the level: the character timeout interrupt comes", iir_wait(), IIR_TIMEOUT);
    reg_write32(U1 + UART_THR, 0x40 + level[t] - 1);
    wait_tx_idle();
    delay_loops(400);
    check_value("at the trigger level: receive data interrupt", iir(), IIR_RDA);
    int ok = 1;
    for (uint32_t i = 0; i < level[t]; i++) ok &= (reg_read32(U1 + UART_RBR) & 0xFF) == 0x40 + i;
    check("the characters read back in order", ok);
    check_value("FIFO empty: no interrupt", iir(), IIR_NONE);
  }
}

static void test_modem(void) {
  setup(UART_LCR_8N1, FIFO_ON);
  (void)reg_read32(U1 + UART_MSR);  // drop old change bits
  reg_write32(U1 + UART_IER, IER_MODEM);
  check_value("modem: no interrupt without a change", iir(), IIR_NONE);
  // MCR DTR, RTS, OUT1, OUT2 loop to MSR DSR, CTS, RI, DCD.
  static const uint32_t out[4] = {0x1, 0x2, 0x4, 0x8};
  static const uint32_t in[4]  = {0x20, 0x10, 0x40, 0x80};
  for (int i = 0; i < 4; i++) {
    reg_write32(U1 + UART_MCR, MCR_LOOP | out[i]);
    delay_loops(20);
    if (i != 2) check_value("modem: the change raises the interrupt", iir_wait(), IIR_MODEM);
    check_value("modem: the output arrives on its input", reg_read32(U1 + UART_MSR) & 0xF0, in[i]);
    reg_write32(U1 + UART_MCR, MCR_LOOP);
    delay_loops(20);
    uint32_t msr = reg_read32(U1 + UART_MSR);
    check_value("modem: the input goes off and its change bit is set", msr & (0xF0 | in[i] >> 4), in[i] >> 4);
    check_value("modem: reading MSR clears the change bits", reg_read32(U1 + UART_MSR) & 0x0F, 0);
    check_value("modem: reading MSR clears the interrupt", iir(), IIR_NONE);
  }
  reg_write32(U1 + UART_IER, 0);
}

static void test_break(void) {
  setup(UART_LCR_8N1, FIFO_ON);
  reg_write32(U1 + UART_IER, UART_IER_LINE);
  reg_write32(U1 + UART_LCR, UART_LCR_8N1 | LCR_BREAK);
  check_value("break: line status interrupt", iir_wait(), UART_IIR_LINE);
  check("break: LSR shows it", (reg_read32(U1 + UART_LSR) & UART_LSR_BREAK) != 0);
  reg_write32(U1 + UART_LCR, UART_LCR_8N1);
  delay_loops(400);
  setup(UART_LCR_8N1, FIFO_ON);
  int ok = 1;
  (void)burst(3, 0xFF, &ok);
  check("break: characters are right again after it", ok);
}

static void test_registers(void) {
  setup(UART_LCR_8N1, FIFO_ON);
  wait_tx_idle();
  reg_write32(U1 + UART_IER, 0x0F);
  check_value("IER reads back", reg_read32(U1 + UART_IER) & 0xFF, 0x0F);
  reg_write32(U1 + UART_IER, 0);
  check_value("LCR reads back", reg_read32(U1 + UART_LCR) & 0xFF, UART_LCR_8N1);
  check_value("MCR reads back", reg_read32(U1 + UART_MCR) & 0xFF, MCR_LOOP);
  check_value("the scratch register is not there: reads 0", reg_read32(U1 + UART_SCR) & 0xFF, 0);
  // With DLAB set: the divisor, and the registers that stay visible.
  reg_write32(U1 + UART_LCR, UART_LCR_DLAB | UART_LCR_8N1);
  reg_write32(U1 + UART_DLL, 0xA5);
  reg_write32(U1 + UART_DLM, 0x5A);
  check_value("DLL reads back", reg_read32(U1 + UART_DLL) & 0xFF, 0xA5);
  check_value("DLM reads back", reg_read32(U1 + UART_DLM) & 0xFF, 0x5A);
  reg_write32(U1 + UART_DLL, DIVISOR);
  reg_write32(U1 + UART_DLM, 0);
  reg_write32(U1 + UART_FCR, FIFO_ON);
  reg_write32(U1 + UART_MCR, MCR_LOOP | 0x3);
  check_value("DLAB: MCR reads back", reg_read32(U1 + UART_MCR) & 0xFF, MCR_LOOP | 0x3);
  check_value("DLAB: LCR reads back", reg_read32(U1 + UART_LCR) & 0xFF, UART_LCR_DLAB | UART_LCR_8N1);
  check_value("DLAB: IIR shows the FIFOs on", reg_read32(U1 + UART_IIR) & 0xC0, 0xC0);
  check("DLAB: LSR shows the transmitter empty", (reg_read32(U1 + UART_LSR) & UART_LSR_TX_IDLE) != 0);
  check_value("DLAB: MSR shows DSR and CTS", reg_read32(U1 + UART_MSR) & 0xF0, 0x30);
  check_value("DLAB: the scratch offset reads 0", reg_read32(U1 + UART_SCR) & 0xFF, 0);
  setup(UART_LCR_8N1, FIFO_ON);
}

int main(void) {
  adr_test_begin("ADR SoC UART mode test");
  test_registers();
  test_fifo_off();
  test_triggers();
  test_modem();
  test_break();
  reg_write32(U1 + UART_MCR, 0);
  return adr_test_end();
}
