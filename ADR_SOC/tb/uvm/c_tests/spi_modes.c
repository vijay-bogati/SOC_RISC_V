/***************************************************************
 Project name                  : ADR SoC
 File Name                     : spi_modes.c
 Module/class Name             : SPI and QSPI mode test
 Author                        : Vijay Bogati
 Description                   : SPI and QSPI: every chip select, transfer lengths from one byte up, the whole memory address range
***************************************************************/

// UVM bench only (tb/uvm/c_tests); fills the cg_spi bins the serial test leaves. The memory model
// is on chip select 0; nothing answers on 1 to 3, so reads there give 0. The scoreboards compare
// every transfer on the pins with the register writes.
#include "adr_lib.h"

#define FLASH_STATUS 0x05U  // a command the memory model does not know: it ignores the transfer

// One transfer; returns 1 when the controller is idle again.
static int transfer(uint64_t spi, uint32_t cmd, uint32_t addr, uint32_t addr_bits, uint32_t data_bits,
                    uint32_t start, uint32_t cs) {
  reg_write32(spi + SPI_CMD, cmd << 24);
  reg_write32(spi + SPI_ADDR, addr << 8);
  reg_write32(spi + SPI_LEN, 8U | (addr_bits << 8) | (data_bits << 16));
  reg_write32(spi + SPI_DUMMY, 0);
  reg_write32(spi + SPI_STATUS, start | (1U << (8 + cs)));
  delay_loops(40);
  return reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
}

static int read_word(uint64_t spi, uint32_t *word) {
  WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
  if (SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) == 0) return 0;
  *word = reg_read32(spi + SPI_RXFIFO);
  return 1;
}

static void test_bus(uint64_t spi, const char *name, uint32_t wr, uint32_t rd) {
  static const uint32_t address[3] = {0x30, 0x80, 0xE0};  // low, middle, top of the memory
  static const char *const cs_name[4] = {"chip select 0 reads the device", "chip select 1 reads 0",
                                         "chip select 2 reads 0", "chip select 3 reads 0"};
  uint32_t word = 0;
  // 16 data bytes at each address, all written before any is read back.
  int ok = 1;
  for (uint32_t a = 0; a < 3; a++) {
    for (uint32_t w = 0; w < 4; w++) reg_write32(spi + SPI_TXFIFO, 0x01020304U * (w + 1) ^ address[a] << 24);
    ok &= transfer(spi, FLASH_WRITE, address[a], 24, 128, wr, 0);
  }
  for (uint32_t a = 0; a < 3; a++) {
    ok &= transfer(spi, FLASH_READ, address[a], 24, 128, rd, 0);
    for (uint32_t w = 0; w < 4; w++)
      ok &= read_word(spi, &word) && word == (0x01020304U * (w + 1) ^ address[a] << 24);
  }
  check_parts(name, "16-byte bursts", "low, middle and top addresses", ok);

  // One byte on the bus: a command alone. The device ignores it and still works after it.
  ok = transfer(spi, FLASH_STATUS, 0, 0, 0, SPI_START_WRITE, 0);
  for (uint32_t cs = 0; cs < 4; cs++) {
    word = 0xFFFFFFFF;
    ok &= transfer(spi, FLASH_READ_ID, 0, 0, 24, SPI_START_READ, cs) && read_word(spi, &word);
    uint32_t id = spi == SPI_BASE ? 0xA10001 : 0xA10003;
    check_parts(name, "ID", cs_name[cs], ok && (word & 0xFFFFFF) == (cs ? 0 : id));
  }
}

int main(void) {
  adr_test_begin("ADR SoC SPI and QSPI mode test");
  reg_write32(SPI_BASE + SPI_CLKDIV, 3);
  reg_write32(QSPI_BASE + SPI_CLKDIV, 3);
  test_bus(SPI_BASE, "SPI", SPI_START_WRITE, SPI_START_READ);
  test_bus(QSPI_BASE, "QSPI one line", SPI_START_WRITE, SPI_START_READ);
  test_bus(QSPI_BASE, "QSPI four lines", SPI_START_QUAD_WRITE, SPI_START_QUAD_READ);
  return adr_test_end();
}
