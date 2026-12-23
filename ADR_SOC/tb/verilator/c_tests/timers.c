/***************************************************************
 Project name                  : ADR SoC
 File Name                     : timers.c
 Module/class Name             : main (test 'timers')
 Author                        : Vijay Bogati
 Description                   : PWM and watchdog test
***************************************************************/

// ADR SoC - PWM and watchdog test.
// With the PWM loopback the board routes PWM outputs 0-7 to GPIO inputs 0-7, so software can
// measure them. On the UVM bench without it, the PWM monitor measures them on request
// (board_mode in adr_lib.h); without either (Verilator, LOOPBACK=none) those checks are skipped.
// The last step lets the watchdog reset the SoC, and the second boot reports the result.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
//
// Starting a PWM timer, as written out below: CFG = sawtooth | prescaler, TH = period << 16,
// CH_TH(0) and CH_TH(1) = threshold | set-then-reset (high from the threshold to the period
// end), then CMD = UPDATE, RESET, START.

#include "adr_lib.h"

#define PWM  PWM_BASE
#define GPIO GPIO_BASE
#define WDT  WDT_BASE
#define MB   MAILBOX_BASE
#define PWM_PERIOD 1000
#define DUTY_SAMPLES 1000
#define REACHED_VALUE 0x57445254UL  // proves the first boot got as far as the reset step
#define PWM_MODE board_mode(LB_PWM)

void adr_irq_clear(uint32_t id) {
  if (id == SRC_WDT) reg_write32(WDT + WDT_STATUS, 1);
  if (id >= SRC_PWM0 && id < SRC_PWM0 + NUM_PWM_TIMERS) {
    reg_write32(PWM + PWM_EVENT_CFG, 0);
    reg_write32(PWM + PWM_TIM(id - SRC_PWM0) + PWM_CMD, PWM_CMD_STOP);
  }
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// PWM
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_pwm(void) {
  reg_write32(GPIO + GPIO_EN, 0xFFFF);
  reg_write32(PWM + PWM_CLK_EN, 0xF);
  // Before starting: every output low for every sample.
  uint32_t high[8] = {0};
  int ok = 1;
  if (PWM_MODE == BOARD_LOOP) {
    for (uint32_t s = 0; s < DUTY_SAMPLES; s++) {
      uint32_t pins = reg_read32(GPIO + GPIO_IN);
      for (int p = 0; p < 8; p++) high[p] += (pins >> p) & 1;
    }
    for (int p = 0; p < 8; p++) ok &= high[p] == 0;
    check("PWM outputs are low before starting", ok);
  } else if (PWM_MODE == BOARD_VIP) {
    // The first request starts the window; the second must see every output low, and no rise.
    (void)board_req(BRQ_PWM_LEVEL, 0);
    delay_loops(DUTY_SAMPLES);
    check("PWM outputs are low before starting", (board_req(BRQ_PWM_LEVEL, 0) & 0xFFFF) == 0);
  } else {
    check_skip("PWM outputs are low before starting", "pwm");
  }

  // Each timer has its own pair of duty cycles.
  static const uint32_t th[NUM_PWM_TIMERS][2] = {{750, 250}, {500, 900}, {100, 600}, {300, 700}};
  static const uint32_t want[8] = {25, 75, 50, 10, 90, 40, 70, 30};  // percent high
  for (int t = 0; t < NUM_PWM_TIMERS; t++) {
    reg_write32(PWM + PWM_TIM(t) + PWM_CFG, PWM_CFG_SAWTOOTH | PWM_CFG_PRESC(0));
    reg_write32(PWM + PWM_TIM(t) + PWM_TH, (uint32_t)PWM_PERIOD << 16);
    reg_write32(PWM + PWM_TIM(t) + PWM_CH_TH(0), th[t][0] | PWM_OP_SET_THEN_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CH_TH(1), th[t][1] | PWM_OP_SET_THEN_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_UPDATE);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_START);
  }
  for (int p = 0; p < 8; p++) high[p] = 0;
  if (PWM_MODE == BOARD_LOOP) {
    for (uint32_t s = 0; s < DUTY_SAMPLES; s++) {
      uint32_t pins = reg_read32(GPIO + GPIO_IN);
      for (int p = 0; p < 8; p++) high[p] += (pins >> p) & 1;
    }
  }
  ok = 1;
  for (int p = 0; p < 8 && PWM_MODE != BOARD_NONE; p++) {
    // Looped back: share of high samples. VIP: the monitor's high time of one full period.
    uint32_t duty = PWM_MODE == BOARD_LOOP ? high[p] * 100 / DUTY_SAMPLES
                                           : board_req(BRQ_PWM_MEASURE, (uint32_t)p) / 10;
    if (duty + 6 < want[p] || duty > want[p] + 6) {
      ok = 0;
      uart_puts("  pin ");
      uart_puthex((uint64_t)p);
      uart_puts(" duty ");
      uart_puthex(duty);
      uart_puts("\n");
    }
  }
  if (PWM_MODE == BOARD_NONE) check_skip("all 8 PWM outputs have their own duty cycle", "pwm");
  else check("all 8 PWM outputs have their own duty cycle", ok);

  for (int t = 0; t < NUM_PWM_TIMERS; t++) reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_STOP);
  uint32_t stopped = reg_read32(PWM + PWM_TIM(0) + PWM_COUNTER);
  delay_loops(2000);
  reg_check32("stopped PWM timer holds its count", PWM + PWM_TIM(0) + PWM_COUNTER, stopped);

  // A larger prescaler counts more slowly over the same time: timer 0 at 0, timer 1 at 7.
  for (int t = 0; t < 2; t++) {
    reg_write32(PWM + PWM_TIM(t) + PWM_CFG, PWM_CFG_SAWTOOTH | PWM_CFG_PRESC(t ? 7 : 0));
    reg_write32(PWM + PWM_TIM(t) + PWM_TH, 60000U << 16);
    reg_write32(PWM + PWM_TIM(t) + PWM_CH_TH(0), 100 | PWM_OP_SET_THEN_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CH_TH(1), 100 | PWM_OP_SET_THEN_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_UPDATE);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_START);
  }
  delay_loops(4000);
  reg_write32(PWM + PWM_TIM(0) + PWM_CMD, PWM_CMD_STOP);
  reg_write32(PWM + PWM_TIM(1) + PWM_CMD, PWM_CMD_STOP);
  uint32_t fast = reg_read32(PWM + PWM_TIM(0) + PWM_COUNTER);
  uint32_t slow = reg_read32(PWM + PWM_TIM(1) + PWM_COUNTER);
  check("PWM prescaler slows the count", slow > 0 && slow * 4 < fast);

  // Each timer's channel 0 event reaches its own PLIC source.
  ok = 1;
  for (int t = 0; t < NUM_PWM_TIMERS; t++) {
    irq_enable_only(SRC_PWM0 + t);
    reg_write32(PWM + PWM_EVENT_CFG, (1U << (16 + t)) | ((uint32_t)(4 * t) << (4 * t)));
    reg_write32(PWM + PWM_TIM(t) + PWM_CFG, PWM_CFG_SAWTOOTH | PWM_CFG_PRESC(0));
    reg_write32(PWM + PWM_TIM(t) + PWM_TH, (uint32_t)PWM_PERIOD << 16);
    reg_write32(PWM + PWM_TIM(t) + PWM_CH_TH(0), 100 | PWM_OP_SET_THEN_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CH_TH(1), 100 | PWM_OP_SET_THEN_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_UPDATE);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_RESET);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_START);
    WAIT_FOR(irq_count != 0);
    irq_disable(SRC_PWM0 + t);
    reg_write32(PWM + PWM_EVENT_CFG, 0);
    reg_write32(PWM + PWM_TIM(t) + PWM_CMD, PWM_CMD_STOP);
    if (irq_count == 0 || irq_last_id != (uint32_t)(SRC_PWM0 + t)) ok = 0;
  }
  check("each PWM timer event reaches its own PLIC source", ok);
  reg_write32(PWM + PWM_CLK_EN, 0);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Watchdog
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Printing is slow compared with these timeouts, so every test records its results,
// stops the watchdog, and only then reports. Otherwise it could reset the SoC mid-test.
static void test_wdt_basics(void) {
  check("watchdog is off after reset",
        reg_read32(WDT + WDT_CTRL) == 0 && reg_read32(WDT + WDT_STATUS) == 0);

  reg_write32(WDT + WDT_LOAD, 100000);
  reg_check32("load value reads back", WDT + WDT_LOAD, 100000);
  uint32_t held = reg_read32(WDT + WDT_COUNT);
  delay_loops(200);
  reg_check32("disabled watchdog does not count", WDT + WDT_COUNT, held);

  reg_write32(WDT + WDT_CTRL, 1);
  uint32_t first = reg_read32(WDT + WDT_COUNT);
  delay_loops(200);
  uint32_t later = reg_read32(WDT + WDT_COUNT);
  reg_write32(WDT + WDT_KICK, 0x12345678);
  uint32_t after_wrong = reg_read32(WDT + WDT_COUNT);
  reg_write32(WDT + WDT_KICK, WDT_KEY);
  uint32_t after_right = reg_read32(WDT + WDT_COUNT);
  reg_write32(WDT + WDT_CTRL, 0);

  check("enabled watchdog counts down", later < first);
  check("wrong key does not reload", after_wrong < later);
  check("correct key reloads", after_right > later);
}

static void test_wdt_kick_prevents_expiry(void) {
  reg_write32(WDT + WDT_LOAD, 2000);
  reg_write32(WDT + WDT_CTRL, 1);
  for (int i = 0; i < 40; i++) {
    delay_loops(100);
    reg_write32(WDT + WDT_KICK, WDT_KEY);
  }
  uint32_t status = reg_read32(WDT + WDT_STATUS);
  reg_write32(WDT + WDT_CTRL, 0);
  check("regular kicks prevent expiry", status == 0);
}

static void test_wdt_interrupt(void) {
  reg_write32(WDT + WDT_LOAD, 20000);
  irq_enable_only(SRC_WDT);
  reg_write32(WDT + WDT_CTRL, 1);
  WAIT_FOR(irq_count != 0);
  reg_write32(WDT + WDT_CTRL, 0);
  irq_disable(SRC_WDT);
  check("expiry raises the watchdog interrupt", irq_count == 1 && irq_last_id == SRC_WDT);
  reg_check32("writing status clears expiry", WDT + WDT_STATUS, 0);
}

int main(void) {
  adr_test_begin("ADR SoC PWM and watchdog test");
  uint64_t boot = reg_read64(MB + MB_BOOT_COUNT);
  reg_write64(MB + MB_BOOT_COUNT, boot + 1);

  if (boot == 0) {
    test_pwm();
    test_wdt_basics();
    test_wdt_kick_prevents_expiry();
    test_wdt_interrupt();

    // Let the watchdog reset the SoC: never clear the expiry and never kick, so the second
    // expiry resets it.
    reg_write64(MB + MB_FAILURES, (uint64_t)adr_test_end());
    console_flush();  // let the text finish before the reset
    reg_write32(WDT + WDT_LOAD, 2000);
    reg_write64(MB + MB_REACHED, REACHED_VALUE);
    reg_write32(WDT + WDT_CTRL, 1);
    delay_loops(200000);
    reg_write64(MB + MB_REACHED, 0);
    uart_puts("  FAIL  watchdog did not reset the SoC\n");
    return 1;
  }

  check("watchdog reset restarted the program from the boot ROM", boot == 1);
  reg_check64("first boot reached the reset step", MB + MB_REACHED, REACHED_VALUE);
  check("watchdog registers were reset",
        reg_read32(WDT + WDT_CTRL) == 0 && reg_read32(WDT + WDT_STATUS) == 0);
  reg_check64("first boot checks passed", MB + MB_FAILURES, 0);
  return adr_test_end();
}
