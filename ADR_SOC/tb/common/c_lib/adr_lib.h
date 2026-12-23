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
#ifdef ADR_QUIET
int adr_test_failures(void);              // failed checks so far, prints nothing
#else
#define adr_test_failures() adr_test_end()  // loud images keep the per-boot summary
#endif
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
// The same with a 32-bit argument (written to SCRATCH1 before the request word); returns the
// bench's reply, which it writes into SCRATCH0 before the acknowledge.
uint32_t adr_tb_request_arg(uint32_t code, uint32_t arg);
// Checkpoints: no test sends one yet (the UVM bench decodes and counts them, adr_soc_c_sync).
// Enable this, and its body in adr_lib.c, when a test needs to mark a point for the bench.
// void adr_tb_checkpoint(uint32_t number);  // tell the bench a point was reached
#endif

// ---------------------------------------------------------------------------
// Board: loopbacks or the device on the other side (review H6)
// A program is built for one loopback set, ADR_LOOPBACKS (the Makefile's LOOPBACK list; a
// test named <test>_lb is <test> with its own loopbacks). Unset means all four, as the Verilator
// bench always had. For each interface a test uses, board_mode() says how the other side is played:
//   BOARD_LOOP  the board loops the chip's transmit back to its receive (both benches)
//   BOARD_VIP   no loopback; the UVM VIP is the device, asked through the requests below
//   BOARD_NONE  no loopback and no VIP (Verilator bench): the dependent checks are skipped,
//               each with a "SKIP" line; the run summary counts them
// ---------------------------------------------------------------------------
#define LB_UART1 1U   // UART1 transmit to UART1 receive
#define LB_GPIO  2U   // GPIO pads 0-7 to GPIO inputs 8-15
#define LB_PWM   4U   // PWM outputs to GPIO inputs 0-7
#define LB_ETH   8U   // SerDes transmit to SerDes receive
#ifndef ADR_LOOPBACKS
#define ADR_LOOPBACKS (LB_UART1 | LB_GPIO | LB_PWM | LB_ETH)
#endif
enum { BOARD_LOOP = 0, BOARD_VIP = 1, BOARD_NONE = 2 };
static inline int board_mode(uint32_t lb) {
  if (ADR_LOOPBACKS & lb) return BOARD_LOOP;
#ifdef ADR_TB_SYNC
  return BOARD_VIP;
#else
  return BOARD_NONE;
#endif
}
// One skipped check: "  SKIP  <name> (no <loopback> loopback)". It is neither a pass nor a fail.
static inline void check_skip(const char *name, const char *loopback) {
  uart_puts("  SKIP  ");
  uart_puts(name);
  uart_puts(" (no ");
  uart_puts(loopback);
  uart_puts(" loopback)\n");
}

// Board requests to the UVM VIP (BOARD_VIP only), sent with board_req. Codes 1-15 are left for
// test-specific requests (sba uses 1).
#define BRQ_UART1_SEND  0x10U  // arg: byte. The UART1 agent sends it to the chip; reply when sent
#define BRQ_UART1_SEEN  0x11U  // reply: bytes the UART1 monitor has seen the chip send so far
#define BRQ_UART1_SEND_ERR 0x12U  // arg: byte | error << 8 | parity << 10. Like UART1_SEND, with a
                                  // parity bit (parity 1 odd, 2 even) and an error: UART_ERR_*
#define BRQ_UART1_BIT_TIME 0x13U  // arg: clocks per bit (16 x divisor). The UART1 agent and its
                                  // scoreboard use it from now on; reply: arg
#define BRQ_GPIO_DRIVE  0x20U  // arg: levels of GPIO inputs 15-0 where nothing loops back
#define BRQ_GPIO_SAMPLE 0x21U  // reply: bits 15:0 pads driven high (out & dir); bits 23:16 pads
                               // 0-7 that changed since the last sample
#define BRQ_PWM_LEVEL   0x30U  // reply: bits 7:0 PWM outputs now; bits 15:8 outputs that rose
                               // since the last PWM_LEVEL
#define BRQ_PWM_MEASURE 0x31U  // arg: channel. Waits for the next full period on it; reply: high
                               // time in parts per 1000 of the period, 0xFFFF if none came
#define BRQ_ETH_SEND    0x40U  // arg: seed | length << 8. The Ethernet driver sends a frame of
                               // bytes seed + 7 * i (the driver pads and adds the FCS)
#define BRQ_ETH_LAST_TX 0x41U  // arg: seed | length << 8 | frame number << 20 (counted from 1).
                               // Waits for that frame from the chip; reply: bit 0 it came, bit 1
                               // FCS good, bit 2 bytes are the pattern then zero padding,
                               // bits 31:16 its length without the FCS
#define BRQ_ETH_SEND_ERR 0x42U  // arg: seed | length << 8 | error << 20. Like ETH_SEND, with an
                                // error: ETH_ERR_*; for ETH_ERR_SYNC_BURST, length is the number of
                                // blocks with a bad sync header (no frame)
// A board request; without the handshake (Verilator) it does nothing and returns 0, so a test's
// BOARD_VIP branch compiles on both benches (board_mode never picks it there).
static inline uint32_t board_req(uint32_t code, uint32_t arg) {
#ifdef ADR_TB_SYNC
  // Bits 15:12 of the code carry the program's loopback set; the bench checks it against its
  // own +loopback_<name> arguments, so a program built for other loopbacks stops at once.
  return adr_tb_request_arg(code | (ADR_LOOPBACKS << 12), arg);
#else
  (void)code;
  (void)arg;
  return 0;
#endif
}
#define ETH_TX_SEEN   1U
#define ETH_TX_FCS_OK 2U
#define ETH_TX_DATA_OK 4U
#define UART_ERR_NONE    0U  // error kinds of BRQ_UART1_SEND_ERR
#define UART_ERR_PARITY  1U  // wrong parity bit
#define UART_ERR_FRAMING 2U  // low stop bit
#define UART_ERR_BREAK   3U  // the line low for two frame times, then idle
#define ETH_ERR_FCS        1U  // error kinds of BRQ_ETH_SEND_ERR: one FCS bit flipped
#define ETH_ERR_SYNC       2U  // a bad sync header on the frame's first data block
#define ETH_ERR_SYNC_BURST 3U  // blocks with bad sync headers, no frame
#define ETH_ERR_RUNT       4U  // a frame shorter than 64 bytes: not padded, good FCS
#define ETH_ERR_SYNC_MID   5U  // a bad sync header on the frame's third data block

#endif
