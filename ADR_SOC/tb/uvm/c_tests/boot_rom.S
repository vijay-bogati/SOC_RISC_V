/***************************************************************
 Project name                  : ADR SoC
 File Name                     : boot_rom.S
 Module/class Name             : Boot ROM program
 Author                        : Vijay Bogati
 Description                   : Boot ROM: reads the boot pins, then starts the program in SRAM, copies it from QSPI flash first, or waits for the debugger
***************************************************************/

// Runs from the reset vector. BOOT_PINS[1:0] (system control 0x18) picks the flow:
//   2 or 3  the program is already in SRAM: jump to 0x8000_0000 (the benches' default, pins 0xA).
//   1       copy from QSPI flash, chip select 0, then jump. Flash layout, in 32-bit words as the QSPI
//           controller returns them (first byte in bits 31:24): word 0 = BOOT_MAGIC, word 1 = image
//           length in bytes, then the image from flash address 8. A bad magic stops here (wfi loop),
//           so the bench times out and the run fails.
//   0       wait for the debugger: poll the 64-bit mailbox word BOOT_GO until the debugger writes
//           BOOT_GO_VALUE over the system bus (after loading the program), then jump. The poll
//           reads the uncached alias, or it would keep hitting a stale cache line.
// Only registers are used: no stack, no RAM before the jump.

#define SYS_BASE        0x1000D000
#define SYS_BOOT_PINS   0x18
#define QSPI_BASE       0x10006000
#define SPI_STATUS      0x00
#define SPI_CLKDIV      0x04
#define SPI_CMD         0x08
#define SPI_ADDR        0x0C
#define SPI_LEN         0x10
#define SPI_DUMMY       0x14
#define SPI_RXFIFO      0x20
#define SRAM_BASE       0x80000000
#define BOOT_GO         0x180070480         // MAILBOX_BASE + MB_BOOT_GO (adr_soc_map.h), through the
                                            // uncached alias: the debugger writes memory, not the cache
#define BOOT_GO_VALUE   0x60B007ADB0071E5D  // also in adr_soc_map.h and both benches
#define BOOT_MAGIC      0x41445242          // "ADRB"

    .section .text
    .globl _start
_start:
    li    t0, SYS_BASE
    lw    t1, SYS_BOOT_PINS(t0)
    andi  t1, t1, 3
    li    t2, SRAM_BASE
    li    t3, 2
    bgeu  t1, t3, start_program
    beqz  t1, wait_debugger

    // ---- Pins 1: copy from QSPI flash ----
    li    s0, QSPI_BASE
    li    t3, 3
    sw    t3, SPI_CLKDIV(s0)
    li    a0, 0
    jal   ra, flash_word            // a1 = magic
    li    t3, BOOT_MAGIC
    bne   a1, t3, stop
    li    a0, 4
    jal   ra, flash_word            // a1 = length in bytes
    mv    s1, a1
    li    a0, 8
    li    s2, SRAM_BASE
copy:
    beqz  s1, copied
    jal   ra, flash_word
    sw    a1, 0(s2)
    addi  s2, s2, 4
    addi  a0, a0, 4
    addi  s1, s1, -4
    bgez  s1, copy                  // a length that is not a multiple of 4 copies the last word whole
copied:
    fence
    fence.i
    li    t2, SRAM_BASE
    j     start_program

    // ---- Pins 0: wait for the debugger ----
wait_debugger:
    li    t0, BOOT_GO
    li    t3, BOOT_GO_VALUE
1:  ld    t1, 0(t0)
    bne   t1, t3, 1b
    fence.i

start_program:
    jr    t2

stop:
    wfi
    j     stop

// One 32-bit read: FLASH_READ (0x03), 24-bit address a0, 32 data bits on one line. Result in a1.
// Uses t4 and t5; s0 = QSPI base.
flash_word:
    li    t4, 0x03000000
    sw    t4, SPI_CMD(s0)
    slli  t4, a0, 8
    sw    t4, SPI_ADDR(s0)
    li    t4, 8 | (24 << 8) | (32 << 16)
    sw    t4, SPI_LEN(s0)
    sw    zero, SPI_DUMMY(s0)
    li    t4, 1 | (1 << 8)          // start a read on chip select 0
    sw    t4, SPI_STATUS(s0)
2:  lw    t4, SPI_STATUS(s0)
    srli  t4, t4, 16
    andi  t4, t4, 0xFF              // words in the receive FIFO
    beqz  t4, 2b
    lw    a1, SPI_RXFIFO(s0)
    ret
