/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_lib.h
 Module/class Name             : Common C test library
 Author                        : Vijay Bogati
 Description                   : The one header every C test includes, on the Verilator and the UVM bench
***************************************************************/

// ADR SoC - common C test library, shared by both benches (tb/verilator/c_tests and
// tb/uvm/c_tests). A test includes only this file. It brings in:
//   adr_soc_map.h  every block's base address, register offsets, bit fields and PLIC source
//   adr_reg.h      the one register API: reg_write/reg_read 8/16/32/64, checks and polls
// and adds reporting, the trap and interrupt handling, generic memory and atomic helpers, and
// the C-UVM handshake. Nothing here is written for one block: a test drives a block only by
// register writes and reads on addresses from adr_soc_map.h.
#ifndef ADR_LIB_H
#define ADR_LIB_H

#include <stdint.h>
#include "adr_soc_map.h"
#include "adr_reg.h"

// ---------------------------------------------------------------------------
// Reporting
// ---------------------------------------------------------------------------
void adr_test_begin(const char *title);  // sets up the UART0 console and prints the title
int adr_test_end(void);                   // prints the summary, returns the failed checks
void check(const char *name, int ok);     // one PASS/FAIL line
void check_value(const char *name, uint64_t got, uint64_t expected);  // prints both on FAIL
void check_parts(const char *a, const char *b, const char *c, int ok);  // name "a: b c"
void uart_puts(const char *s);
void uart_puthex(uint64_t value);
void console_flush(void);                 // waits until the console has sent every character

// Bench print: a message straight into the simulation log, without the UART line. Each character
// is written to UART0's scratch offset (0x1C), which this UART ignores (no error, reads 0); the
// bench watches that APB write, collects the characters and prints the line when a 0 arrives:
//   [TB] C PRINT: <message>
// The Verilator bench (tb_adr_soc.sv, RTL runs only) and the UVM bench (adr_soc_c_print, needs the
// fabric monitors) both do this. A print takes a few bus writes and never waits for the UART, so
// it is fast, but it does add those writes to the run, and its cycles.
#define TB_PRINT_ADDR (UART0_BASE + UART_SCR)
void tb_print(const char *msg);                   // one line
void tb_print_hex(const char *msg, uint64_t value);  // "<msg> 0x<16 hex digits>"
void adr_exit(int failed);                // ends the run (also called when main returns)

// ---------------------------------------------------------------------------
// Waiting
// ---------------------------------------------------------------------------
// Spin until a condition holds, so a missing event fails a check rather than hanging.
#define WAIT_LOOPS 200000
#define WAIT_FOR(cond) \
  do { for (int i_ = 0; i_ < WAIT_LOOPS && !(cond); i_++) {} } while (0)

static inline void delay_loops(int n) {
  for (int i = 0; i < n; i++) { __asm__ volatile("nop"); }
}
#define FENCE() __asm__ volatile("fence")

// ---------------------------------------------------------------------------
// CPU: CSRs, cache, atomics
// ---------------------------------------------------------------------------
#define READ_CSR(name) ({ uint64_t v_; __asm__ volatile("csrr %0, " #name : "=r"(v_)); v_; })
#define SET_CSR(name, bits) __asm__ volatile("csrs " #name ", %0" : : "r"((uint64_t)(bits)))
#define CLEAR_CSR(name, bits) __asm__ volatile("csrc " #name ", %0" : : "r"((uint64_t)(bits)))

// The data cache doesn't see writes from DMA or other bus masters. Read such a buffer through
// its uncached alias, or invalidate the cache first. Machine mode only: CSR 0x7C1 is CVA6's
// data cache enable, and enabling the cache invalidates all of it.
#define UNCACHED(addr) ((addr) + UNCACHED_OFFSET)
static inline void dcache_invalidate(void) {
  __asm__ volatile("csrwi 0x7C1, 0\n csrwi 0x7C1, 1\n fence");
}

// One RISC-V AMO on any address; returns the old value the bus gave back.
enum { AMO_SWAP = 0, AMO_ADD = 1, AMO_OR = 2 };
uint32_t amo32(int op, uint64_t addr, uint32_t operand);
uint64_t amo64(int op, uint64_t addr, uint64_t operand);

// ---------------------------------------------------------------------------
// Memory buffers (byte patterns: byte i = seed + i * step)
// ---------------------------------------------------------------------------
void mem_fill8(uint64_t addr, uint32_t len, uint8_t seed, uint8_t step);
int mem_check8(uint64_t addr, uint32_t len, uint8_t seed, uint8_t step);
// Same check, read as aligned 32-bit words (low byte first): for buffers in a register block.
int mem_check8_words(uint64_t addr, uint32_t len, uint8_t seed, uint8_t step);
void mem_set8(uint64_t addr, uint32_t len, uint8_t value);
int mem_all8(uint64_t addr, uint32_t len, uint8_t value);
int mem_same(uint64_t a, uint64_t b, uint32_t len);
// Fresh buffer for data another bus master writes: 64-byte aligned, taken from TEST_AREA_B
// upward and never handed out twice, so the CPU cannot already hold any of it in its cache.
uint64_t mem_fresh(uint32_t size);

// ---------------------------------------------------------------------------
// Traps and interrupts
// ---------------------------------------------------------------------------
#define MSTATUS_MIE (1UL << 3)
#define IRQ_M_SOFT  3
#define IRQ_M_TIMER 7
#define IRQ_S_EXT   9
#define IRQ_M_EXT   11

// Updated by the trap handler.
extern volatile uint64_t trap_cause;       // last mcause
extern volatile uint64_t trap_count;       // exceptions and interrupts taken
extern volatile uint32_t irq_count;        // machine external interrupts taken
extern volatile uint32_t irq_last_id;      // PLIC source of the last one
extern volatile uint32_t irq_soft_count;   // machine software interrupts (MSIP cleared)
extern volatile uint32_t irq_timer_count;  // machine timer interrupts (MTIMECMP set to never)
extern volatile uint64_t irq_timer_mtime;  // MTIME when the last timer interrupt was taken

// Exceptions. The handler skips the faulting instruction. An exception the test did not announce
// is a failed check ("FAIL  unexpected exception" with mcause, mepc and mtval), so a fault can
// never pass silently. A test that causes one on purpose announces it first, then clears it:
//   trap_expect(cause);  <the access>;  trap_expect(TRAP_NONE);
// One announcement covers one exception of that cause.
#define TRAP_NONE (-1L)
void trap_expect(int64_t cause);

// The common handler claims a machine external interrupt, records it, calls adr_irq_clear(id)
// and completes the claim. A test that has to remove the cause in its block defines
// adr_irq_clear() with the register writes that do it. A level source must be removed there,
// or it is taken again. A test may also replace adr_irq() as a whole.
void adr_irq(uint64_t cause);
void adr_irq_clear(uint32_t id);

// PLIC, machine context: enable one source alone (priority 1, threshold 0), drop anything
// already pending, clear the counters and turn on machine external interrupts in the CPU;
// and the reverse. Enable before triggering the event under test.
void irq_enable_only(uint32_t source);
void irq_disable(uint32_t source);
// Claims and completes anything already pending in a context (up to 4), so an old edge or
// level is not taken for the event under test.
void irq_drop_pending(uint32_t context);

// ---------------------------------------------------------------------------
// C-UVM handshake (UVM bench only, built with -DADR_TB_SYNC). The program writes a tagged word
// to system control SCRATCH0; the UVM bench sees the APB write and acts on it. For a request,
// the bench writes the same word back into SCRATCH1 when it has done its part.
//   bits 31:24  0xC5, marks a handshake word (other SCRATCH0 values are ignored)
//   bits 23:16  event: 1 end of test, 2 checkpoint, 3 request
//   bits 15:0   argument: failed checks, checkpoint number, or request code
// The end-of-test word is sent by adr_exit, after the end character, so the UART report and its
// cycle count are the same as without the handshake. The sys and misc tests also use the scratch
// registers; they make no requests, and the end word comes after they are done with them.
// ---------------------------------------------------------------------------
#define TB_SYNC_CMD_ADDR   (SYS_BASE + SYS_SCRATCH0)
#define TB_SYNC_ACK_ADDR   (SYS_BASE + SYS_SCRATCH1)
#define TB_SYNC_TAG        0xC5000000U
#define TB_SYNC_END        1U
#define TB_SYNC_CHECKPOINT 2U
#define TB_SYNC_REQUEST    3U
#define TB_SYNC_WORD(event, arg) (TB_SYNC_TAG | ((event) << 16) | ((uint32_t)(arg) & 0xFFFFU))
#ifdef ADR_TB_SYNC
void adr_tb_request(uint32_t code);       // ask the bench to act, and wait until it has
// Checkpoints: no test sends one yet (the UVM bench decodes and counts them, adr_soc_c_sync).
// Enable this, and its body in adr_lib.c, when a test needs to mark a point for the bench.
// void adr_tb_checkpoint(uint32_t number);  // tell the bench a point was reached
#endif

#endif
