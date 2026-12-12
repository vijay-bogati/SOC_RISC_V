/***************************************************************
 Project name                  : ADR SoC
 File Name                     : periph.c
 Module/class Name             : main (test 'periph')
 Author                        : Vijay Bogati
 Description                   : Peripheral test: UART1, GPIO and timer, with their PLIC interrupts
***************************************************************/

// ADR SoC - peripheral test: UART1, GPIO and timer, with their PLIC interrupts,
// plus priority between PLIC sources. The testbench provides two loopbacks:
// UART1 transmit to receive, and GPIO pins 0-7 to pins 8-15 when driven as outputs.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define U1    UART1_BASE
#define GPIO  GPIO_BASE
#define TIM   TIMER_BASE
#define PLIC  PLIC_BASE
#define LOOP_OUT_PIN 0  // driven by software
#define LOOP_IN_PIN  8  // receives the same level
#define SETTLE 200      // delay loops for a pin change to reach the input register

static volatile uint32_t last_uart_byte;

// Removes the cause, so the claim can complete.
void adr_irq_clear(uint32_t id) {
  if (id == SRC_UART1) {
    last_uart_byte = reg_read32(U1 + UART_RBR);  // reading the receive register removes the source
  } else if (id == SRC_GPIO) {
    (void)reg_read32(GPIO + GPIO_INT_STAT);
  } else if (id >= SRC_TIMER0 && id < SRC_TIMER0 + NUM_TIMERS) {
    reg_write32(TIM + TIMER(id - SRC_TIMER0) + TIMER_CTRL, 0);
  }
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// UART1
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_uart1(void) {
  static const uint8_t pattern[8] = {0x55, 0xAA, 0x00, 0xFF, 0x01, 0x80, 0x7E, 0x41};
  reg_write32(U1 + UART_IER, 0x00);
  reg_write32(U1 + UART_LCR, UART_LCR_DLAB);
  reg_write32(U1 + UART_DLL, 0x02);
  reg_write32(U1 + UART_DLM, 0x00);
  reg_write32(U1 + UART_LCR, UART_LCR_8N1);
  reg_write32(U1 + UART_FCR, 0x07);

  int ok = 1;
  for (int i = 0; i < 8; i++) {
    reg_write32(U1 + UART_THR, pattern[i]);
    ok &= reg_poll32(U1 + UART_LSR, UART_LSR_DATA_READY, UART_LSR_DATA_READY) &&
          (reg_read32(U1 + UART_RBR) & 0xFF) == pattern[i];
  }
  check("UART1 receives each byte it sends", ok);

  // Several bytes queued at once must come back in order.
  for (int i = 0; i < 8; i++) reg_write32(U1 + UART_THR, pattern[i]);
  ok = 1;
  for (int i = 0; i < 8; i++) {
    ok &= reg_poll32(U1 + UART_LSR, UART_LSR_DATA_READY, UART_LSR_DATA_READY) &&
          (reg_read32(U1 + UART_RBR) & 0xFF) == pattern[i];
  }
  check("UART1 FIFOs keep bytes in order", ok);
  reg_check_mask32("UART1 receive FIFO empties", U1 + UART_LSR, UART_LSR_DATA_READY, 0);

  irq_enable_only(SRC_UART1);
  reg_write32(U1 + UART_IER, UART_IER_RX_DATA);
  reg_write32(U1 + UART_THR, 0x5A);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_UART1);
  reg_write32(U1 + UART_IER, 0);
  check("UART1 receive interrupt taken", irq_count == 1);
  check("UART1 interrupt uses its PLIC source", irq_last_id == SRC_UART1);
  check_value("UART1 handler read the byte", last_uart_byte, 0x5A);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// GPIO
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_gpio_io(void) {
  reg_write32(GPIO + GPIO_EN, 0xFFFF);
  reg_write32(GPIO + GPIO_INT_EN, 0);
  reg_write32(GPIO + GPIO_DIR, 0x0000);
  reg_write32(GPIO + GPIO_OUT, 0x00A5);
  delay_loops(SETTLE);
  reg_check32("GPIO output register reads back", GPIO + GPIO_OUT, 0x00A5);
  reg_check_mask32("pins set as inputs do not drive", GPIO + GPIO_IN, 0xFF00, 0);

  reg_write32(GPIO + GPIO_DIR, 0x00FF);
  delay_loops(SETTLE);
  reg_check32("GPIO direction reads back", GPIO + GPIO_DIR, 0x00FF);
  reg_check_mask32("output value reaches the input pins", GPIO + GPIO_IN, 0xFF00, 0xA500);

  reg_write32(GPIO + GPIO_OUT, 0x005A);
  delay_loops(SETTLE);
  reg_check_mask32("a new output value reaches the input pins", GPIO + GPIO_IN, 0xFF00, 0x5A00);

  reg_write32(GPIO + GPIO_OUT, 0);
  reg_write32(GPIO + GPIO_SET, 0x0003);
  reg_check32("set register sets only named pins", GPIO + GPIO_OUT, 0x0003);
  reg_write32(GPIO + GPIO_CLR, 0x0001);
  reg_check32("clear register clears only named pins", GPIO + GPIO_OUT, 0x0002);
  reg_write32(GPIO + GPIO_OUT, 0);
  delay_loops(SETTLE);
}

static void test_gpio_interrupts(void) {
  reg_write32(GPIO + GPIO_EN, 0xFFFF);
  reg_write32(GPIO + GPIO_DIR, 0x00FF);

  // Each case: interrupt type on the loop input pin, the level before and after, and the
  // number of interrupts expected for that change.
  static const struct { const char *name; uint32_t type; int first, second; uint32_t events; } cases[] = {
      {"rising-edge mode fires on a rise", GPIO_TYPE_RISE, 0, 1, 1},
      {"rising-edge mode ignores a fall", GPIO_TYPE_RISE, 1, 0, 0},
      {"falling-edge mode fires on a fall", GPIO_TYPE_FALL, 1, 0, 1},
      {"falling-edge mode ignores a rise", GPIO_TYPE_FALL, 0, 1, 0},
      {"both-edge mode fires on a rise", GPIO_TYPE_BOTH, 0, 1, 1},
      {"both-edge mode fires on a fall", GPIO_TYPE_BOTH, 1, 0, 1},
  };
  for (int c = 0; c < 6; c++) {
    reg_write32(GPIO + (cases[c].first ? GPIO_SET : GPIO_CLR), 1U << LOOP_OUT_PIN);
    delay_loops(SETTLE);
    (void)reg_read32(GPIO + GPIO_INT_STAT);
    reg_write32(GPIO + GPIO_INT_TYPE, cases[c].type << (2 * LOOP_IN_PIN));
    reg_write32(GPIO + GPIO_INT_EN, 1U << LOOP_IN_PIN);

    irq_enable_only(SRC_GPIO);
    reg_write32(GPIO + (cases[c].second ? GPIO_SET : GPIO_CLR), 1U << LOOP_OUT_PIN);
    WAIT_FOR(irq_count != 0 || cases[c].events == 0);
    delay_loops(SETTLE);
    irq_disable(SRC_GPIO);
    reg_write32(GPIO + GPIO_INT_EN, 0);
    (void)reg_read32(GPIO + GPIO_INT_STAT);
    check(cases[c].name, irq_count == cases[c].events &&
                             (cases[c].events == 0 || irq_last_id == SRC_GPIO));
  }

  // The status register records the pin and clears when read.
  reg_write32(GPIO + GPIO_CLR, 1U << LOOP_OUT_PIN);
  delay_loops(SETTLE);
  reg_write32(GPIO + GPIO_INT_TYPE, GPIO_TYPE_RISE << (2 * LOOP_IN_PIN));
  reg_write32(GPIO + GPIO_INT_EN, 1U << LOOP_IN_PIN);
  reg_write32(GPIO + GPIO_SET, 1U << LOOP_OUT_PIN);
  delay_loops(SETTLE);
  reg_check32("status register names the pin", GPIO + GPIO_INT_STAT, 1U << LOOP_IN_PIN);
  reg_check32("reading status clears it", GPIO + GPIO_INT_STAT, 0);
  reg_write32(GPIO + GPIO_INT_EN, 0);
  reg_write32(GPIO + GPIO_CLR, 1U << LOOP_OUT_PIN);
  delay_loops(SETTLE);

  // A pulse left in the PLIC by the status test must not leak into later tests.
  reg_write32(PLIC + PLIC_PRIORITY(SRC_GPIO), 1);
  reg_write32(PLIC + PLIC_ENABLE(CTX_M), 1U << SRC_GPIO);
  irq_drop_pending(CTX_M);
  reg_write32(PLIC + PLIC_ENABLE(CTX_M), 0);
  reg_write32(PLIC + PLIC_PRIORITY(SRC_GPIO), 0);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Timer
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_timer_counting(void) {
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
  reg_write32(TIM + TIMER(0) + TIMER_COUNT, 0);
  delay_loops(SETTLE);
  reg_check32("stopped timer does not count", TIM + TIMER(0) + TIMER_COUNT, 0);

  reg_write32(TIM + TIMER(0) + TIMER_COUNT, 0);
  reg_write32(TIM + TIMER(1) + TIMER_COUNT, 0);
  reg_write32(TIM + TIMER(0) + TIMER_CMP, 0);
  reg_write32(TIM + TIMER(1) + TIMER_CMP, 0);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, TIMER_CTRL_ENABLE);
  reg_write32(TIM + TIMER(1) + TIMER_CTRL, TIMER_CTRL_ENABLE | TIMER_CTRL_PRESCALE(3));
  delay_loops(2 * SETTLE);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
  reg_write32(TIM + TIMER(1) + TIMER_CTRL, 0);
  uint32_t fast = reg_read32(TIM + TIMER(0) + TIMER_COUNT);
  uint32_t slow = reg_read32(TIM + TIMER(1) + TIMER_COUNT);
  check("enabled timer counts", fast > 100);
  check("prescaler slows the count", slow > 0 && slow * 3 < fast);

  reg_write32(TIM + TIMER(2) + TIMER_CMP, 0x1234);
  reg_check32("compare register reads back", TIM + TIMER(2) + TIMER_CMP, 0x1234);
  reg_write32(TIM + TIMER(2) + TIMER_CMP, 0);
}

static void test_timer_channels(void) {
  int ok = 1;
  for (int k = 0; k < NUM_TIMERS; k++) {
    irq_enable_only(SRC_TIMER0 + k);
    reg_write32(TIM + TIMER(k) + TIMER_CMP, 100);
    reg_write32(TIM + TIMER(k) + TIMER_CTRL, TIMER_CTRL_ENABLE);
    WAIT_FOR(irq_count != 0);
    irq_disable(SRC_TIMER0 + k);
    reg_write32(TIM + TIMER(k) + TIMER_CMP, 0);
    if (irq_count != 1 || irq_last_id != (uint32_t)(SRC_TIMER0 + k)) ok = 0;
  }
  check("all 8 timers interrupt on compare, each on its own source", ok);

  irq_enable_only(SRC_TIMER0 + 5);
  reg_write32(TIM + TIMER(5) + TIMER_COUNT, 0xFFFFFFF0U);
  reg_write32(TIM + TIMER(5) + TIMER_CTRL, TIMER_CTRL_ENABLE);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_TIMER0 + 5);
  check("timer interrupts on overflow", irq_count == 1 && irq_last_id == SRC_TIMER0 + 5);
  check("timer restarts after overflow", reg_read32(TIM + TIMER(5) + TIMER_COUNT) < 0x1000);
  reg_write32(TIM + TIMER(5) + TIMER_COUNT, 0);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Priority between PLIC sources, using UART1 (level) and GPIO (edge). Both are raised, then
// claimed by polling the claim register with CPU interrupts off.
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_priority(void) {
  static const struct { const char *name; uint32_t prio_uart, prio_gpio, first, second; } cases[] = {
      {"higher priority claims first (GPIO over UART1)", 2, 5, SRC_GPIO, SRC_UART1},
      {"higher priority claims first (UART1 over GPIO)", 6, 1, SRC_UART1, SRC_GPIO},
      {"equal priority claims the lower source number", 3, 3, SRC_UART1, SRC_GPIO},
  };
  for (int c = 0; c < 3; c++) {
    // Raise both sources.
    reg_write32(U1 + UART_IER, UART_IER_RX_DATA);
    reg_write32(U1 + UART_THR, 0x33);
    reg_poll32(PLIC + PLIC_PENDING, 1U << SRC_UART1, 1U << SRC_UART1);
    reg_write32(GPIO + GPIO_CLR, 1U << LOOP_OUT_PIN);
    delay_loops(SETTLE);
    reg_write32(GPIO + GPIO_INT_TYPE, GPIO_TYPE_RISE << (2 * LOOP_IN_PIN));
    reg_write32(GPIO + GPIO_INT_EN, 1U << LOOP_IN_PIN);
    reg_write32(GPIO + GPIO_SET, 1U << LOOP_OUT_PIN);
    reg_poll32(PLIC + PLIC_PENDING, 1U << SRC_GPIO, 1U << SRC_GPIO);

    reg_write32(PLIC + PLIC_PRIORITY(SRC_UART1), cases[c].prio_uart);
    reg_write32(PLIC + PLIC_PRIORITY(SRC_GPIO), cases[c].prio_gpio);
    reg_write32(PLIC + PLIC_ENABLE(CTX_M), (1U << SRC_UART1) | (1U << SRC_GPIO));
    reg_write32(PLIC + PLIC_THRESHOLD(CTX_M), 0);
    delay_loops(SETTLE);

    uint32_t id[3];
    for (int n = 0; n < 3; n++) {
      id[n] = reg_read32(PLIC + PLIC_CLAIM(CTX_M));
      if (n < 2) delay_loops(SETTLE);
    }
    // Remove both causes, then complete both claims.
    for (int n = 0; n < 2; n++) {
      if (id[n] == SRC_UART1) {
        (void)reg_read32(U1 + UART_RBR);
        reg_write32(U1 + UART_IER, 0);
      } else if (id[n] == SRC_GPIO) {
        (void)reg_read32(GPIO + GPIO_INT_STAT);
        reg_write32(GPIO + GPIO_INT_EN, 0);
      }
      reg_write32(PLIC + PLIC_CLAIM(CTX_M), id[n]);
    }
    reg_write32(PLIC + PLIC_ENABLE(CTX_M), 0);
    check(cases[c].name, id[0] == cases[c].first && id[1] == cases[c].second && id[2] == 0);
    reg_write32(GPIO + GPIO_CLR, 1U << LOOP_OUT_PIN);
    delay_loops(SETTLE);
  }
  reg_write32(PLIC + PLIC_PRIORITY(SRC_UART1), 0);
  reg_write32(PLIC + PLIC_PRIORITY(SRC_GPIO), 0);
}

int main(void) {
  adr_test_begin("ADR SoC peripheral test");
  test_uart1();
  test_gpio_io();
  test_gpio_interrupts();
  test_timer_counting();
  test_timer_channels();
  test_priority();
  return adr_test_end();
}
