/***************************************************************
 Project name                  : ADR SoC
 File Name                     : rx_errors.c
 Module/class Name             : main (test 'rx_errors')
 Author                        : Vijay Bogati
 Description                   : Receive error test (UVM bench): the VIP sends UART1 and Ethernet errors, the chip must report them
***************************************************************/
// ADR SoC - receive error test, UVM bench only (review G4). The VIP is the device on UART1 and on
// the Ethernet SerDes. Through board requests (adr_lib.h) the program asks it for bytes and frames
// with errors, and checks that the chip reports each one and recovers:
//   UART1 (16550 register layout): parity error, framing error, break, overrun with the FIFO on
//   and off, each in the line status register (LSR), the byte kept where a 16550 keeps it; a
//   receive FIFO reset; the receiver line status interrupt; a clean byte after the errors.
//   Ethernet: a frame with a bad FCS and frames with a bad block (inside the frame, and right after
//   the start block) are dropped (bad frame status) and the next good frame arrives; a burst of
//   bad sync headers drops block lock and sets high bit error rate, both recover; a runt frame
//   (shorter than 64 bytes, good FCS) is received, as the MAC has no minimum length check.
// The checks follow the 16550 and 10GBASE-R behaviour. Each part starts from a clean state
// (receive path drained, Ethernet buffer armed again), so one failure does not spread to the
// checks after it, and every wait is bounded in time (MTIME), so a missing event costs
// microseconds, not a long poll.
// Without the C-UVM handshake (Verilator) there is no device to send errors: the test is UVM only,
// and it needs the VIP as the device (no loopbacks).
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
#include "adr_lib.h"

#define U1      UART1_BASE
#define ETH     ETH_BASE
#define RX_AREA TEST_AREA_B
#define RX_VIEW UNCACHED(RX_AREA)

#define PARITY_NONE 0U
#define PARITY_EVEN 2U
#define LCR_8E1     (UART_LCR_8N1 | UART_LCR_PARITY | UART_LCR_EVEN)

// MTIME counts the system clock / 16 on the UVM bench (adr_tb_pkg RtcDivBits): 6.25 ticks per us.
#define MTIME_TICKS_PER_4US 25U
// One UART1 frame here: 11 bits at most (8 data, parity, stop) of 32 clocks at 100 MHz, 3.52 us.
#define UART_FRAME_US 4U

static uint64_t mtime_deadline(uint32_t us) {
  return reg_read64(CLINT_BASE + CLINT_MTIME) + (uint64_t)us * MTIME_TICKS_PER_4US / 4 + 1;
}

static void wait_us(uint32_t us) {
  uint64_t end = mtime_deadline(us);
  while (reg_read64(CLINT_BASE + CLINT_MTIME) < end) {}
}

// Waits until (register & mask) == value, at most the given time; 1 if seen.
static int poll_us(uint64_t addr, uint32_t mask, uint32_t value, uint32_t us) {
  uint64_t end = mtime_deadline(us);
  do {
    if ((reg_read32(addr) & mask) == value) return 1;
  } while (reg_read64(CLINT_BASE + CLINT_MTIME) < end);
  return (reg_read32(addr) & mask) == value;
}

// Waits until any of the mask bits is set, at most the given time; returns the register.
static uint32_t poll_any_us(uint64_t addr, uint32_t mask, uint32_t us) {
  uint64_t end = mtime_deadline(us);
  uint32_t v;
  do {
    v = reg_read32(addr);
    if (v & mask) return v;
  } while (reg_read64(CLINT_BASE + CLINT_MTIME) < end);
  return reg_read32(addr);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// UART1
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// The VIP sends one byte to UART1 (an error of kind err, parity bit as given); the reply comes
// once the whole frame is on the line.
static void u1_send(uint8_t byte, uint32_t err, uint32_t parity) {
  (void)board_req(BRQ_UART1_SEND_ERR, byte | err << 8 | parity << 10);
}

static uint32_t u1_lsr(void) { return reg_read32(U1 + UART_LSR) & 0xFF; }

// Reads every byte still in the receive path; returns how many there were.
static uint32_t u1_drain(void) {
  uint32_t n = 0;
  while ((u1_lsr() & UART_LSR_DATA_READY) && n < 64) {
    (void)reg_read32(U1 + UART_RBR);
    n++;
  }
  return n;
}

// Line format and FIFOs, then an empty receive path (a byte a FIFO reset left behind is read
// out here; the receive FIFO reset check below looks at that case on its own).
static void u1_setup(uint32_t lcr, uint32_t fcr) {
  reg_write32(U1 + UART_IER, 0x00);
  reg_write32(U1 + UART_LCR, UART_LCR_DLAB);
  reg_write32(U1 + UART_DLL, 0x02);  // 32 clocks per bit, the VIP's bit time
  reg_write32(U1 + UART_DLM, 0x00);
  reg_write32(U1 + UART_LCR, lcr);
  reg_write32(U1 + UART_FCR, fcr);
  (void)u1_drain();
}

// One byte of the given error kind; the LSR read once the byte is in, then the byte itself.
static uint32_t u1_error_byte(uint8_t byte, uint32_t err, uint32_t parity, uint32_t *rbr) {
  u1_send(byte, err, parity);
  uint32_t lsr = u1_lsr();
  *rbr = reg_read32(U1 + UART_RBR) & 0xFF;
  return lsr;
}

static void print_value(const char *what, uint32_t value) {
  tb_print_hex(what, value);
}

static void test_uart1(void) {
  uint32_t lsr, rbr;
  const uint32_t fifo_on = UART_FCR_FIFO_EN | UART_FCR_RX_RESET | UART_FCR_TX_RESET;

  // 8N1, FIFO on
  u1_setup(UART_LCR_8N1, fifo_on);
  lsr = u1_error_byte(0xA5, UART_ERR_NONE, PARITY_NONE, &rbr);
  check("UART1: a good byte has no error bits",
        (lsr & (UART_LSR_DATA_READY | UART_LSR_ERRORS)) == UART_LSR_DATA_READY && rbr == 0xA5);

  lsr = u1_error_byte(0x3C, UART_ERR_FRAMING, PARITY_NONE, &rbr);
  check("UART1: a low stop bit sets framing error", (lsr & UART_LSR_FRAMING) != 0);
  check("UART1: the byte with the framing error is kept", rbr == 0x3C);
  check("UART1: reading LSR clears the error bits", (u1_lsr() & UART_LSR_ERRORS) == 0);
  wait_us(2 * UART_FRAME_US);
  (void)u1_drain();

  // A break (the line low for two frame times): one zero byte with break and framing error.
  // Bytes that come after it, also once the line is back high, are counted, then read out.
  u1_send(0x00, UART_ERR_BREAK, PARITY_NONE);
  lsr = u1_lsr();
  rbr = reg_read32(U1 + UART_RBR) & 0xFF;
  wait_us(2 * UART_FRAME_US);
  uint32_t extra = u1_drain();
  check("UART1: a break sets break and framing error",
        (lsr & (UART_LSR_BREAK | UART_LSR_FRAMING)) == (UART_LSR_BREAK | UART_LSR_FRAMING));
  check("UART1: a break gives one zero byte", rbr == 0x00 && extra == 0);
  if (extra != 0) print_value("bytes after the break's zero byte", extra);

  // Receive FIFO reset: a byte waiting to be read is gone, nothing is left to read.
  u1_send(0x24, UART_ERR_NONE, PARITY_NONE);
  reg_write32(U1 + UART_FCR, UART_FCR_FIFO_EN | UART_FCR_RX_RESET);
  check("UART1: a receive FIFO reset leaves nothing to read", (u1_lsr() & UART_LSR_DATA_READY) == 0);
  (void)u1_drain();

  // 8E1: parity
  u1_setup(LCR_8E1, fifo_on);
  lsr = u1_error_byte(0x5A, UART_ERR_NONE, PARITY_EVEN, &rbr);
  check("UART1: a byte with good parity has no error bits",
        (lsr & (UART_LSR_DATA_READY | UART_LSR_ERRORS)) == UART_LSR_DATA_READY && rbr == 0x5A);
  lsr = u1_error_byte(0x3C, UART_ERR_PARITY, PARITY_EVEN, &rbr);
  check("UART1: a wrong parity bit sets parity error",
        (lsr & (UART_LSR_PARITY | UART_LSR_FRAMING | UART_LSR_BREAK)) == UART_LSR_PARITY);
  check("UART1: the byte with the parity error is kept", rbr == 0x3C);
  check("UART1: reading LSR clears the parity error", (u1_lsr() & UART_LSR_ERRORS) == 0);
  (void)u1_drain();

  // Receiver line status interrupt (only that one enabled)
  reg_write32(U1 + UART_IER, UART_IER_LINE);
  u1_send(0x66, UART_ERR_PARITY, PARITY_EVEN);
  uint32_t iir = reg_read32(U1 + UART_IIR) & UART_IIR_ID_MASK;
  check("UART1: an error raises the line status interrupt", iir == UART_IIR_LINE);
  (void)u1_lsr();
  iir = reg_read32(U1 + UART_IIR) & UART_IIR_ID_MASK;
  check("UART1: reading LSR clears the line status interrupt", (iir & 1U) == 1U);
  reg_write32(U1 + UART_IER, 0x00);
  (void)u1_drain();

  // Overrun with the FIFO on: holding register + 16-entry FIFO = 17 bytes, the 18th is lost.
  u1_setup(UART_LCR_8N1, fifo_on);
  for (uint32_t i = 0; i < 18; i++) u1_send((uint8_t)(0x40 + i), UART_ERR_NONE, PARITY_NONE);
  lsr = u1_lsr();
  check("UART1: an 18th unread byte sets overrun (FIFO on)", (lsr & UART_LSR_OVERRUN) != 0);
  int kept = 1;
  for (uint32_t i = 0; i < 17; i++)
    if ((reg_read32(U1 + UART_RBR) & 0xFF) != 0x40 + i) kept = 0;
  check("UART1: the first 17 bytes are kept in order", kept && !(u1_lsr() & UART_LSR_DATA_READY));

  // FIFO off: a holding register only
  u1_setup(UART_LCR_8N1, 0x00);
  lsr = u1_error_byte(0x81, UART_ERR_NONE, PARITY_NONE, &rbr);
  check("UART1: a good byte has no error bits (FIFO off)",
        (lsr & (UART_LSR_DATA_READY | UART_LSR_ERRORS)) == UART_LSR_DATA_READY && rbr == 0x81);
  if ((lsr & UART_LSR_ERRORS) != 0) print_value("LSR", lsr);
  u1_send(0x91, UART_ERR_NONE, PARITY_NONE);
  u1_send(0x92, UART_ERR_NONE, PARITY_NONE);
  lsr = u1_lsr();
  rbr = reg_read32(U1 + UART_RBR) & 0xFF;
  check("UART1: a second unread byte sets overrun (FIFO off)", (lsr & UART_LSR_OVERRUN) != 0);
  check("UART1: the newer byte replaces the older (FIFO off)", rbr == 0x92);
  (void)u1_drain();

  // Recovery
  u1_setup(UART_LCR_8N1, fifo_on);
  (void)u1_lsr();
  lsr = u1_error_byte(0x7E, UART_ERR_NONE, PARITY_NONE, &rbr);
  check("UART1: a good byte after the errors is clean",
        (lsr & (UART_LSR_DATA_READY | UART_LSR_ERRORS)) == UART_LSR_DATA_READY && rbr == 0x7E);
  if ((lsr & UART_LSR_ERRORS) != 0) print_value("LSR", lsr);
}

// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Ethernet
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// A frame takes well under a microsecond on the line; the receive side then needs a few
// microseconds to check it and write it to memory.
#define ETH_FRAME_US 50U

// Gives the receive side a buffer (filled with 0xFF first) for one frame; clears the status.
static void eth_arm(void) {
  mem_set8(RX_VIEW, 256, 0xFF);
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  reg_write32_pair(ETH + ETH_RX_ADDR_LO, RX_AREA);
  reg_write32(ETH + ETH_RX_SIZE, 1024);
  reg_write32(ETH + ETH_RX_START, 1);
}

static void eth_send(uint8_t seed, uint32_t len) { (void)board_req(BRQ_ETH_SEND, seed | len << 8); }

static void eth_send_err(uint8_t seed, uint32_t len, uint32_t err) {
  (void)board_req(BRQ_ETH_SEND_ERR, seed | len << 8 | err << 20);
}

// The armed buffer received a frame of len bytes, byte i = seed + 7 * i.
static int eth_received(uint8_t seed, uint32_t len) {
  if (!poll_us(ETH + ETH_STATUS, ETH_ST_RX_DONE, ETH_ST_RX_DONE, ETH_FRAME_US)) return 0;
  return reg_read32(ETH + ETH_RX_LEN) == len && mem_check8(RX_VIEW, len, seed, 7) &&
         !(reg_read32(ETH + ETH_STATUS) & ETH_ST_RX_ERROR);
}

// A bad frame was dropped: bad frame status set, nothing received, the buffer untouched. If it
// was received instead, that is said in the log.
static int eth_dropped(void) {
  uint32_t st = poll_any_us(ETH + ETH_STATUS, ETH_ST_BAD_FRAME | ETH_ST_RX_DONE, ETH_FRAME_US);
  if (st & ETH_ST_RX_DONE) print_value("received as a good frame instead, length", reg_read32(ETH + ETH_RX_LEN));
  return (st & ETH_ST_BAD_FRAME) && !(st & ETH_ST_RX_DONE) && mem_all8(RX_VIEW, 256, 0xFF);
}

// A frame with an error is dropped, bad frame clears by writing 1, then a good frame arrives
// (in a buffer armed again, whatever the bad frame did).
static void eth_bad_then_good(const char *dropped, const char *good, uint8_t seed, uint32_t err) {
  eth_arm();
  eth_send_err(seed, 100, err);
  check(dropped, eth_dropped());
  reg_write32(ETH + ETH_STATUS, ETH_ST_BAD_FRAME);
  eth_arm();
  eth_send((uint8_t)(seed + 1), 100);
  check(good, eth_received((uint8_t)(seed + 1), 100));
}

static void test_eth(void) {
  int seen = poll_us(ETH + ETH_STATUS, ETH_ST_BLOCK_LOCK, ETH_ST_BLOCK_LOCK, 200);
  check("Ethernet: the receive side locks onto the blocks", seen);
  reg_write32(ETH + ETH_CTRL, ETH_CTRL_TX_EN | ETH_CTRL_RX_EN);

  eth_arm();
  eth_send_err(0x21, 100, ETH_ERR_FCS);
  check("Ethernet: a frame with a bad FCS is dropped", eth_dropped());
  reg_write32(ETH + ETH_STATUS, ETH_ST_BAD_FRAME);
  reg_check_mask32("Ethernet: writing 1 clears bad frame", ETH + ETH_STATUS, ETH_ST_BAD_FRAME, 0);
  eth_send(0x22, 100);
  check("Ethernet: a good frame after a bad FCS arrives", eth_received(0x22, 100));

  eth_bad_then_good("Ethernet: a frame with a bad block inside is dropped",
                    "Ethernet: a good frame after a bad block arrives", 0x31, ETH_ERR_SYNC_MID);
  eth_bad_then_good("Ethernet: a frame with a bad block right after the start block is dropped",
                    "Ethernet: a good frame after a bad first block arrives", 0x35, ETH_ERR_SYNC);

  // 4000 blocks with bad sync headers (about 10 us at 25G): block lock is lost after 16 of them
  // and the bit error rate counter passes 16 in its 125 us window. Lock comes back after 64 good
  // headers; high bit error rate clears at the end of the first 125 us window with fewer than 16,
  // at most 250 us after the burst.
  // High bit error rate lasts 125 to 250 us, and printing one check line on the console takes
  // about 200 us (one 3.2 us frame per character), so both are sampled before either is printed.
  eth_arm();
  eth_send_err(0x00, 4000, ETH_ERR_SYNC_BURST);
  int lock_lost = poll_us(ETH + ETH_STATUS, ETH_ST_BLOCK_LOCK, 0, 100);
  int high_ber  = poll_us(ETH + ETH_STATUS, ETH_ST_HIGH_BER, ETH_ST_HIGH_BER, 100);
  check("Ethernet: a burst of bad sync headers drops block lock", lock_lost);
  check("Ethernet: the burst sets high bit error rate", high_ber);
  check("Ethernet: block lock comes back after the burst",
        poll_us(ETH + ETH_STATUS, ETH_ST_BLOCK_LOCK, ETH_ST_BLOCK_LOCK, 200));
  check("Ethernet: high bit error rate clears with good blocks",
        poll_us(ETH + ETH_STATUS, ETH_ST_HIGH_BER, 0, 600));
  check("Ethernet: no frame is received from the burst", !(reg_read32(ETH + ETH_STATUS) & ETH_ST_RX_DONE));
  eth_send(0x41, 100);
  check("Ethernet: a good frame after the burst arrives", eth_received(0x41, 100));

  eth_arm();
  eth_send_err(0x51, 30, ETH_ERR_RUNT);
  check("Ethernet: a runt frame with a good FCS is received as it is (no minimum length check)",
        eth_received(0x51, 30));
  reg_write32(ETH + ETH_STATUS, ETH_ST_CLEAR);
  reg_write32(ETH + ETH_CTRL, 0);
}

int main(void) {
  adr_test_begin("ADR SoC receive error test");
  if (board_mode(LB_UART1) != BOARD_VIP || board_mode(LB_ETH) != BOARD_VIP) {
    check("the VIP is the device on UART1 and Ethernet (UVM bench, no loopbacks)", 0);
    return adr_test_end();
  }
  test_uart1();
  test_eth();
  return adr_test_end();
}
