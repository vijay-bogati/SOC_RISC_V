/***************************************************************
 Project name                  : ADR SoC
 File Name                     : serial.c
 Module/class Name             : main (test 'serial')
 Author                        : Vijay Bogati
 Description                   : Serial bus test: SPI, QSPI and I2C, against testbench devices
***************************************************************/

// ADR SoC - serial bus test: SPI, QSPI and I2C, against testbench devices.
// Each SPI bus has a memory model on chip select 0, and the I2C bus a one-byte register
// device. Nothing is connected to the other chip selects or I2C addresses.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
//
// One SPI transfer, as written out below:
//   CMD = command << 24, ADDR = address << 8, LEN = 8 | addr_bits << 8 | data_bits << 16,
//   DUMMY = 0, [TXFIFO = data], STATUS = start | 1 << (8 + chip select),
//   short pause, wait for STATUS.IDLE, [wait for an RX count, then read RXFIFO].

#include "adr_lib.h"

#define I2C I2C_BASE
#define PAUSE 40  // delay loops before polling a status that only changes after the start

static void test_spi_buses(void) {
  static const struct {
    uint64_t base;
    uint32_t id, source;
    const char *id_name, *data_name, *addr_name, *cs_name, *irq_name;
  } buses[] = {
      {SPI_BASE, 0xA10001, SRC_SPI, "SPI reads the device ID", "SPI writes and reads",
       "SPI addresses are independent", "SPI chip select 1 is not the device",
       "SPI end-of-transfer interrupt"},
      {QSPI_BASE, 0xA10003, SRC_QSPI, "QSPI reads the device ID on one line",
       "QSPI writes and reads on one line", "QSPI addresses are independent",
       "QSPI chip select 1 is not the device", "QSPI end-of-transfer interrupt"},
  };
  for (int b = 0; b < 2; b++) {
    const uint64_t spi = buses[b].base;
    uint32_t data = 0;
    int ok;
    reg_write32(spi + SPI_CLKDIV, 3);

    // Read the device ID (command only, 24 data bits) on chip select 0.
    reg_write32(spi + SPI_CMD, FLASH_READ_ID << 24);
    reg_write32(spi + SPI_ADDR, 0);
    reg_write32(spi + SPI_LEN, 8U | (24U << 16));
    reg_write32(spi + SPI_DUMMY, 0);
    reg_write32(spi + SPI_STATUS, SPI_START_READ | (1U << 8));
    delay_loops(PAUSE);
    ok = reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
    WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
    ok = ok && SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0;
    if (ok) data = reg_read32(spi + SPI_RXFIFO);
    check(buses[b].id_name, ok && (data & 0xFFFFFF) == buses[b].id);

    // Write a word at two addresses, read both back: the second must not overwrite the first.
    static const uint32_t address[2] = {0x10, 0x20};
    static const uint32_t value[2] = {0x11223344, 0xA5C3F00F};
    int good[2];
    for (int w = 0; w < 2; w++) {
      reg_write32(spi + SPI_CMD, FLASH_WRITE << 24);
      reg_write32(spi + SPI_ADDR, address[w] << 8);
      reg_write32(spi + SPI_LEN, 8U | (24U << 8) | (32U << 16));
      reg_write32(spi + SPI_DUMMY, 0);
      reg_write32(spi + SPI_TXFIFO, value[w]);
      reg_write32(spi + SPI_STATUS, SPI_START_WRITE | (1U << 8));
      delay_loops(PAUSE);
      good[w] = reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
      reg_write32(spi + SPI_CMD, FLASH_READ << 24);
      reg_write32(spi + SPI_ADDR, address[w] << 8);
      reg_write32(spi + SPI_LEN, 8U | (24U << 8) | (32U << 16));
      reg_write32(spi + SPI_DUMMY, 0);
      reg_write32(spi + SPI_STATUS, SPI_START_READ | (1U << 8));
      delay_loops(PAUSE);
      good[w] = good[w] && reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
      WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
      good[w] = good[w] && SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0 &&
                reg_read32(spi + SPI_RXFIFO) == value[w];
      if (w == 0) check(buses[b].data_name, good[0]);
    }
    reg_write32(spi + SPI_CMD, FLASH_READ << 24);
    reg_write32(spi + SPI_ADDR, address[0] << 8);
    reg_write32(spi + SPI_LEN, 8U | (24U << 8) | (32U << 16));
    reg_write32(spi + SPI_DUMMY, 0);
    reg_write32(spi + SPI_STATUS, SPI_START_READ | (1U << 8));
    delay_loops(PAUSE);
    ok = good[1] && reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
    WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
    ok = ok && SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0 &&
         reg_read32(spi + SPI_RXFIFO) == value[0];
    check(buses[b].addr_name, ok);

    // Chip select 1 has no device, so the data lines stay low.
    data = 0xFFFFFFFF;
    reg_write32(spi + SPI_CMD, FLASH_READ_ID << 24);
    reg_write32(spi + SPI_ADDR, 0);
    reg_write32(spi + SPI_LEN, 8U | (24U << 16));
    reg_write32(spi + SPI_DUMMY, 0);
    reg_write32(spi + SPI_STATUS, SPI_START_READ | (1U << 9));
    delay_loops(PAUSE);
    ok = reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
    WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
    ok = ok && SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0;
    if (ok) data = reg_read32(spi + SPI_RXFIFO);
    check(buses[b].cs_name, ok && (data & 0xFFFFFF) == 0);

    // End of transfer raises the interrupt. Earlier transfers already latched this edge
    // source; irq_enable_only drops that before the real test.
    irq_enable_only(buses[b].source);
    reg_write32(spi + SPI_CMD, FLASH_READ_ID << 24);
    reg_write32(spi + SPI_ADDR, 0);
    reg_write32(spi + SPI_LEN, 8U | (24U << 16));
    reg_write32(spi + SPI_DUMMY, 0);
    reg_write32(spi + SPI_STATUS, SPI_START_READ | (1U << 8));
    delay_loops(PAUSE);
    ok = reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
    WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
    ok = ok && SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0;
    if (ok) (void)reg_read32(spi + SPI_RXFIFO);
    WAIT_FOR(irq_count != 0);
    irq_disable(buses[b].source);
    check(buses[b].irq_name, ok && irq_count == 1 && irq_last_id == buses[b].source);
  }
}

// QSPI on four lines: read the ID, write and read on four lines, write on four and read on one.
static void test_qspi_quad(void) {
  const uint64_t spi = QSPI_BASE;
  uint32_t data = 0;
  reg_write32(spi + SPI_CMD, FLASH_READ_ID << 24);
  reg_write32(spi + SPI_ADDR, 0);
  reg_write32(spi + SPI_LEN, 8U | (24U << 16));
  reg_write32(spi + SPI_DUMMY, 0);
  reg_write32(spi + SPI_STATUS, SPI_START_QUAD_READ | (1U << 8));
  delay_loops(PAUSE);
  int ok = reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
  WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
  ok = ok && SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0;
  if (ok) data = reg_read32(spi + SPI_RXFIFO);
  check("QSPI reads ID on four lines", ok && (data & 0xFFFFFF) == 0xA10003);

  static const struct { const char *name; uint32_t address, value, read_start; } cases[] = {
      {"QSPI writes and reads on four lines", 0x40, 0xDEADBEEF, SPI_START_QUAD_READ},
      {"data written on four lines reads back on one", 0x50, 0x01234567, SPI_START_READ},
  };
  for (int c = 0; c < 2; c++) {
    reg_write32(spi + SPI_CMD, FLASH_WRITE << 24);
    reg_write32(spi + SPI_ADDR, cases[c].address << 8);
    reg_write32(spi + SPI_LEN, 8U | (24U << 8) | (32U << 16));
    reg_write32(spi + SPI_DUMMY, 0);
    reg_write32(spi + SPI_TXFIFO, cases[c].value);
    reg_write32(spi + SPI_STATUS, SPI_START_QUAD_WRITE | (1U << 8));
    delay_loops(PAUSE);
    ok = reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
    reg_write32(spi + SPI_CMD, FLASH_READ << 24);
    reg_write32(spi + SPI_ADDR, cases[c].address << 8);
    reg_write32(spi + SPI_LEN, 8U | (24U << 8) | (32U << 16));
    reg_write32(spi + SPI_DUMMY, 0);
    reg_write32(spi + SPI_STATUS, cases[c].read_start | (1U << 8));
    delay_loops(PAUSE);
    ok = ok && reg_poll32(spi + SPI_STATUS, SPI_STATUS_IDLE, SPI_STATUS_IDLE);
    WAIT_FOR(SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0);
    ok = ok && SPI_RX_COUNT(reg_read32(spi + SPI_STATUS)) != 0 &&
         reg_read32(spi + SPI_RXFIFO) == cases[c].value;
    check(cases[c].name, ok);
  }
}

// I2C: write one byte to the device, read it back; twice with different values.
static void test_i2c_bus(void) {
  static const struct { const char *name; uint32_t value; } cases[] = {
      {"I2C writes and reads the device", 0x5A},
      {"I2C reads a new value", 0x5A ^ 0xFF},
  };
  reg_write32(I2C + I2C_PRESCALE, 8);
  for (int c = 0; c < 2; c++) {
    reg_write32(I2C + I2C_DATA, cases[c].value | I2C_DATA_LAST);
    reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | I2C_CMD_START | I2C_CMD_WRITE | I2C_CMD_STOP);
    delay_loops(PAUSE);
    int ok = reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
    reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | I2C_CMD_START | I2C_CMD_READ | I2C_CMD_STOP);
    delay_loops(PAUSE);
    ok = ok && reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
    uint32_t data = 0;
    for (int i = 0; ok && i < 1000 && !(data & I2C_DATA_VALID); i++) data = reg_read32(I2C + I2C_DATA);
    check(cases[c].name, ok && (data & I2C_DATA_VALID) && (data & 0xFF) == cases[c].value);
  }
  reg_check_mask32("no missed ACK on a good transfer", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK, 0);

  // No device answers this address.
  reg_write32(I2C + I2C_DATA, 0x00 | I2C_DATA_LAST);
  reg_write32(I2C + I2C_COMMAND, I2C_NO_DEVICE | I2C_CMD_START | I2C_CMD_WRITE | I2C_CMD_STOP);
  delay_loops(PAUSE);
  reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY, 0);
  reg_check_mask32("I2C reports a missed ACK", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK,
                   I2C_STATUS_MISS_ACK);
  reg_write32(I2C + I2C_STATUS, I2C_STATUS_MISS_ACK);  // write 1 to clear
  reg_check_mask32("I2C missed ACK clears", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK, 0);
}

// These APB slots have no block, so reads must return the bridge's empty-slot data.
static void test_free_slots(void) {
  const uint32_t empty_slot_data = 0xDEA110C8U;
  uint32_t first = reg_read32(0x10005000UL);
  uint32_t second = reg_read32(0x10008000UL);
  uint32_t third = reg_read32(0x1000F000UL);
  check("free slots return error data",
        first == empty_slot_data && second == empty_slot_data && third == empty_slot_data);
}

int main(void) {
  adr_test_begin("ADR SoC serial bus test");
  test_spi_buses();
  test_qspi_quad();
  test_i2c_bus();
  test_free_slots();
  return adr_test_end();
}
