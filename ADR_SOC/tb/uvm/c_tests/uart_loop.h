/***************************************************************
 Project name                  : ADR SoC
 File Name                     : uart_loop.h
 Module/class Name             : UART1 loopback helpers
 Author                        : Vijay Bogati
 Description                   : UART1 internal loopback helpers and the line format check, shared by uart_modes and uart_formats_*
***************************************************************/
// UART1 in its internal loopback (MCR bit 4), so every line format can be checked without the
// agent, which decodes 8-bit characters only.
#ifndef UART_LOOP_H
#define UART_LOOP_H

#include "adr_lib.h"

#define U1 UART1_BASE
#define DIVISOR      2U
#define BIT_CLOCKS   (16U * DIVISOR)
#define LCR_STOP2    0x04U
#define LCR_STICK    0x20U
#define LCR_BREAK    0x40U
#define MCR_LOOP     0x10U
#define IIR_NONE     0x01U
#define IIR_RDA      0x04U
#define IIR_TIMEOUT  0x0CU
#define IIR_MODEM    0x00U
#define IER_MODEM    0x08U
#define FCR_TRIG_8   0x80U
#define FCR_TRIG_14  0xC0U

static uint32_t iir(void) { return reg_read32(U1 + UART_IIR) & UART_IIR_ID_MASK; }

static uint32_t iir_wait(void) {
  for (int i = 0; i < 2000; i++) {
    uint32_t id = iir();
    if (id != IIR_NONE) return id;
  }
  return IIR_NONE;
}

static void setup(uint32_t lcr, uint32_t fcr) {
  reg_write32(U1 + UART_IER, 0);
  reg_write32(U1 + UART_MCR, MCR_LOOP);
  reg_write32(U1 + UART_LCR, UART_LCR_DLAB);
  reg_write32(U1 + UART_DLL, DIVISOR);
  reg_write32(U1 + UART_DLM, 0);
  reg_write32(U1 + UART_LCR, lcr);
  reg_write32(U1 + UART_FCR, fcr);
  (void)reg_read32(U1 + UART_LSR);
}

static void wait_tx_idle(void) {
  reg_poll32(U1 + UART_LSR, UART_LSR_TX_IDLE, UART_LSR_TX_IDLE);
}

#define FIFO_ON (UART_FCR_FIFO_EN | UART_FCR_RX_RESET | UART_FCR_TX_RESET)

// Sends n characters in a burst, reads them back; returns the clocks until the transmitter is
// idle. *ok is cleared on a wrong character or an error bit. LSR is read through the poll, which
// clears the error bits, so they are collected on every read.
static uint64_t burst(uint32_t n, uint32_t mask, int *ok) {
  uint32_t lsr, errors = 0;
  uint64_t start = READ_CSR(mcycle);
  for (uint32_t i = 0; i < n; i++) reg_write32(U1 + UART_THR, (0x55 + 0x37 * i) & mask);
  uint64_t limit = start + 40000;
  do {
    lsr = reg_read32(U1 + UART_LSR);
    errors |= lsr & UART_LSR_ERRORS;
  } while (!(lsr & UART_LSR_TX_IDLE) && READ_CSR(mcycle) < limit);
  uint64_t clocks = READ_CSR(mcycle) - start;
  delay_loops(400);  // the last stop bit reaches the receiver
  for (uint32_t i = 0; i < n; i++) {
    lsr = reg_read32(U1 + UART_LSR);
    errors |= lsr & UART_LSR_ERRORS;
    if (!(lsr & UART_LSR_DATA_READY)) *ok = 0;
    if ((reg_read32(U1 + UART_RBR) & 0xFF) != ((0x55 + 0x37 * i) & mask)) *ok = 0;
  }
  if (errors) *ok = 0;
  return clocks;
}

#endif
