/***************************************************************
 Project name                  : ADR SoC
 File Name                     : boot_qspi.c
 Module/class Name             : main (test 'boot_qspi')
 Author                        : Vijay Bogati
 Description                   : Boot from QSPI flash (boot pins 1): the boot ROM copied this program from flash to an empty SRAM
***************************************************************/

// Run with +boot_pins=1, the program only in QSPI flash (scripts/mk_flash_image.py) and SRAM not
// preloaded (Makefile SRAM_HEX_boot_qspi). Reaching main() already shows the copy worked; the checks
// confirm the pins and compare SRAM with the flash image word by word over QSPI.

#include "adr_lib.h"

#define QSPI QSPI_BASE

static uint32_t flash_word(uint32_t address) {
  reg_write32(QSPI + SPI_CMD, FLASH_READ << 24);
  reg_write32(QSPI + SPI_ADDR, address << 8);
  reg_write32(QSPI + SPI_LEN, 8U | (24U << 8) | (32U << 16));
  reg_write32(QSPI + SPI_DUMMY, 0);
  reg_write32(QSPI + SPI_STATUS, SPI_START_READ | (1U << 8));
  WAIT_FOR(SPI_RX_COUNT(reg_read32(QSPI + SPI_STATUS)) != 0);
  return reg_read32(QSPI + SPI_RXFIFO);
}

int main(void) {
  adr_test_begin("ADR SoC boot from QSPI flash test");
  check_value("boot pins select the QSPI flash", reg_read32(SYS_BASE + SYS_BOOT_PINS) & 3U, 1);
  check_value("flash holds the boot image header", flash_word(0), BOOT_MAGIC);
  uint32_t length = flash_word(4);
  check("image length is sane", length >= 256 && length <= 0x10000 - 8 && (length & 3) == 0);
  // Code only: data and bss words change once the program runs. 64 words from the start.
  int same = 1;
  for (uint32_t a = 0; a < 256; a += 4) same &= flash_word(8 + a) == reg_read32(0x80000000UL + a);
  check("SRAM holds the image copied from flash", same);
  return adr_test_end();
}
