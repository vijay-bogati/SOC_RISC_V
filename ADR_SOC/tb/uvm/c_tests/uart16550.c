/***************************************************************
 Project name                  : ADR SoC
 File Name                     : uart16550.c
 Module/class Name             : UVM C test
 Author                        : Vijay Bogati
 Description                   : UART 16550 conformance on UART1: receive trigger levels and the THRE interrupt rules
***************************************************************/

// UART1 with the UVM UART agent as the far end (BRQ_UART1_SEND). Checks, through IIR:
// - FIFO mode, trigger level 1: the first received character gives "receive data available"
//   at once, not only the character timeout (B24: the character in RHR counts);
// - trigger level 4: three characters do not, the fourth does;
// - THRE: set when ETBEI is enabled with THR empty, cleared by an IIR read that reports it
//   (B25), set again when THR empties after a write, and not cleared by an IIR read that
//   reports a higher-priority interrupt.
// - divisor 1 (limitation 11: the upstream baud generator could not divide by 1): bytes both
//   ways at clock / 16, checked by the agent's monitors and the UART1 scoreboard.

#include "adr_lib.h"

#define U1 UART1_BASE
#define IIR_NONE 0x01U
#define IIR_THRE 0x02U
#define IIR_RDA  0x04U
#define FCR_TRIGGER_4 0x40U

static uint32_t iir(void) { return reg_read32(U1 + UART_IIR) & UART_IIR_ID_MASK; }

// Polls IIR until it reports an interrupt; returns its ID, or IIR_NONE after the wait.
static uint32_t iir_wait(void) {
  for (int i = 0; i < 400; i++) {
    uint32_t id = iir();
    if (id != IIR_NONE) return id;
  }
  return IIR_NONE;
}

static void uart1_setup(uint32_t fcr) {
  reg_write32(U1 + UART_IER, 0);
  reg_write32(U1 + UART_LCR, UART_LCR_DLAB);
  reg_write32(U1 + UART_DLL, 0x02);
  reg_write32(U1 + UART_DLM, 0x00);
  reg_write32(U1 + UART_LCR, UART_LCR_8N1);
  reg_write32(U1 + UART_FCR, fcr | UART_FCR_FIFO_EN | UART_FCR_RX_RESET | UART_FCR_TX_RESET);
}

static void test_rx_trigger(void) {
  uart1_setup(0);  // trigger level 1
  reg_write32(U1 + UART_IER, UART_IER_RX_DATA);
  check_value("no interrupt with nothing received", iir(), IIR_NONE);
  (void)board_req(BRQ_UART1_SEND, 0x5A);
  check_value("trigger 1: the first character gives receive data available", iir_wait(), IIR_RDA);
  reg_check_mask32("the character reads back", U1 + UART_RBR, 0xFF, 0x5A);
  check_value("reading it clears the interrupt", iir(), IIR_NONE);

  uart1_setup(FCR_TRIGGER_4);
  reg_write32(U1 + UART_IER, UART_IER_RX_DATA);
  for (uint32_t b = 0; b < 3; b++) (void)board_req(BRQ_UART1_SEND, 0x30 + b);
  check("trigger 4: three characters give no receive data available", iir() != IIR_RDA);
  (void)board_req(BRQ_UART1_SEND, 0x33);
  check_value("trigger 4: the fourth character does", iir_wait(), IIR_RDA);
  int ok = 1;
  for (uint32_t b = 0; b < 4; b++) ok &= (reg_read32(U1 + UART_RBR) & 0xFF) == 0x30 + b;
  check("the four characters read back in order", ok);
  check_value("the FIFO is empty again: no interrupt", iir(), IIR_NONE);
  reg_write32(U1 + UART_IER, 0);
}

static void test_thre(void) {
  uart1_setup(0);
  check_value("no THRE interrupt while ETBEI is off", iir(), IIR_NONE);
  reg_write32(U1 + UART_IER, UART_IER_THRE);
  check_value("enabling ETBEI with THR empty raises THRE", iir_wait(), IIR_THRE);
  check_value("the IIR read that reported THRE cleared it", iir(), IIR_NONE);

  reg_write32(U1 + UART_THR, 'A');
  reg_poll32(U1 + UART_LSR, UART_LSR_TX_IDLE, UART_LSR_TX_IDLE);
  check_value("THR empty again after a write raises THRE", iir_wait(), IIR_THRE);
  reg_write32(U1 + UART_THR, 'B');  // a THR write clears it
  check("a THR write clears THRE", iir() != IIR_THRE);
  reg_poll32(U1 + UART_LSR, UART_LSR_TX_IDLE, UART_LSR_TX_IDLE);
  check_value("and it comes back when THR empties", iir_wait(), IIR_THRE);

  // THRE pending with receive data available: IIR reports the higher priority one, and that
  // read does not clear THRE. The IIR read above cleared THRE, so make it pending again without
  // reading IIR: send a byte and wait until THR is empty.
  reg_write32(U1 + UART_THR, 'C');
  reg_poll32(U1 + UART_LSR, UART_LSR_TX_IDLE, UART_LSR_TX_IDLE);
  reg_write32(U1 + UART_IER, UART_IER_THRE | UART_IER_RX_DATA);
  (void)board_req(BRQ_UART1_SEND, 0xA5);
  check_value("receive data available has priority over THRE", iir_wait(), IIR_RDA);
  (void)reg_read32(U1 + UART_RBR);
  check_value("THRE is still pending after the receive data is read", iir(), IIR_THRE);
  check_value("then its own IIR read clears it", iir(), IIR_NONE);
  reg_write32(U1 + UART_IER, 0);
}

static void test_divisor_one(void) {
  uart1_setup(0);
  uint32_t seen = board_req(BRQ_UART1_SEEN, 0);
  // The agent and scoreboard first, so the scoreboard never sees a THR write at a rate its
  // monitor does not decode (it would turn its transmit check off).
  check_value("the agent runs at 16 clocks per bit", board_req(BRQ_UART1_BIT_TIME, 16), 16);
  reg_write32(U1 + UART_LCR, UART_LCR_DLAB);
  reg_write32(U1 + UART_DLL, 0x01);
  reg_write32(U1 + UART_DLM, 0x00);
  reg_write32(U1 + UART_LCR, UART_LCR_8N1);
  reg_write32(U1 + UART_THR, 0x3C);
  reg_write32(U1 + UART_THR, 0xA7);
  reg_poll32(U1 + UART_LSR, UART_LSR_TX_IDLE, UART_LSR_TX_IDLE);
  check_value("divisor 1: the chip sends two bytes at clock / 16", board_req(BRQ_UART1_SEEN, 0) - seen, 2);
  (void)board_req(BRQ_UART1_SEND, 0x96);
  reg_poll32(U1 + UART_LSR, UART_LSR_DATA_READY, UART_LSR_DATA_READY);
  check("divisor 1: a byte received at clock / 16 has no error bits",
        (reg_read32(U1 + UART_LSR) & UART_LSR_ERRORS) == 0);
  reg_check_mask32("divisor 1: the received byte is right", U1 + UART_RBR, 0xFF, 0x96);
  uart1_setup(0);  // back to divisor 2
  check_value("the agent is back at 32 clocks per bit", board_req(BRQ_UART1_BIT_TIME, 32), 32);
}

int main(void) {
  adr_test_begin("ADR SoC UART 16550 conformance test");
  test_rx_trigger();
  test_thre();
  test_divisor_one();
  return adr_test_end();
}
