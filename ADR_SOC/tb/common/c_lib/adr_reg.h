/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_reg.h
 Module/class Name             : Common register access API
 Author                        : Vijay Bogati
 Description                   : One register write/read API for every block, 8/16/32/64-bit, with checks and polls
***************************************************************/

// ADR SoC - the one register access API for every block. Nothing in here knows about a
// particular block: the address is a plain number, built from adr_soc_map.h as base + offset.
//
//   reg_write8/16/32/64(addr, value)       store of that width
//   reg_read8/16/32/64(addr)               load of that width
//   reg_set32 / reg_clear32(addr, bits)    read-modify-write (commented out: not used yet)
//   reg_poll32(addr, mask, value)          wait (bounded) until (reg & mask) == value; 1 if seen
//   reg_check32(name, addr, expected)      read, compare, report PASS/FAIL (prints both on FAIL)
//   reg_check_mask32(name, addr, mask, expected)
//   reg_rw_check32(name, addr, patterns, count, mask)
//                                          write each pattern, read back (masked), one check
//   reg_ro_check32(name, addr, write_value)
//                                          a write must not change the register
//
// The checking functions are in adr_lib.c. The plain accessors are inline, so a test built
// with them makes exactly the bus accesses written in the test.
#ifndef ADR_REG_H
#define ADR_REG_H

#include <stdint.h>

static inline void reg_write8(uint64_t addr, uint8_t value)   { *(volatile uint8_t *)addr = value; }
static inline void reg_write16(uint64_t addr, uint16_t value) { *(volatile uint16_t *)addr = value; }
static inline void reg_write32(uint64_t addr, uint32_t value) { *(volatile uint32_t *)addr = value; }
static inline void reg_write64(uint64_t addr, uint64_t value) { *(volatile uint64_t *)addr = value; }

static inline uint8_t  reg_read8(uint64_t addr)  { return *(volatile uint8_t *)addr; }
static inline uint16_t reg_read16(uint64_t addr) { return *(volatile uint16_t *)addr; }
static inline uint32_t reg_read32(uint64_t addr) { return *(volatile uint32_t *)addr; }
static inline uint64_t reg_read64(uint64_t addr) { return *(volatile uint64_t *)addr; }

// Read-modify-write. Not used by any test yet: every test writes whole register values, so the
// bus accesses are exactly the ones written. Enable these if a test needs to change single bits.
// static inline void reg_set32(uint64_t addr, uint32_t bits)   { reg_write32(addr, reg_read32(addr) | bits); }
// static inline void reg_clear32(uint64_t addr, uint32_t bits) { reg_write32(addr, reg_read32(addr) & ~bits); }

// Writes the low and high halves of a 64-bit value to two 32-bit registers (LO, then LO + 4).
static inline void reg_write32_pair(uint64_t addr, uint64_t value) {
  reg_write32(addr, (uint32_t)value);
  reg_write32(addr + 4, (uint32_t)(value >> 32));
}

// Bounded wait, so a missing event fails a check rather than hanging the run.
#define REG_POLL_LOOPS 200000
int reg_poll32(uint64_t addr, uint32_t mask, uint32_t value);

int reg_check32(const char *name, uint64_t addr, uint32_t expected);
int reg_check_mask32(const char *name, uint64_t addr, uint32_t mask, uint32_t expected);
int reg_check64(const char *name, uint64_t addr, uint64_t expected);
int reg_rw_check32(const char *name, uint64_t addr, const uint32_t *patterns, int count, uint32_t mask);
int reg_ro_check32(const char *name, uint64_t addr, uint32_t write_value);

#endif
