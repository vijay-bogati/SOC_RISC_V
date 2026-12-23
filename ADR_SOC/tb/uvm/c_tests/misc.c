/***************************************************************
 Project name                  : ADR SoC
 File Name                     : misc.c
 Module/class Name             : main (test 'misc')
 Author                        : Vijay Bogati
 Description                   : Test of pin mux, ADC controller, OTP controller and always-on timer
***************************************************************/

// ADR SoC - test of the remaining system blocks: pin mux, ADC controller, OTP controller,
// always-on timer and peripheral clock gating. The testbench provides the ADC analog model
// (channel 0 reads 0x5A, channel 1 reads 0xC3) and an OTP macro model.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define GPIO GPIO_BASE
#define PWM  PWM_BASE
#define TIM  TIMER_BASE
#define SYS  SYS_BASE
#define BMON BMON_BASE
#define MUX  MUX_BASE
#define ADC  ADC_BASE
#define OTP  OTP_BASE
#define AON  AON_BASE
#define MB   MAILBOX_BASE
#define REACHED_VALUE 0x4D495343UL
#define SETTLE 200  // delay loops for a pin change to reach the input register

void adr_irq_clear(uint32_t id) {
  if (id == SRC_ADC) reg_write32(ADC + ADC_STATUS, ADC_STATUS_DONE);
  if (id == SRC_OTP) reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  if (id == SRC_AON) reg_write32(AON + AON_STATUS, 1);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Pin mux. With the GPIO loopback, pads 0-7 loop back to pads 8-15 on the board. On the UVM
// bench without it, the VIP samples pads 0-7 on the pins (board_mode in adr_lib.h); without
// either (Verilator, LOOPBACK=none) the pad checks are skipped.
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
#define GPIO_MODE board_mode(LB_GPIO)
// VIP mode: pads 0-7 driven high, as the VIP sees them on the pins.
static uint32_t pads_vip(void) {
  return board_req(BRQ_GPIO_SAMPLE, 0) & 0xFF;
}

static void test_pinmux(void) {
  reg_write32(GPIO + GPIO_EN, 0xFFFF);
  reg_write32(GPIO + GPIO_DIR, 0x00FF);
  reg_write32(GPIO + GPIO_OUT, 0x0003);
  delay_loops(SETTLE);
  if (GPIO_MODE == BOARD_LOOP)
    check("pads default to GPIO", reg_read32(MUX + MUX_LOW) == 0 && reg_read32(MUX + MUX_HIGH) == 0 &&
                                      ((reg_read32(GPIO + GPIO_IN) >> 8) & 0x3) == 0x3);
  else if (GPIO_MODE == BOARD_VIP)
    check("pads default to GPIO", reg_read32(MUX + MUX_LOW) == 0 && reg_read32(MUX + MUX_HIGH) == 0 &&
                                      (pads_vip() & 0x3) == 0x3);
  else
    check_skip("pads default to GPIO", "gpio");

  // Function 1 on pad 0 is PWM 0, which is idle and low, so the pad must drop.
  reg_write32(MUX + MUX_LOW, 0x0001);
  reg_check32("mux register reads back", MUX + MUX_LOW, 0x0001);
  delay_loops(SETTLE);
  if (GPIO_MODE == BOARD_LOOP)
    reg_check_mask32("function 1 replaces GPIO on its pad only", GPIO + GPIO_IN, 0x0300, 0x0200);
  else if (GPIO_MODE == BOARD_VIP)
    check("function 1 replaces GPIO on its pad only", (pads_vip() & 0x3) == 0x2);
  else
    check_skip("function 1 replaces GPIO on its pad only", "gpio");

  // PWM 0 running on pad 0 must toggle pin 8.
  reg_write32(PWM + PWM_CLK_EN, 1);
  reg_write32(PWM + PWM_TIM(0) + PWM_CFG, PWM_CFG_SAWTOOTH);
  reg_write32(PWM + PWM_TIM(0) + PWM_TH, 100U << 16);                            // period
  reg_write32(PWM + PWM_TIM(0) + PWM_CH_TH(0), 50U | PWM_OP_SET_THEN_RESET);     // set at 50
  reg_write32(PWM + PWM_TIM(0) + PWM_CMD, PWM_CMD_UPDATE);
  reg_write32(PWM + PWM_TIM(0) + PWM_CMD, PWM_CMD_RESET);
  reg_write32(PWM + PWM_TIM(0) + PWM_CMD, PWM_CMD_START);
  int high = 0, low = 0;
  if (GPIO_MODE == BOARD_LOOP) {
    for (int i = 0; i < 200; i++) {
      if ((reg_read32(GPIO + GPIO_IN) >> 8) & 1) high++;
      else low++;
    }
  } else if (GPIO_MODE == BOARD_VIP) {
    // The first sample starts the window; the second says whether pad 0 changed in it.
    (void)board_req(BRQ_GPIO_SAMPLE, 0);
    delay_loops(400);
    high = low = (board_req(BRQ_GPIO_SAMPLE, 0) >> 16) & 1;
  }
  reg_write32(PWM + PWM_TIM(0) + PWM_CMD, PWM_CMD_STOP);
  reg_write32(PWM + PWM_CLK_EN, 0);
  if (GPIO_MODE == BOARD_NONE) check_skip("PWM reaches the pad through the mux", "gpio");
  else check("PWM reaches the pad through the mux", high > 0 && low > 0);

  // Function 2 on pad 0 is UART1 transmit, which idles high.
  reg_write32(GPIO + GPIO_OUT, 0x0000);
  reg_write32(MUX + MUX_LOW, 0x0002);
  delay_loops(SETTLE);
  if (GPIO_MODE == BOARD_LOOP)
    reg_check_mask32("function 2 on pad 0 carries UART1 transmit", GPIO + GPIO_IN, 0x0100, 0x0100);
  else if (GPIO_MODE == BOARD_VIP)
    check("function 2 on pad 0 carries UART1 transmit", (pads_vip() & 1) == 1);
  else
    check_skip("function 2 on pad 0 carries UART1 transmit", "gpio");

  reg_write32(MUX + MUX_LOW, 0);
  delay_loops(SETTLE);
  if (GPIO_MODE == BOARD_LOOP)
    reg_check_mask32("selecting GPIO again restores the pad", GPIO + GPIO_IN, 0x0100, 0);
  else if (GPIO_MODE == BOARD_VIP)
    check("selecting GPIO again restores the pad", (pads_vip() & 1) == 0);
  else
    check_skip("selecting GPIO again restores the pad", "gpio");
  reg_write32(GPIO + GPIO_DIR, 0);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// ADC: start a conversion, wait for done, read the data, clear done.
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_adc(void) {
  static const struct { const char *name; uint32_t channel, divider, expected; } cases[] = {
      {"ADC channel 0 converts to the expected value", 0, 0, 0x5A},
      {"ADC channel 1 converts to the expected value", ADC_CTRL_CH1, 0, 0xC3},
      // The compare input's synchronizer takes 2 clocks, so 2 is the fastest divider.
      {"ADC works at the fastest divider", 0, 2, 0x5A},
  };
  for (int c = 0; c < 3; c++) {
    if (cases[c].divider) reg_write32(ADC + ADC_DIV, cases[c].divider);
    reg_write32(ADC + ADC_CTRL, ADC_CTRL_START | cases[c].channel);
    int done = reg_poll32(ADC + ADC_STATUS, ADC_STATUS_DONE, ADC_STATUS_DONE);
    uint32_t value = done ? reg_read32(ADC + ADC_DATA) : 0;
    if (done) reg_write32(ADC + ADC_STATUS, ADC_STATUS_DONE);
    check(cases[c].name, done && value == cases[c].expected);
  }
  reg_write32(ADC + ADC_DIV, 3);
  reg_check_mask32("ADC done clears", ADC + ADC_STATUS, ADC_STATUS_DONE, 0);

  irq_enable_only(SRC_ADC);
  reg_write32(ADC + ADC_CTRL, ADC_CTRL_START | ADC_CTRL_IRQ);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_ADC);
  reg_write32(ADC + ADC_CTRL, 0);
  check("ADC done raises its interrupt", irq_count == 1 && irq_last_id == SRC_ADC);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// OTP. A read: ADDR, CMD = READ, wait for done, clear done, RDATA. A program: ADDR, WDATA,
// KEY, CMD = PROGRAM, wait for done, clear done and error.
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
#define OTP_DONE_OR_ERROR (OTP_STATUS_DONE | OTP_STATUS_ERROR)

static void test_otp(void) {
  // Blank word 4 reads zero.
  reg_write32(OTP + OTP_ADDR, 4);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  reg_check32("blank OTP reads zero", OTP + OTP_RDATA, 0);

  // Program word 4, then read it and word 5.
  reg_write32(OTP + OTP_ADDR, 4);
  reg_write32(OTP + OTP_WDATA, 0x0000F00F);
  reg_write32(OTP + OTP_KEY, OTP_PROGRAM_KEY);
  reg_write32(OTP + OTP_CMD, OTP_CMD_PROGRAM);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_DONE_OR_ERROR);
  reg_write32(OTP + OTP_ADDR, 4);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  reg_check32("programmed bits read back", OTP + OTP_RDATA, 0x0000F00F);
  reg_write32(OTP + OTP_ADDR, 5);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  reg_check32("another word is unaffected", OTP + OTP_RDATA, 0);

  // Programming can only turn bits on.
  reg_write32(OTP + OTP_ADDR, 4);
  reg_write32(OTP + OTP_WDATA, 0x00000FF0);
  reg_write32(OTP + OTP_KEY, OTP_PROGRAM_KEY);
  reg_write32(OTP + OTP_CMD, OTP_CMD_PROGRAM);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_DONE_OR_ERROR);
  reg_write32(OTP + OTP_ADDR, 4);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  reg_check32("programming adds bits and never clears them", OTP + OTP_RDATA, 0x0000FFFF);

  // Without the key nothing changes.
  reg_write32(OTP + OTP_ADDR, 6);
  reg_write32(OTP + OTP_WDATA, 0xFFFFFFFF);
  reg_write32(OTP + OTP_CMD, OTP_CMD_PROGRAM);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_check_mask32("program without the key reports an error", OTP + OTP_STATUS, OTP_STATUS_ERROR,
                   OTP_STATUS_ERROR);
  reg_write32(OTP + OTP_STATUS, OTP_DONE_OR_ERROR);
  reg_write32(OTP + OTP_ADDR, 6);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  reg_check32("program without the key changes nothing", OTP + OTP_RDATA, 0);

  // The key allows only one command: a read uses it up.
  reg_write32(OTP + OTP_KEY, OTP_PROGRAM_KEY);
  reg_write32(OTP + OTP_ADDR, 7);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_ADDR, 7);
  reg_write32(OTP + OTP_WDATA, 0x1);
  reg_write32(OTP + OTP_CMD, OTP_CMD_PROGRAM);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_check_mask32("the key is used up by the next command", OTP + OTP_STATUS, OTP_STATUS_ERROR,
                   OTP_STATUS_ERROR);
  reg_write32(OTP + OTP_STATUS, OTP_DONE_OR_ERROR);

  reg_write32(OTP + OTP_ADDR, 40);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_check_mask32("an address above 31 reports an error", OTP + OTP_STATUS, OTP_STATUS_ERROR,
                   OTP_STATUS_ERROR);
  reg_write32(OTP + OTP_STATUS, OTP_DONE_OR_ERROR);

  irq_enable_only(SRC_OTP);
  reg_write32(OTP + OTP_IRQ_EN, 1);
  reg_write32(OTP + OTP_ADDR, 4);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_OTP);
  reg_write32(OTP + OTP_IRQ_EN, 0);
  check("OTP done raises its interrupt", irq_count == 1 && irq_last_id == SRC_OTP);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Always-on timer
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_aon_first_boot(void) {
  check("always-on timer starts stopped at zero",
        reg_read32(AON + AON_CTRL) == 0 && reg_read32(AON + AON_COUNT_LO) == 0);
  reg_write32(AON + AON_CTRL, 1);
  WAIT_FOR(reg_read32(AON + AON_COUNT_LO) > 10);
  check("always-on timer counts", reg_read32(AON + AON_COUNT_LO) > 10);

  irq_enable_only(SRC_AON);
  reg_write32(AON + AON_CMP_HI, 0);
  reg_write32(AON + AON_CMP_LO, reg_read32(AON + AON_COUNT_LO) + 20);
  reg_check32("no match before the compare value", AON + AON_STATUS, 0);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_AON);
  check("compare match raises its interrupt", irq_count == 1 && irq_last_id == SRC_AON);
  reg_check32("writing status clears the match", AON + AON_STATUS, 0);
  reg_write32(AON + AON_CMP_HI, 0xFFFFFFFF);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Clock gating. A gated peripheral answers with a bus error instead of hanging the bus.
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
static void test_clock_gating(void) {
  reg_check32("all peripheral clocks start enabled", SYS + SYS_CLK_EN, 0xFFFFFFFF);

  reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
  reg_write32(TIM + TIMER(0) + TIMER_COUNT, 0);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, TIMER_CTRL_ENABLE);
  delay_loops(SETTLE);
  reg_write32(SYS + SYS_CLK_EN, ~SYS_CLK_TIMER);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  (void)reg_read32(TIM + TIMER(0) + TIMER_COUNT);
  FENCE();
  WAIT_FOR(reg_read32(BMON + BMON_STATUS) != 0);
  check("reading a gated peripheral reports a bus error", reg_read32(BMON + BMON_STATUS) != 0);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  delay_loops(SETTLE);

  reg_write32(SYS + SYS_CLK_EN, 0xFFFFFFFF);
  uint32_t first = reg_read32(TIM + TIMER(0) + TIMER_COUNT);
  delay_loops(SETTLE);
  check("the timer runs again after its clock returns",
        reg_read32(TIM + TIMER(0) + TIMER_COUNT) > first);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
  reg_check32("re-enabled peripherals answer normally", BMON + BMON_STATUS, 0);
}

int main(void) {
  adr_test_begin("ADR SoC remaining system blocks test");
  uint32_t boot = reg_read32(SYS + SYS_SCRATCH0);
  reg_write32(SYS + SYS_SCRATCH0, boot + 1);

  if (boot == 0) {
    test_pinmux();
    test_adc();
    test_otp();
    test_aon_first_boot();
    test_clock_gating();

    // A system reset must not stop the always-on timer or lose OTP contents.
    reg_write32(SYS + SYS_SCRATCH1, reg_read32(AON + AON_COUNT_LO));
    reg_write64(MB + MB_FAILURES, (uint64_t)adr_test_failures());
    reg_write64(MB + MB_REACHED, REACHED_VALUE);
    console_flush();
    reg_write32(SYS + SYS_RESET, SYS_SOFT_RESET_KEY);
    delay_loops(200000);
    check("software reset did not happen", 0);
    return adr_test_end();
  }

  reg_check64("first boot reached the reset step", MB + MB_REACHED, REACHED_VALUE);
  reg_check64("first boot checks passed", MB + MB_FAILURES, 0);
  reg_check32("always-on timer stayed enabled through the reset", AON + AON_CTRL, 1);
  check("always-on timer kept counting through the reset",
        reg_read32(AON + AON_COUNT_LO) > reg_read32(SYS + SYS_SCRATCH1));
  reg_write32(OTP + OTP_ADDR, 4);
  reg_write32(OTP + OTP_CMD, OTP_CMD_READ);
  reg_poll32(OTP + OTP_STATUS, OTP_STATUS_DONE, OTP_STATUS_DONE);
  reg_write32(OTP + OTP_STATUS, OTP_STATUS_DONE);
  reg_check32("OTP contents survive a system reset", OTP + OTP_RDATA, 0x0000FFFF);
  reg_check32("clock enables return to all on", SYS + SYS_CLK_EN, 0xFFFFFFFF);
  return adr_test_end();
}
