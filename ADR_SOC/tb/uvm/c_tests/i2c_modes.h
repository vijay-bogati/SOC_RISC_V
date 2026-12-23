/***************************************************************
 Project name                  : ADR SoC
 File Name                     : i2c_modes.h
 Module/class Name             : I2C mode checks
 Author                        : Vijay Bogati
 Description                   : I2C transfers of several bytes, repeated START, missing acknowledges; shared by i2c_modes and i2c_stretch_*
***************************************************************/

// The board's device at 0x50 holds one byte: a write of several bytes leaves the last one, and a
// read of several returns it each time. Built with I2C_NACK_TEST, the bench runs with
// +i2c_nack_byte=9: the device does not acknowledge the ninth byte of a write (only a 9-byte
// write reaches it). The I2C scoreboard compares every byte on the bus with the registers.
#include "adr_lib.h"

#define I2C I2C_BASE
#define I2C_CMD_WRITE_MULTIPLE (1U << 11)

static int wait_idle(void) {
  delay_loops(40);
  return reg_poll32(I2C + I2C_STATUS, I2C_STATUS_BUSY | I2C_STATUS_CMD_EMPTY, I2C_STATUS_CMD_EMPTY);
}

static void queue_write(uint32_t seed, uint32_t n, uint32_t flags) {
  for (uint32_t i = 0; i < n; i++)
    reg_write32(I2C + I2C_DATA, ((seed + i) & 0xFF) | (i == n - 1 ? I2C_DATA_LAST : 0));
  reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | I2C_CMD_START | I2C_CMD_WRITE_MULTIPLE | flags);
}

static void queue_read(uint32_t n) {
  for (uint32_t i = 0; i < n; i++)
    reg_write32(I2C + I2C_COMMAND, I2C_DEVICE | (i == 0 ? I2C_CMD_START : 0) | I2C_CMD_READ |
                                       (i == n - 1 ? I2C_CMD_STOP : 0));
}

static int take_bytes(uint32_t n, uint32_t expected) {
  int ok = 1;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t data = 0;
    for (int k = 0; k < 1000 && !(data & I2C_DATA_VALID); k++) data = reg_read32(I2C + I2C_DATA);
    ok &= (data & I2C_DATA_VALID) && (data & 0xFF) == expected;
  }
  return ok;
}

static void test_i2c_modes(void) {
  static const uint32_t length[3] = {1, 3, 6};
  static const char *const name[3] = {"1 byte", "3 bytes", "6 bytes"};
  reg_write32(I2C + I2C_PRESCALE, 8);
  for (int l = 0; l < 3; l++) {
    uint32_t n = length[l], seed = 0x21 + 0x40 * l;
    queue_write(seed, n, I2C_CMD_STOP);
    int ok = wait_idle();
    queue_read(n);
    ok &= wait_idle() && take_bytes(n, seed + n - 1);
    check_parts("I2C", name[l], "written and read", ok);
  }
  // Write, then read with no STOP between: the read begins with a repeated START.
  queue_write(0x90, 2, 0);
  queue_read(2);
  int ok = wait_idle() && take_bytes(2, 0x91);
  check("I2C repeated START between a write and a read", ok);
  reg_check_mask32("I2C no missed acknowledge so far", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK, 0);

  // A read from an address nobody answers: missed acknowledge, and the released bus reads 0xFF.
  reg_write32(I2C + I2C_COMMAND, I2C_NO_DEVICE | I2C_CMD_START | I2C_CMD_READ | I2C_CMD_STOP);
  ok = wait_idle() && take_bytes(1, 0xFF);
  check("I2C read from an absent device ends", ok);
  reg_check_mask32("and reports a missed acknowledge", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK, I2C_STATUS_MISS_ACK);
  reg_write32(I2C + I2C_STATUS, I2C_STATUS_MISS_ACK);
#ifdef I2C_NACK_TEST
  queue_write(0xB0, 9, I2C_CMD_STOP);
  check("I2C 9-byte write ends", wait_idle());
  reg_check_mask32("I2C a data byte without acknowledge is reported", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK,
                   I2C_STATUS_MISS_ACK);
  reg_write32(I2C + I2C_STATUS, I2C_STATUS_MISS_ACK);
  queue_write(0x5C, 1, I2C_CMD_STOP);
  ok = wait_idle();
  queue_read(1);
  ok &= wait_idle() && take_bytes(1, 0x5C);
  check("I2C works after it", ok);
  reg_check_mask32("I2C missed acknowledge stays clear", I2C + I2C_STATUS, I2C_STATUS_MISS_ACK, 0);
#endif
}
