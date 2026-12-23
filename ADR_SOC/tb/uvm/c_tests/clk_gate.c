/***************************************************************
 Project name                  : ADR SoC
 File Name                     : clk_gate.c
 Module/class Name             : main (test 'clk_gate')
 Author                        : Vijay Bogati
 Description                   : Clock gating test: every gated peripheral answers with a bus error while off and keeps its state
***************************************************************/
// ADR SoC - clock gating of every gated peripheral (review G10, first step). System control CLK_EN
// has one bit per gated block: UART1, SPI, QSPI, I2C, PWM, GPIO, timer, AES and ADC. With its bit
// off, a block's clock stops and its APB slot answers every access with a slave error, which the
// bus monitor records. For each block the program
//   - checks that one of its read/write registers holds what is written (so the next checks mean
//     something),
//   - turns its clock off, reads and writes that register: both must give a bus error,
//   - turns its clock on again: the register must still hold its old value (the write while off
//     was dropped, the state was kept).
// Then: the timer's count stops while its clock is off; the two CLK_EN bits with no block behind
// them gate nothing; with all nine blocks off, the ungated ones still answer.
// The CPU does not trap on a slave error from a peripheral; the bus monitor shows it.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
#include "adr_lib.h"

#define SYS  SYS_BASE
#define BMON BMON_BASE
#define TIM  TIMER_BASE
#define ALL_ON 0xFFFFFFFFU

static const struct {
  const char *name;
  uint32_t    clk;
  uint64_t    reg;
  uint32_t    a, b;
} blocks[] = {
    {"UART1", SYS_CLK_UART1, UART1_BASE + UART_LCR, UART_LCR_8N1, UART_LCR_8N1 | UART_LCR_PARITY | UART_LCR_EVEN},
    {"SPI", SYS_CLK_SPI, SPI_BASE + SPI_CLKDIV, 0x21, 0x12},
    {"QSPI", SYS_CLK_QSPI, QSPI_BASE + SPI_CLKDIV, 0x21, 0x12},
    {"I2C", SYS_CLK_I2C, I2C_BASE + I2C_PRESCALE, 0x1234, 0x0321},
    {"PWM", SYS_CLK_PWM, PWM_BASE + PWM_TIM(0) + PWM_TH, 0x01000080, 0x02000040},
    {"GPIO", SYS_CLK_GPIO, GPIO_BASE + GPIO_INT_TYPE, 0x00F0, 0x0F00},
    {"timer", SYS_CLK_TIMER, TIMER_BASE + TIMER(2) + TIMER_CMP, 0x1234, 0x4321},
    {"AES", SYS_CLK_AES, AES_BASE + AES_IRQ_EN, 1, 0},
    {"ADC", SYS_CLK_ADC, ADC_BASE + ADC_DIV, 0x21, 0x12},
};
#define NUM_BLOCKS (sizeof(blocks) / sizeof(blocks[0]))

static char name[96];
static const char *join(const char *a, const char *b) {
  uint32_t n = 0;
  while (*a && n + 1 < sizeof(name)) name[n++] = *a++;
  while (*b && n + 1 < sizeof(name)) name[n++] = *b++;
  name[n] = 0;
  return name;
}

// A load may reach the bus before an earlier store to another address (RISC-V memory model), so a
// change of CLK_EN is fenced and read back before the next access: the read-back waits for the
// write, and the accesses after it come later.
static void clk_en(uint32_t value) {
  reg_write32(SYS + SYS_CLK_EN, value);
  FENCE();
  (void)reg_read32(SYS + SYS_CLK_EN);
}

static uint32_t bmon(void) {
  FENCE();
  return reg_read32(BMON + BMON_STATUS);
}

static void test_block(uint32_t k) {
  reg_write32(blocks[k].reg, blocks[k].a);
  uint32_t ra = reg_read32(blocks[k].reg);
  reg_write32(blocks[k].reg, blocks[k].b);
  uint32_t rb = reg_read32(blocks[k].reg);
  reg_write32(blocks[k].reg, blocks[k].a);
  check(join(blocks[k].name, ": its register holds what is written"), ra != rb && reg_read32(blocks[k].reg) == ra);

  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  clk_en(ALL_ON & ~blocks[k].clk);
  (void)reg_read32(blocks[k].reg);
  uint32_t after_read = bmon();
  // The monitor's address is the initiator's last accepted address on that channel. On a read it
  // can be an instruction fetch the CPU issued while the load waited (adr_bus_monitor.md 2.2), so
  // the address is checked on the write, with the flags cleared first.
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  FENCE();
  reg_write32(blocks[k].reg, blocks[k].b);
  WAIT_FOR(bmon() & BMON_WRITE_ERROR_CPU);
  uint32_t after_write = bmon();
  uint32_t error_addr  = reg_read32(BMON + BMON_ADDR_LO);
  clk_en(ALL_ON);
  check(join(blocks[k].name, ": with its clock off, a read gives a bus error"), after_read & BMON_READ_ERROR_CPU);
  check(join(blocks[k].name, ": with its clock off, a write gives a bus error at its address"),
        (after_write & BMON_WRITE_ERROR_CPU) && error_addr == (uint32_t)blocks[k].reg);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  check(join(blocks[k].name, ": its register kept its value and the write was dropped"),
        reg_read32(blocks[k].reg) == ra && bmon() == 0);
}

// The timer counts system clocks; with its clock off for a while it must miss most of that time.
static void test_timer_stops(void) {
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
  uint64_t t0 = READ_CSR(mcycle);
  delay_loops(3000);
  uint64_t gap = READ_CSR(mcycle) - t0;  // how long the clock will be off, roughly

  reg_write32(TIM + TIMER(0) + TIMER_COUNT, 0);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, TIMER_CTRL_ENABLE);
  t0 = READ_CSR(mcycle);
  uint32_t c0 = reg_read32(TIM + TIMER(0) + TIMER_COUNT);
  clk_en(ALL_ON & ~SYS_CLK_TIMER);
  delay_loops(3000);
  clk_en(ALL_ON);
  uint32_t c1 = reg_read32(TIM + TIMER(0) + TIMER_COUNT);
  uint64_t t1 = READ_CSR(mcycle);
  reg_write32(TIM + TIMER(0) + TIMER_CTRL, 0);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  check("timer: its count stops while its clock is off",
        c1 > c0 && (uint64_t)(c1 - c0) + gap / 2 < t1 - t0);
}

int main(void) {
  adr_test_begin("ADR SoC clock gating test");
  reg_check32("all peripheral clocks start enabled", SYS + SYS_CLK_EN, ALL_ON);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);

  for (uint32_t k = 0; k < NUM_BLOCKS; k++) test_block(k);
  test_timer_stops();

  // Bits with no block behind them: every block still answers.
  clk_en(ALL_ON & ~SYS_CLK_FREE);
  for (uint32_t k = 0; k < NUM_BLOCKS; k++) (void)reg_read32(blocks[k].reg);
  uint32_t free_bits = bmon();
  clk_en(ALL_ON);
  check("the two free CLK_EN bits gate nothing", free_bits == 0);

  // All nine off: the blocks without a gate still answer.
  uint32_t nine = 0;
  for (uint32_t k = 0; k < NUM_BLOCKS; k++) nine |= blocks[k].clk;
  clk_en(ALL_ON & ~nine);
  (void)reg_read32(SYS + SYS_CHIP_ID);
  (void)reg_read32(DMA_BASE + DMA_CH(0) + DMA_STATUS);
  (void)reg_read32(WDT_BASE + WDT_CTRL);
  (void)reg_read32(UART0_BASE + UART_LSR);
  uint32_t ungated = bmon();
  clk_en(ALL_ON);
  check("with all nine gated blocks off, the others answer normally", ungated == 0);

  reg_write32(blocks[0].reg, UART_LCR_8N1);
  reg_check32("no bus error left over", BMON + BMON_STATUS, 0);
  return adr_test_end();
}
