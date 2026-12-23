/***************************************************************
 Project name                  : ADR SoC
 File Name                     : sys.c
 Module/class Name             : main (test 'sys')
 Author                        : Vijay Bogati
 Description                   : System blocks test: bus error monitor, system control and reset causes
***************************************************************/

// ADR SoC - system blocks test: bus error monitor, system control and reset causes.
// The scratch registers survive system resets, so they carry state between boots.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.

#include "adr_lib.h"

#define BMON BMON_BASE
#define SYS  SYS_BASE
#define WDT  WDT_BASE

// Each stage of the test, kept in SCRATCH0 across resets. SCRATCH1 holds failures so far.
enum { STAGE_POWER_ON = 0, STAGE_AFTER_SOFT = 1, STAGE_AFTER_WATCHDOG = 2 };

void adr_irq_clear(uint32_t id) {
  if (id == SRC_BMON) reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
}

static void test_bus_monitor(void) {
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);
  reg_check32("no bus errors recorded after normal start-up", BMON + BMON_STATUS, 0);

  (void)reg_read64(UNMAPPED_ADDR);
  FENCE();
  WAIT_FOR(reg_read32(BMON + BMON_STATUS) != 0);
  reg_check32("unmapped read sets the CPU read error bit", BMON + BMON_STATUS, BMON_READ_ERROR_CPU);
  check("the address of the bad read is recorded",
        reg_read32(BMON + BMON_ADDR_LO) == (uint32_t)UNMAPPED_ADDR && reg_read32(BMON + BMON_ADDR_HI) == 0);

  // A second error must not replace the first address.
  (void)reg_read32(EMPTY_SLOT_ADDR);
  FENCE();
  reg_check32("first error address is kept", BMON + BMON_ADDR_LO, (uint32_t)UNMAPPED_ADDR);
  reg_write32(BMON + BMON_STATUS, BMON_READ_ERROR_CPU);
  reg_check32("writing 1 clears a status bit", BMON + BMON_STATUS, 0);

  reg_write64(UNMAPPED_ADDR + 0x100, 1);
  FENCE();
  WAIT_FOR(reg_read32(BMON + BMON_STATUS) != 0);
  reg_check32("unmapped write sets the CPU write error bit", BMON + BMON_STATUS, BMON_WRITE_ERROR_CPU);
  reg_check32("the address of the bad write is recorded", BMON + BMON_ADDR_LO,
              (uint32_t)(UNMAPPED_ADDR + 0x100));
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);

  (void)reg_read32(EMPTY_SLOT_ADDR);
  FENCE();
  WAIT_FOR(reg_read32(BMON + BMON_STATUS) != 0);
  check("an empty peripheral slot is also recorded",
        reg_read32(BMON + BMON_STATUS) == BMON_READ_ERROR_CPU &&
            reg_read32(BMON + BMON_ADDR_LO) == (uint32_t)EMPTY_SLOT_ADDR);
  reg_write32(BMON + BMON_STATUS, BMON_CLEAR_ALL);

  // Good accesses leave no record.
  (void)reg_read32(SYS + SYS_CHIP_ID);
  reg_check32("good accesses are not recorded", BMON + BMON_STATUS, 0);

  irq_enable_only(SRC_BMON);
  reg_write32(BMON + BMON_IRQ_EN, 1);
  (void)reg_read64(UNMAPPED_ADDR);
  WAIT_FOR(irq_count != 0);
  irq_disable(SRC_BMON);
  reg_write32(BMON + BMON_IRQ_EN, 0);
  check("a bus error can raise an interrupt", irq_count == 1 && irq_last_id == SRC_BMON);
  reg_check32("the handler cleared the record", BMON + BMON_STATUS, 0);
}

static void test_identity(void) {
  reg_check32("chip ID reads ADR1", SYS + SYS_CHIP_ID, 0x41445231);
  reg_check32("version reads 1.0", SYS + SYS_VERSION, 0x00010000);
  reg_check32("boot pins read the testbench value", SYS + SYS_BOOT_PINS, 0xA);
  reg_ro_check32("chip ID is read-only", SYS + SYS_CHIP_ID, 0);
}

int main(void) {
  adr_test_begin("ADR SoC system blocks test");
  uint32_t stage = reg_read32(SYS + SYS_SCRATCH0);

  if (stage == STAGE_POWER_ON) {
    reg_check32("first boot reports a power-on reset", SYS + SYS_CAUSE, SYS_CAUSE_POWER_ON);
    reg_check32("scratch starts at zero", SYS + SYS_SCRATCH1, 0);
    test_identity();
    test_bus_monitor();

    reg_write32(SYS + SYS_CAUSE, SYS_CAUSE_POWER_ON);
    reg_check32("reset cause clears", SYS + SYS_CAUSE, 0);
    reg_write32(SYS + SYS_RESET, 0x12345678);
    delay_loops(200);
    check("wrong key does not reset the system",
          reg_read32(SYS + SYS_CAUSE) == 0 && reg_read32(SYS + SYS_SCRATCH0) == 0);

    // Record the failures, go to the next stage, and reset by software.
    reg_write32(SYS + SYS_SCRATCH1, reg_read32(SYS + SYS_SCRATCH1) + (uint32_t)adr_test_failures());
    reg_write32(SYS + SYS_SCRATCH0, STAGE_AFTER_SOFT);
    console_flush();
    reg_write32(SYS + SYS_RESET, SYS_SOFT_RESET_KEY);
    delay_loops(200000);
    check("software reset did not happen", 0);
    reg_write32(SYS + SYS_SCRATCH0, 0xBAD);
  } else if (stage == STAGE_AFTER_SOFT) {
    reg_check32("second boot reports a software reset", SYS + SYS_CAUSE, SYS_CAUSE_SOFTWARE);
    reg_check32("bus monitor settings were reset", BMON + BMON_IRQ_EN, 0);
    reg_write32(SYS + SYS_CAUSE, 0xF);

    // Record the failures, go to the next stage, and let the watchdog reset the system.
    reg_write32(SYS + SYS_SCRATCH1, reg_read32(SYS + SYS_SCRATCH1) + (uint32_t)adr_test_failures());
    reg_write32(SYS + SYS_SCRATCH0, STAGE_AFTER_WATCHDOG);
    console_flush();
    reg_write32(WDT + WDT_LOAD, 2000);
    reg_write32(WDT + WDT_CTRL, 1);
    delay_loops(200000);
    check("watchdog reset did not happen", 0);
    reg_write32(SYS + SYS_SCRATCH0, 0xBAD);
  } else if (stage == STAGE_AFTER_WATCHDOG) {
    reg_check32("third boot reports a watchdog reset", SYS + SYS_CAUSE, SYS_CAUSE_WATCHDOG);
    reg_check32("no earlier stage failed", SYS + SYS_SCRATCH1, 0);
  } else {
    check("test reached an expected stage", 0);
  }
  return adr_test_end();
}
