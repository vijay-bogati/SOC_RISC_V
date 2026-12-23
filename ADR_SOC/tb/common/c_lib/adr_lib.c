/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_lib.c
 Module/class Name             : Common C test library
 Author                        : Vijay Bogati
 Description                   : Reporting, register checks, traps, interrupts and the C-UVM handshake for all C tests
***************************************************************/

#include "adr_lib.h"

#define END_PASS 0x04
#define END_FAIL 0x15
#define CONSOLE UART0_BASE

volatile uint64_t trap_cause;
volatile uint64_t trap_count;
volatile uint32_t irq_count;
volatile uint32_t irq_last_id;
volatile uint32_t irq_soft_count;
volatile uint32_t irq_timer_count;
volatile uint64_t irq_timer_mtime;
static int failures;
#ifdef ADR_QUIET
// Quiet mode (UVM images): checks print nothing on UART0. Failure details go to the bench print
// back door, which costs no UART time, and adr_test_end prints one short line.
static int checks, first_failed;
static void tb_put(const char *s) { while (*s) reg_write32(TB_PRINT_ADDR, (uint8_t)*s++); }
static void tb_put_hex(uint64_t v) {
  tb_put(" 0x");
  for (int shift = 60; shift >= 0; shift -= 4)
    reg_write32(TB_PRINT_ADDR, (uint8_t)"0123456789abcdef"[(v >> shift) & 0xF]);
}
static void tb_end_line(void) { reg_write32(TB_PRINT_ADDR, 0); }
static void uart_putdec(uint32_t v) {
  char buf[11]; int n = 0;
  do { buf[n++] = (char)('0' + v % 10); v /= 10; } while (v);
  while (n) { char c[2] = {buf[--n], 0}; uart_puts(c); }
}
#endif

// ---------------------------------------------------------------------------
// Console and reporting
// ---------------------------------------------------------------------------
static void uart_putc(char c) {
  while (!(reg_read32(CONSOLE + UART_LSR) & UART_LSR_THRE)) {}
  reg_write32(CONSOLE + UART_THR, (uint32_t)c);
}

void uart_puts(const char *s) {
  while (*s) uart_putc(*s++);
}

void uart_puthex(uint64_t value) {
  uart_puts("0x");
  for (int shift = 60; shift >= 0; shift -= 4) {
    uart_putc("0123456789abcdef"[(value >> shift) & 0xF]);
  }
}

void console_flush(void) {
  while (!(reg_read32(CONSOLE + UART_LSR) & UART_LSR_TX_IDLE)) {}
}

void tb_print(const char *msg) {
  while (*msg) reg_write32(TB_PRINT_ADDR, (uint8_t)*msg++);
  reg_write32(TB_PRINT_ADDR, 0);
}

void tb_print_hex(const char *msg, uint64_t value) {
  while (*msg) reg_write32(TB_PRINT_ADDR, (uint8_t)*msg++);
  reg_write32(TB_PRINT_ADDR, ' ');
  reg_write32(TB_PRINT_ADDR, '0');
  reg_write32(TB_PRINT_ADDR, 'x');
  for (int shift = 60; shift >= 0; shift -= 4)
    reg_write32(TB_PRINT_ADDR, (uint8_t)"0123456789abcdef"[(value >> shift) & 0xF]);
  reg_write32(TB_PRINT_ADDR, 0);
}

void check(const char *name, int ok) {
#ifdef ADR_QUIET
  checks++;
  if (!ok) {
    failures++;
    if (!first_failed) first_failed = checks;
    tb_put("FAIL  "); tb_put(name); tb_end_line();
  }
  return;
#endif
  uart_puts(ok ? "  PASS  " : "  FAIL  ");
  uart_puts(name);
  uart_putc('\n');
  if (!ok) failures++;
}

void check_value(const char *name, uint64_t got, uint64_t expected) {
  check(name, got == expected);
#ifdef ADR_QUIET
  if (got != expected) {
    tb_put("      read"); tb_put_hex(got); tb_put(" expected"); tb_put_hex(expected); tb_end_line();
  }
  return;
#endif
  if (got != expected) {
    uart_puts("        read ");
    uart_puthex(got);
    uart_puts(" expected ");
    uart_puthex(expected);
    uart_putc('\n');
  }
}

// Builds the check name "a: b c" (b may be 0), as there are no string functions here.
void check_parts(const char *a, const char *b, const char *c, int ok) {
  static char name[128];
  char *d = name, *end = name + sizeof(name) - 1;
  const char *parts[4] = {a, ": ", b, c};
  for (int p = 0; p < 4; p++) {
    const char *s = parts[p];
    if (!s) continue;
    while (*s && d < end) *d++ = *s++;
    if (p == 2 && d < end) *d++ = ' ';
  }
  *d = '\0';
  check(name, ok);
}

void adr_test_begin(const char *title) {
  reg_write32(CONSOLE + UART_IER, 0x00);
  reg_write32(CONSOLE + UART_LCR, UART_LCR_DLAB);
  reg_write32(CONSOLE + UART_DLL, 0x02);  // smallest divisor this UART accepts
  reg_write32(CONSOLE + UART_DLM, 0x00);
  reg_write32(CONSOLE + UART_LCR, UART_LCR_8N1);
  reg_write32(CONSOLE + UART_FCR, 0x07);  // FIFOs on and cleared
#ifdef ADR_QUIET
  (void)title;
  return;
#endif
  uart_putc('\n');
  uart_puts(title);
  uart_putc('\n');
}

#ifdef ADR_QUIET
int adr_test_failures(void) { return failures; }  // only the quiet (UVM) images use it
#endif

int adr_test_end(void) {
#ifdef ADR_QUIET
  if (failures) {
    uart_puts("FAIL "); uart_putdec((uint32_t)failures); uart_puts("/"); uart_putdec((uint32_t)checks);
    uart_puts(" #"); uart_putdec((uint32_t)first_failed);
  } else {
    uart_puts("PASS "); uart_putdec((uint32_t)checks);
  }
  uart_puts("\n");
  return failures;
#endif
  uart_puts(failures ? "Some checks FAILED\n" : "All checks passed\n");
  return failures;
}

// Called from crt0 when main returns. The testbench ends the run on this character.
// With the C-UVM handshake, the end-of-test word with the number of failed checks follows it.
void adr_exit(int failed) {
  console_flush();
  uart_putc(failed ? END_FAIL : END_PASS);
#ifdef ADR_TB_SYNC
  reg_write32(TB_SYNC_CMD_ADDR, TB_SYNC_WORD(TB_SYNC_END, failed));
#endif
  for (;;) {}
}

// ---------------------------------------------------------------------------
// Register checks and polls (declared in adr_reg.h)
// ---------------------------------------------------------------------------
int reg_poll32(uint64_t addr, uint32_t mask, uint32_t value) {
  for (int i = 0; i < REG_POLL_LOOPS; i++) {
    if ((reg_read32(addr) & mask) == value) return 1;
  }
  return (reg_read32(addr) & mask) == value;
}

int reg_check32(const char *name, uint64_t addr, uint32_t expected) {
  uint32_t got = reg_read32(addr);
  check_value(name, got, expected);
  return got == expected;
}

int reg_check_mask32(const char *name, uint64_t addr, uint32_t mask, uint32_t expected) {
  uint32_t got = reg_read32(addr) & mask;
  check_value(name, got, expected);
  return got == expected;
}

int reg_check64(const char *name, uint64_t addr, uint64_t expected) {
  uint64_t got = reg_read64(addr);
  check_value(name, got, expected);
  return got == expected;
}

int reg_rw_check32(const char *name, uint64_t addr, const uint32_t *patterns, int count,
                   uint32_t mask) {
  int ok = 1;
  for (int i = 0; i < count; i++) {
    reg_write32(addr, patterns[i]);
    uint32_t got = reg_read32(addr) & mask;
    if (got != (patterns[i] & mask)) {
#ifdef ADR_QUIET
      tb_put("      wrote"); tb_put_hex(patterns[i]); tb_put(" read"); tb_put_hex(got); tb_end_line();
      ok = 0;
      continue;
#endif
      uart_puts("        wrote ");
      uart_puthex(patterns[i]);
      uart_puts(" read ");
      uart_puthex(got);
      uart_putc('\n');
      ok = 0;
    }
  }
  check(name, ok);
  return ok;
}

int reg_ro_check32(const char *name, uint64_t addr, uint32_t write_value) {
  uint32_t before = reg_read32(addr);
  reg_write32(addr, write_value);
  return reg_check32(name, addr, before);
}

// ---------------------------------------------------------------------------
// Memory buffers and atomics
// ---------------------------------------------------------------------------
void mem_fill8(uint64_t addr, uint32_t len, uint8_t seed, uint8_t step) {
  for (uint32_t i = 0; i < len; i++) reg_write8(addr + i, (uint8_t)(seed + i * step));
}

int mem_check8(uint64_t addr, uint32_t len, uint8_t seed, uint8_t step) {
  for (uint32_t i = 0; i < len; i++) {
    if (reg_read8(addr + i) != (uint8_t)(seed + i * step)) return 0;
  }
  return 1;
}

int mem_check8_words(uint64_t addr, uint32_t len, uint8_t seed, uint8_t step) {
  for (uint32_t i = 0; i < len; i++) {
    uint32_t word = reg_read32(addr + 4 * (i / 4));
    if (((word >> (8 * (i % 4))) & 0xFFU) != (uint8_t)(seed + i * step)) return 0;
  }
  return 1;
}

void mem_set8(uint64_t addr, uint32_t len, uint8_t value) {
  for (uint32_t i = 0; i < len; i++) reg_write8(addr + i, value);
}

int mem_all8(uint64_t addr, uint32_t len, uint8_t value) {
  for (uint32_t i = 0; i < len; i++) {
    if (reg_read8(addr + i) != value) return 0;
  }
  return 1;
}

int mem_same(uint64_t a, uint64_t b, uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    if (reg_read8(a + i) != reg_read8(b + i)) return 0;
  }
  return 1;
}

uint64_t mem_fresh(uint32_t size) {
  static uint64_t next = TEST_AREA_B;
  uint64_t buf = next;
  next = (next + size + 0x3FUL) & ~0x3FUL;
  return buf;
}

uint32_t amo32(int op, uint64_t addr, uint32_t operand) {
  uint32_t old = 0xDEADBEEFU;
  volatile uint32_t *p = (volatile uint32_t *)addr;
  switch (op) {
    case AMO_SWAP: __asm__ volatile("amoswap.w %0, %2, %1" : "=r"(old), "+A"(*p) : "r"(operand) : "memory"); break;
    case AMO_ADD:  __asm__ volatile("amoadd.w %0, %2, %1"  : "=r"(old), "+A"(*p) : "r"(operand) : "memory"); break;
    default:       __asm__ volatile("amoor.w %0, %2, %1"   : "=r"(old), "+A"(*p) : "r"(operand) : "memory"); break;
  }
  return old;
}

uint64_t amo64(int op, uint64_t addr, uint64_t operand) {
  uint64_t old = 0xDEADBEEFDEADBEEFULL;
  volatile uint64_t *p = (volatile uint64_t *)addr;
  switch (op) {
    case AMO_SWAP: __asm__ volatile("amoswap.d %0, %2, %1" : "=r"(old), "+A"(*p) : "r"(operand) : "memory"); break;
    case AMO_ADD:  __asm__ volatile("amoadd.d %0, %2, %1"  : "=r"(old), "+A"(*p) : "r"(operand) : "memory"); break;
    default:       __asm__ volatile("amoor.d %0, %2, %1"   : "=r"(old), "+A"(*p) : "r"(operand) : "memory"); break;
  }
  return old;
}

// ---------------------------------------------------------------------------
// Interrupts
// ---------------------------------------------------------------------------
void irq_enable_only(uint32_t source) {
  reg_write32(PLIC_BASE + PLIC_PRIORITY(source), 1);
  reg_write32(PLIC_BASE + PLIC_THRESHOLD(CTX_M), 0);
  reg_write32(PLIC_BASE + PLIC_ENABLE(CTX_M), 1U << source);
  irq_drop_pending(CTX_M);  // an edge latched before now must not count as the event
  irq_count = 0;
  irq_last_id = 0;
  SET_CSR(mie, 1UL << IRQ_M_EXT);
  SET_CSR(mstatus, MSTATUS_MIE);
}

void irq_disable(uint32_t source) {
  CLEAR_CSR(mstatus, MSTATUS_MIE);
  CLEAR_CSR(mie, 1UL << IRQ_M_EXT);
  reg_write32(PLIC_BASE + PLIC_ENABLE(CTX_M), 0);
  reg_write32(PLIC_BASE + PLIC_PRIORITY(source), 0);
}

void irq_drop_pending(uint32_t context) {
  for (int i = 0; i < 4; i++) {
    uint32_t stale = reg_read32(PLIC_BASE + PLIC_CLAIM(context));
    if (stale == 0) break;
    reg_write32(PLIC_BASE + PLIC_CLAIM(context), stale);
  }
}

__attribute__((weak)) void adr_irq_clear(uint32_t id) { (void)id; }

__attribute__((weak)) void adr_irq(uint64_t cause) {
  switch (cause) {
    case IRQ_M_EXT: {
      uint32_t id = reg_read32(PLIC_BASE + PLIC_CLAIM(CTX_M));
      irq_last_id = id;
      irq_count = irq_count + 1;
      adr_irq_clear(id);
      reg_write32(PLIC_BASE + PLIC_CLAIM(CTX_M), id);
      break;
    }
    case IRQ_M_SOFT:
      irq_soft_count = irq_soft_count + 1;
      reg_write32(CLINT_BASE + CLINT_MSIP, 0);
      break;
    case IRQ_M_TIMER:
      irq_timer_count = irq_timer_count + 1;
      irq_timer_mtime = reg_read64(CLINT_BASE + CLINT_MTIME);
      reg_write64(CLINT_BASE + CLINT_MTIMECMP, MTIMECMP_NEVER);
      break;
    default:
#ifdef ADR_QUIET
      tb_put("FAIL  unexpected interrupt"); tb_put_hex(cause); tb_end_line();
#else
      uart_puts("  FAIL  unexpected interrupt ");
      uart_puthex(cause);
      uart_putc('\n');
#endif
      adr_exit(1);
  }
}

// The exception the test announced with trap_expect(), or TRAP_NONE.
static volatile int64_t trap_expected = TRAP_NONE;

void trap_expect(int64_t cause) {
  trap_expected = cause;
}

// Returns the address to resume at.
uint64_t adr_trap(uint64_t cause, uint64_t epc) {
  trap_cause = cause;
  trap_count = trap_count + 1;
  if ((int64_t)cause < 0) {
    adr_irq(cause & 0xFFFUL);
    return epc;
  }
  // Exception: announced ones are used up; any other one is a failed check.
  if ((int64_t)cause == trap_expected) {
    trap_expected = TRAP_NONE;
  } else {
#ifdef ADR_QUIET
    tb_put("FAIL  unexpected exception, mcause"); tb_put_hex(cause); tb_put(" mepc"); tb_put_hex(epc);
    tb_put(" mtval"); tb_put_hex(READ_CSR(mtval)); tb_end_line();
#else
    uart_puts("  FAIL  unexpected exception, mcause ");
    uart_puthex(cause);
    uart_puts(" mepc ");
    uart_puthex(epc);
    uart_puts(" mtval ");
    uart_puthex(READ_CSR(mtval));
    uart_putc('\n');
#endif
    failures++;
  }
  // Skip the faulting instruction, 2 or 4 bytes long.
  uint16_t low_bits = reg_read16(epc);
  return epc + ((low_bits & 3) == 3 ? 4 : 2);
}

// ---------------------------------------------------------------------------
// C-UVM handshake
// ---------------------------------------------------------------------------
#ifdef ADR_TB_SYNC
// Not used by any test yet; enable with its declaration in adr_lib.h.
// void adr_tb_checkpoint(uint32_t number) {
//   reg_write32(TB_SYNC_CMD_ADDR, TB_SYNC_WORD(TB_SYNC_CHECKPOINT, number));
// }

// The argument goes into SCRATCH1 first, which also clears an old acknowledge, so it can't be
// taken for this request. The bench writes its reply into SCRATCH0, then the acknowledge.
uint32_t adr_tb_request_arg(uint32_t code, uint32_t arg) {
  uint32_t word = TB_SYNC_WORD(TB_SYNC_REQUEST, code);
  reg_write32(TB_SYNC_ACK_ADDR, arg);
  reg_write32(TB_SYNC_CMD_ADDR, word);
  while (reg_read32(TB_SYNC_ACK_ADDR) != word) {}
  return reg_read32(TB_SYNC_CMD_ADDR);
}

void adr_tb_request(uint32_t code) {
  (void)adr_tb_request_arg(code, 0);
}
#endif
