/***************************************************************
 Project name                  : ADR SoC
 File Name                     : reg_readonly.c
 Module/class Name             : Register protection test
 Author                        : Vijay Bogati
 Description                   : Writes that must change nothing: read-only and unused offsets, busy blocks, bytes not selected
***************************************************************/

// UVM bench only (tb/uvm/c_tests); fills the register-decode branches the other tests leave.
#include "adr_lib.h"

// A write to a read-only or unused offset leaves it as it was.
static void test_read_only(void) {
  static const struct { const char *name; uint64_t addr; } regs[] = {
      {"chip ID", SYS_BASE + SYS_CHIP_ID},
      {"version", SYS_BASE + SYS_VERSION},
      {"always-on timer count (stopped)", AON_BASE + AON_COUNT_LO},
      {"always-on timer count, high word", AON_BASE + AON_COUNT_LO + 4},
      {"watchdog count (stopped)", WDT_BASE + WDT_COUNT},
      {"DMA unused offset", DMA_BASE + 0x1C},
      {"AES output word", AES_BASE + 0x40},
      {"ADC result", ADC_BASE + ADC_DATA},
      {"OTP read data", OTP_BASE + OTP_RDATA},
      {"Ethernet received length", ETH_BASE + ETH_RX_LEN},
  };
  reg_write32(AON_BASE + AON_CTRL, 0);
  reg_write32(WDT_BASE + WDT_CTRL, 0);
  delay_loops(50);
  for (uint32_t i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
    uint32_t before = reg_read32(regs[i].addr);
    reg_write32(regs[i].addr, ~before);
    check_value(regs[i].name, reg_read32(regs[i].addr), before);
  }
}

// The I2C registers honour byte writes: a byte not selected keeps its value.
static void test_byte_writes(void) {
  reg_write32(I2C_BASE + I2C_PRESCALE, 0x1234);
  reg_write8(I2C_BASE + I2C_PRESCALE, 0xA5);
  check_value("I2C PRESCALE low byte alone", reg_read32(I2C_BASE + I2C_PRESCALE), 0x12A5);
  reg_write8(I2C_BASE + I2C_PRESCALE + 1, 0x5A);
  check_value("I2C PRESCALE high byte alone", reg_read32(I2C_BASE + I2C_PRESCALE), 0x5AA5);
  reg_write32(I2C_BASE + I2C_IRQ_ENABLE, 0x5);
  reg_write8(I2C_BASE + I2C_IRQ_ENABLE + 1, 0xFF);
  check_value("I2C IRQ_ENABLE kept by a write to another byte", reg_read32(I2C_BASE + I2C_IRQ_ENABLE), 0x5);
  reg_write32(I2C_BASE + I2C_IRQ_ENABLE, 0);
  // COMMAND: the address byte alone, or command bits of 0, start nothing.
  reg_write8(I2C_BASE + I2C_COMMAND, I2C_DEVICE);
  reg_write8(I2C_BASE + I2C_COMMAND + 1, 0);
  delay_loops(50);
  check_value("I2C stays idle without a command bit", reg_read32(I2C_BASE + I2C_STATUS), I2C_STATUS_IDLE);
  reg_write32(I2C_BASE + I2C_PRESCALE, 1);
  // Pin mux: byte lanes honoured. Encoding 3 is GPIO like 0, so no pad changes function.
  const uint32_t mux0 = reg_read32(MUX_BASE);
  reg_write32(MUX_BASE, 0);
  reg_write8(MUX_BASE + 1, 0xFF);
  check_value("pin mux byte 1 alone", reg_read32(MUX_BASE), 0xFF00);
  reg_write8(MUX_BASE, 0xFF);
  check_value("pin mux byte 0 alone", reg_read32(MUX_BASE), 0xFFFF);
  reg_write32(MUX_BASE, mux0);
}

// OTP: writes while a read runs do not disturb it; a command of 0 and status writes of 0 do nothing.
static void test_otp(void) {
  const uint64_t otp = OTP_BASE;
  reg_write32(otp + OTP_ADDR, 0);
  reg_write32(otp + OTP_CMD, 1);
  reg_poll32(otp + OTP_STATUS, 0x3, 0x2);
  uint32_t word = reg_read32(otp + OTP_RDATA);
  reg_write32(otp + OTP_CMD, 1);
  reg_write32(otp + OTP_ADDR, 31);
  reg_write32(otp + OTP_WDATA, 0xFFFFFFFF);
  reg_write32(otp + OTP_CMD, 1);
  reg_poll32(otp + OTP_STATUS, 0x3, 0x2);
  check_value("OTP read is not disturbed by writes during it", reg_read32(otp + OTP_RDATA), word);
  reg_write32(otp + OTP_STATUS, 0);
  check_value("OTP done kept on a status write of 0", reg_read32(otp + OTP_STATUS) & 0x7, 0x2);
  reg_write32(otp + OTP_STATUS, 0x6);
  check_value("OTP done cleared by a write of 1", reg_read32(otp + OTP_STATUS) & 0x7, 0);
  reg_write32(otp + OTP_CMD, 0);
  check_value("OTP command 0 ends at once with an error", reg_read32(otp + OTP_STATUS) & 0x7, 0x6);
  reg_write32(otp + OTP_STATUS, 0x6);
}

int main(void) {
  adr_test_begin("ADR SoC register protection test");
  test_read_only();
  test_byte_writes();
  test_otp();
  return adr_test_end();
}
