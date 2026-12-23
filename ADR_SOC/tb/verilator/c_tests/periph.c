/***************************************************************
 Project name                  : ADR SoC
 File Name                     : periph.c
 Module/class Name             : main (test 'periph')
 Author                        : Vijay Bogati
 Description                   : Peripheral test: UART1, GPIO and timer, with their PLIC interrupts
***************************************************************/

// ADR SoC - peripheral test: UART1, GPIO and timer, with their PLIC interrupts,
// plus priority between PLIC sources. The other side of UART1 and of GPIO inputs 8-15 is either a
// board loopback (UART1 transmit to receive; GPIO pins 0-7 to pins 8-15 when driven as outputs)
// or, on the UVM bench without them, the VIP as the device (board_mode in adr_lib.h). Without
// either (Verilator bench, LOOPBACK=none) the checks that need them are skipped.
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

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Board: loopback or VIP device
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
#define UART1_MODE board_mode(LB_UART1)
#define GPIO_MODE  board_mode(LB_GPIO)
static uint32_t uart1_sent;  // bytes the chip has sent on UART1 (VIP mode)

// The chip has just sent byte b on UART1. Looped back, it is also the next byte received; with
// the VIP, the UART1 agent sends the same byte to the chip (its monitor and the UART1 scoreboard
// check what the chip sent).
static void uart1_feed(uint8_t b) {
  if (UART1_MODE == BOARD_VIP) {
    uart1_sent++;
    (void)board_req(BRQ_UART1_SEND, b);
  }
}

// Sets loop output pin 0 (which, looped back, is input 8). With the VIP, input 8 is driven instead.
static void loop_pin(int level) {
  if (GPIO_MODE == BOARD_VIP) {
    (void)board_req(BRQ_GPIO_DRIVE, level ? 1U << LOOP_IN_PIN : 0);
  } else {
    reg_write32(GPIO + (level ? GPIO_SET : GPIO_CLR), 1U << LOOP_OUT_PIN);
  }
}

// VIP mode: pads 0-7 must show `pads` on the pins (the VIP samples them), and a different value
// (the inverse) driven by the VIP into inputs 8-15 must reach GPIO_IN, so the two directions are
// checked apart and a fault common to both cannot cancel out.
static int pads_and_inputs_vip(uint32_t pads) {
  uint32_t seen = board_req(BRQ_GPIO_SAMPLE, 0) & 0xFF;
  uint32_t drive = ~pads & 0xFF;
  (void)board_req(BRQ_GPIO_DRIVE, drive << 8);
  delay_loops(SETTLE);
  int ok = seen == pads && (reg_read32(GPIO + GPIO_IN) & 0xFF00) == drive << 8;
  (void)board_req(BRQ_GPIO_DRIVE, 0);
  return ok;
}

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
  if (UART1_MODE == BOARD_NONE) {
    static const char *const names[] = {"UART1 receives each byte it sends", "UART1 FIFOs keep bytes in order",
                                        "UART1 receive FIFO empties", "UART1 receive interrupt taken",
                                        "UART1 interrupt uses its PLIC source", "UART1 handler read the byte"};
    for (int i = 0; i < 6; i++) check_skip(names[i], "uart1");
    return;
  }

  int ok = 1;
  for (int i = 0; i < 8; i++) {
    reg_write32(U1 + UART_THR, pattern[i]);
    uart1_feed(pattern[i]);
    ok &= reg_poll32(U1 + UART_LSR, UART_LSR_DATA_READY, UART_LSR_DATA_READY) &&
          (reg_read32(U1 + UART_RBR) & 0xFF) == pattern[i];
  }
  if (UART1_MODE == BOARD_VIP) {
    // With the VIP, also every byte the chip sent must have reached its monitor.
    reg_poll32(U1 + UART_LSR, UART_LSR_TX_IDLE, UART_LSR_TX_IDLE);
    ok &= board_req(BRQ_UART1_SEEN, 0) == uart1_sent;
  }
  check("UART1 receives each byte it sends", ok);

  // Several bytes queued at once must come back in order.
  for (int i = 0; i < 8; i++) reg_write32(U1 + UART_THR, pattern[i]);
  for (int i = 0; i < 8; i++) uart1_feed(pattern[i]);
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
  uart1_feed(0x5A);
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
  if (GPIO_MODE == BOARD_LOOP)
    reg_check_mask32("pins set as inputs do not drive", GPIO + GPIO_IN, 0xFF00, 0);
  else if (GPIO_MODE == BOARD_VIP)
    check("pins set as inputs do not drive", (board_req(BRQ_GPIO_SAMPLE, 0) & 0xFF) == 0);
  else
    check_skip("pins set as inputs do not drive", "gpio");

  reg_write32(GPIO + GPIO_DIR, 0x00FF);
  delay_loops(SETTLE);
  reg_check32("GPIO direction reads back", GPIO + GPIO_DIR, 0x00FF);
  if (GPIO_MODE == BOARD_LOOP)
    reg_check_mask32("output value reaches the input pins", GPIO + GPIO_IN, 0xFF00, 0xA500);
  else if (GPIO_MODE == BOARD_VIP)
    check("output value reaches the input pins", pads_and_inputs_vip(0xA5));
  else
    check_skip("output value reaches the input pins", "gpio");

  reg_write32(GPIO + GPIO_OUT, 0x005A);
  delay_loops(SETTLE);
  if (GPIO_MODE == BOARD_LOOP)
    reg_check_mask32("a new output value reaches the input pins", GPIO + GPIO_IN, 0xFF00, 0x5A00);
  else if (GPIO_MODE == BOARD_VIP)
    check("a new output value reaches the input pins", pads_and_inputs_vip(0x5A));
  else
    check_skip("a new output value reaches the input pins", "gpio");

  reg_write32(GPIO + GPIO_OUT, 0);
  reg_write32(GPIO + GPIO_SET, 0x0003);
  reg_check32("set register sets only named pins", GPIO + GPIO_OUT, 0x0003);
  reg_write32(GPIO + GPIO_CLR, 0x0001);
  reg_check32("clear register clears only named pins", GPIO + GPIO_OUT, 0x0002);
  reg_write32(GPIO + GPIO_OUT, 0);
  delay_loops(SETTLE);
}

static void test_gpio_interrupts(void) {
  if (GPIO_MODE == BOARD_NONE) {
    static const char *const names[] = {
        "rising-edge mode fires on a rise", "rising-edge mode ignores a fall", "falling-edge mode fires on a fall",
        "falling-edge mode ignores a rise", "both-edge mode fires on a rise", "both-edge mode fires on a fall",
        "status register names the pin", "reading status clears it"};
    for (int i = 0; i < 8; i++) check_skip(names[i], "gpio");
    return;
  }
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
    loop_pin(cases[c].first);
    delay_loops(SETTLE);
    (void)reg_read32(GPIO + GPIO_INT_STAT);
    reg_write32(GPIO + GPIO_INT_TYPE, cases[c].type << (2 * LOOP_IN_PIN));
    reg_write32(GPIO + GPIO_INT_EN, 1U << LOOP_IN_PIN);

    irq_enable_only(SRC_GPIO);
    loop_pin(cases[c].second);
    WAIT_FOR(irq_count != 0 || cases[c].events == 0);
    delay_loops(SETTLE);
    irq_disable(SRC_GPIO);
    reg_write32(GPIO + GPIO_INT_EN, 0);
    (void)reg_read32(GPIO + GPIO_INT_STAT);
    check(cases[c].name, irq_count == cases[c].events &&
                             (cases[c].events == 0 || irq_last_id == SRC_GPIO));
  }

  // The status register records the pin and clears when read.
  loop_pin(0);
  delay_loops(SETTLE);
  reg_write32(GPIO + GPIO_INT_TYPE, GPIO_TYPE_RISE << (2 * LOOP_IN_PIN));
  reg_write32(GPIO + GPIO_INT_EN, 1U << LOOP_IN_PIN);
  loop_pin(1);
  delay_loops(SETTLE);
  reg_check32("status register names the pin", GPIO + GPIO_INT_STAT, 1U << LOOP_IN_PIN);
  reg_check32("reading status clears it", GPIO + GPIO_INT_STAT, 0);
  reg_write32(GPIO + GPIO_INT_EN, 0);
  loop_pin(0);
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
  if (UART1_MODE == BOARD_NONE || GPIO_MODE == BOARD_NONE) {
    for (int c = 0; c < 3; c++) check_skip(cases[c].name, UART1_MODE == BOARD_NONE ? "uart1" : "gpio");
    return;
  }
  for (int c = 0; c < 3; c++) {
    // Raise both sources.
    reg_write32(U1 + UART_IER, UART_IER_RX_DATA);
    reg_write32(U1 + UART_THR, 0x33);
    uart1_feed(0x33);
    reg_poll32(PLIC + PLIC_PENDING, 1U << SRC_UART1, 1U << SRC_UART1);
    loop_pin(0);
    delay_loops(SETTLE);
    reg_write32(GPIO + GPIO_INT_TYPE, GPIO_TYPE_RISE << (2 * LOOP_IN_PIN));
    reg_write32(GPIO + GPIO_INT_EN, 1U << LOOP_IN_PIN);
    loop_pin(1);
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
    loop_pin(0);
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
