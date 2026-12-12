/***************************************************************
 Project name                  : ADR SoC
 File Name                     : irq.c
 Module/class Name             : main (test 'irq')
 Author                        : Vijay Bogati
 Description                   : Interrupt test: CLINT timer and software interrupts, PLIC external interrupts
***************************************************************/

// ADR SoC - interrupt test: CLINT timer and software interrupts, PLIC external interrupts.
// UART0's transmit-empty interrupt is the PLIC source because it can be raised on demand.
// The common handler (adr_lib.c) counts each kind of interrupt and clears the CLINT sources.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define CLINT CLINT_BASE
#define PLIC  PLIC_BASE
#define U0    UART0_BASE
#define MIP_BIT(irq) ((READ_CSR(mip) >> (irq)) & 1)

// Turning the UART0 interrupt enable off removes the source.
void adr_irq_clear(uint32_t id) {
  if (id == SRC_UART0) reg_write32(U0 + UART_IER, 0);
}

static void test_mtime(void) {
  uint64_t first = reg_read64(CLINT + CLINT_MTIME);
  WAIT_FOR(reg_read64(CLINT + CLINT_MTIME) > first + 10);
  check("mtime counts", reg_read64(CLINT + CLINT_MTIME) > first + 10);
}

static void test_software_interrupt(void) {
  SET_CSR(mie, 1UL << IRQ_M_SOFT);

  reg_write32(CLINT + CLINT_MSIP, 1);
  WAIT_FOR(MIP_BIT(IRQ_M_SOFT));
  check("msip sets mip.MSIP", MIP_BIT(IRQ_M_SOFT));
  check("no trap while mstatus.MIE is off", irq_soft_count == 0);
  reg_check32("msip reads back", CLINT + CLINT_MSIP, 1);

  SET_CSR(mstatus, MSTATUS_MIE);
  WAIT_FOR(irq_soft_count != 0);
  CLEAR_CSR(mstatus, MSTATUS_MIE);
  check("software interrupt taken once", irq_soft_count == 1);
  check("mcause reports software interrupt", trap_cause == ((1UL << 63) | IRQ_M_SOFT));
  check("clearing msip clears mip.MSIP", !MIP_BIT(IRQ_M_SOFT));

  CLEAR_CSR(mie, 1UL << IRQ_M_SOFT);
}

static void test_timer_interrupt(void) {
  reg_write64(CLINT + CLINT_MTIMECMP, MTIMECMP_NEVER);
  check("no timer pending when mtimecmp is far away", !MIP_BIT(IRQ_M_TIMER));
  reg_check64("mtimecmp reads back", CLINT + CLINT_MTIMECMP, MTIMECMP_NEVER);

  SET_CSR(mie, 1UL << IRQ_M_TIMER);
  SET_CSR(mstatus, MSTATUS_MIE);
  uint64_t deadline = reg_read64(CLINT + CLINT_MTIME) + 200;
  reg_write64(CLINT + CLINT_MTIMECMP, deadline);
  check("timer not fired before the deadline", irq_timer_count == 0);
  WAIT_FOR(irq_timer_count != 0);
  CLEAR_CSR(mstatus, MSTATUS_MIE);
  CLEAR_CSR(mie, 1UL << IRQ_M_TIMER);

  check("timer interrupt taken once", irq_timer_count == 1);
  check("timer fired at or after the deadline", irq_timer_mtime >= deadline);
  check("mcause reports timer interrupt", trap_cause == ((1UL << 63) | IRQ_M_TIMER));
  check("raising mtimecmp clears mip.MTIP", !MIP_BIT(IRQ_M_TIMER));
}

static void test_plic_registers(void) {
  reg_write32(PLIC + PLIC_PRIORITY(SRC_UART0), 5);
  reg_check32("priority reads back", PLIC + PLIC_PRIORITY(SRC_UART0), 5);
  reg_write32(PLIC + PLIC_PRIORITY(SRC_UART0), 0);

  reg_write32(PLIC + PLIC_THRESHOLD(CTX_M), 3);
  reg_check32("threshold reads back", PLIC + PLIC_THRESHOLD(CTX_M), 3);
  reg_write32(PLIC + PLIC_THRESHOLD(CTX_M), 0);

  reg_write32(PLIC + PLIC_ENABLE(CTX_M), 1U << SRC_UART0);
  reg_check32("enable reads back", PLIC + PLIC_ENABLE(CTX_M), 1U << SRC_UART0);
  reg_write32(PLIC + PLIC_ENABLE(CTX_M), 0);

  reg_check32("nothing to claim when idle", PLIC + PLIC_CLAIM(CTX_M), 0);
}

static void test_plic_machine_mode(void) {
  console_flush();  // let earlier text finish, then raise the UART0 interrupt
  reg_write32(U0 + UART_IER, UART_IER_THRE);
  reg_poll32(PLIC + PLIC_PENDING, 1U << SRC_UART0, 1U << SRC_UART0);
  uint32_t pending = reg_read32(PLIC + PLIC_PENDING);
  uint64_t mip_masked = READ_CSR(mip);

  reg_write32(PLIC + PLIC_PRIORITY(SRC_UART0), 3);
  reg_write32(PLIC + PLIC_THRESHOLD(CTX_M), 3);
  reg_write32(PLIC + PLIC_ENABLE(CTX_M), 1U << SRC_UART0);
  delay_loops(100);
  uint64_t mip_at_threshold = READ_CSR(mip);

  reg_write32(PLIC + PLIC_THRESHOLD(CTX_M), 2);
  WAIT_FOR(MIP_BIT(IRQ_M_EXT));
  uint64_t mip_enabled = READ_CSR(mip);

  irq_count = 0;
  SET_CSR(mie, 1UL << IRQ_M_EXT);
  SET_CSR(mstatus, MSTATUS_MIE);
  WAIT_FOR(irq_count != 0);
  CLEAR_CSR(mstatus, MSTATUS_MIE);
  CLEAR_CSR(mie, 1UL << IRQ_M_EXT);

  check("UART interrupt shows as pending", pending & (1U << SRC_UART0));
  check("disabled source does not reach the CPU", !((mip_masked >> IRQ_M_EXT) & 1));
  check("priority at threshold is blocked", !((mip_at_threshold >> IRQ_M_EXT) & 1));
  check("priority above threshold sets mip.MEIP", (mip_enabled >> IRQ_M_EXT) & 1);
  check("external interrupt taken once", irq_count == 1);
  check("mcause reports external interrupt", trap_cause == ((1UL << 63) | IRQ_M_EXT));
  check("claim returns the UART source", irq_last_id == SRC_UART0);
  check("complete clears mip.MEIP", !MIP_BIT(IRQ_M_EXT));
  reg_check32("nothing left to claim", PLIC + PLIC_CLAIM(CTX_M), 0);

  reg_write32(PLIC + PLIC_ENABLE(CTX_M), 0);
  reg_write32(PLIC + PLIC_THRESHOLD(CTX_M), 0);
}

// Supervisor context: claimed by polling with CPU interrupts off.
static void test_plic_supervisor_context(void) {
  reg_write32(PLIC + PLIC_PRIORITY(SRC_UART0), 1);
  reg_write32(PLIC + PLIC_THRESHOLD(CTX_S), 0);
  reg_write32(PLIC + PLIC_ENABLE(CTX_S), 1U << SRC_UART0);
  console_flush();
  reg_write32(U0 + UART_IER, UART_IER_THRE);
  WAIT_FOR(MIP_BIT(IRQ_S_EXT));
  uint64_t mip_raised = READ_CSR(mip);

  uint32_t id = reg_read32(PLIC + PLIC_CLAIM(CTX_S));
  reg_write32(U0 + UART_IER, 0);
  reg_write32(PLIC + PLIC_CLAIM(CTX_S), id);
  delay_loops(100);
  uint64_t mip_cleared = READ_CSR(mip);
  reg_write32(PLIC + PLIC_ENABLE(CTX_S), 0);
  reg_write32(PLIC + PLIC_PRIORITY(SRC_UART0), 0);

  check("supervisor context sets mip.SEIP", (mip_raised >> IRQ_S_EXT) & 1);
  check("supervisor context does not set mip.MEIP", !((mip_raised >> IRQ_M_EXT) & 1));
  check("supervisor claim returns the UART source", id == SRC_UART0);
  check("supervisor complete clears mip.SEIP", !((mip_cleared >> IRQ_S_EXT) & 1));
}

int main(void) {
  reg_write64(CLINT + CLINT_MTIMECMP, MTIMECMP_NEVER);  // the reset value would fire immediately
  adr_test_begin("ADR SoC interrupt test");
  test_mtime();
  test_software_interrupt();
  test_timer_interrupt();
  test_plic_registers();
  test_plic_machine_mode();
  test_plic_supervisor_context();
  return adr_test_end();
}
