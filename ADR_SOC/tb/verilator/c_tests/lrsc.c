/***************************************************************
 Project name                  : ADR SoC
 File Name                     : lrsc.c
 Module/class Name             : main (test 'lrsc')
 Author                        : Vijay Bogati
 Description                   : Load-reserved / store-conditional rules on SRAM and DDR4 (bug B33)
***************************************************************/

// The RISC-V A extension: a store-conditional (SC) succeeds only with a valid reservation from the
// latest load-reserved (LR), and any SC ends the reservation, whether it succeeds or not. The
// reservations are held in the atomics unit in front of each memory. An SC may also fail for no
// reason, so the cases that must succeed are retried; the cases that must fail are tried once.
#include "adr_lib.h"

static inline uint64_t lr_d(uint64_t a) { uint64_t v; __asm__ volatile("lr.d %0, (%1)" : "=r"(v) : "r"(a) : "memory"); return v; }
static inline uint64_t lr_w(uint64_t a) { uint64_t v; __asm__ volatile("lr.w %0, (%1)" : "=r"(v) : "r"(a) : "memory"); return v; }
// Returns 0 on success.
static inline uint64_t sc_d(uint64_t a, uint64_t v) { uint64_t r; __asm__ volatile("sc.d %0, %2, (%1)" : "=&r"(r) : "r"(a), "r"(v) : "memory"); return r; }
static inline uint64_t sc_w(uint64_t a, uint64_t v) { uint64_t r; __asm__ volatile("sc.w %0, %2, (%1)" : "=&r"(r) : "r"(a), "r"(v) : "memory"); return r; }

#define OLD 0x1111222233334444UL
#define NEW 0x5555666677778888UL

static void put(uint64_t a, uint64_t v) { *(volatile uint64_t *)a = v; FENCE(); }
static uint64_t get(uint64_t a) { FENCE(); return *(volatile uint64_t *)a; }

static void test_memory(uint64_t a) {
  const uint64_t b = a + 8, c = a + 0x100;
  int tries;

  put(a, OLD);
  for (tries = 0; tries < 100; tries++) { (void)lr_d(a); if (sc_d(a, NEW) == 0) break; }
  check("LR, SC succeeds", tries < 100 && get(a) == NEW);
  check("a second SC fails", sc_d(a, OLD) != 0 && get(a) == NEW);

  put(a, OLD);
  for (tries = 0; tries < 100; tries++) { (void)lr_w(a); if (sc_w(a, NEW) == 0) break; }
  check("32-bit LR, SC writes its word only", tries < 100 && get(a) == ((OLD & ~0xFFFFFFFFUL) | (NEW & 0xFFFFFFFFUL)));

  // B33: the SC to b fails and must end the reservation of a.
  put(a, OLD); put(b, OLD);
  (void)lr_d(a);
  uint64_t rb = sc_d(b, NEW), ra = sc_d(a, NEW);
  check("SC to another address fails", rb != 0 && get(b) == OLD);
  check("SC after a failed SC fails", ra != 0);
  check("SC after a failed SC does not write", get(a) == OLD);

  put(a, OLD); put(b, OLD);
  (void)lr_w(a);
  rb = sc_w(b, NEW); ra = sc_w(a, NEW);
  check("the same with 32-bit accesses", rb != 0 && ra != 0 && get(a) == OLD && get(b) == OLD);

  put(a, OLD); put(c, OLD);
  (void)lr_d(a); (void)lr_d(c);
  check("only the latest LR counts", sc_d(a, NEW) != 0 && get(a) == OLD);
  check("that failed SC ends the latest reservation too", sc_d(c, NEW) != 0 && get(c) == OLD);

  // The unit works again after failures.
  for (tries = 0; tries < 100; tries++) { (void)lr_d(a); if (sc_d(a, NEW) == 0) break; }
  check("LR, SC succeeds afterwards", tries < 100 && get(a) == NEW);
}

int main(void) {
  adr_test_begin("ADR SoC load-reserved / store-conditional test");
  test_memory(TEST_AREA_A);
  test_memory(DDR_BASE + 0x1000);
  return adr_test_end();
}
