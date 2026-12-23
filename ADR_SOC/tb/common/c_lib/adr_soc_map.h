/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_soc_map.h
 Module/class Name             : SoC address map for C tests
 Author                        : Vijay Bogati
 Description                   : Base addresses, register offsets, bit fields and interrupt sources of every block
***************************************************************/

// ADR SoC - address map for the bare-metal C tests, shared by the Verilator and UVM benches.
// Only data here: base addresses, register byte offsets from the base, bit fields and PLIC
// source numbers. Tests access registers with the common functions in adr_reg.h, for example
//   reg_write32(I2C_BASE + I2C_PRESCALE, 8);
//   reg_read32(DMA_BASE + DMA_CH(2) + DMA_STATUS);
// Naming: <BLOCK>_BASE, <BLOCK>_<REGISTER> (offset), <BLOCK>_<REGISTER>_<FIELD> (bits),
// SRC_<BLOCK> (PLIC source). Keep it in step with docs/pdf/ADR_ADDRESS_MAP.pdf.
#ifndef ADR_SOC_MAP_H
#define ADR_SOC_MAP_H

// ---------------------------------------------------------------------------
// Memories and core-local blocks
// ---------------------------------------------------------------------------
#define DEBUG_MEM_BASE  0x00000000UL
#define DEBUG_DATA0     0x380          // abstract data 0 (held at 0 while dmactive = 0)
#define ROM_BASE        0x00010000UL
#define SRAM_BASE       0x80000000UL
#define DDR_BASE        0x90000000UL
#define DDR_SIZE        0x02000000UL
#define UNCACHED_OFFSET 0x100000000UL  // uncached alias of the cached regions

// Areas the tests use in SRAM.
#define TEST_AREA_A     0x80040000UL   // source / transmit buffers
#define TEST_AREA_B     0x80050000UL   // destination / receive buffers
#define MAILBOX_BASE    0x80070000UL   // survives a reset of the SoC (64-bit words)
#define MB_READY        0x000
#define MB_SPIN         0x008
#define MB_SBA_TARGET   0x100
#define MB_DONE         0x200
#define MB_BOOT_COUNT   0x300
#define MB_FAILURES     0x308
#define MB_REACHED      0x310
#define MB_BOOT_GO      0x480   // boot pins 0: the debugger writes BOOT_GO_VALUE here to start the program
#define MB_BOOT_CHECK   0x488   // boot_debug: a word the debugger writes over the system bus before go
#define BOOT_GO_VALUE   0x60B007ADB0071E5DULL   // also in boot_rom.S and both benches
#define BOOT_CHECK_VALUE 0xDB6C0DE5A1B2C3D4ULL
#define BOOT_MAGIC      0x41445242U             // "ADRB", word 0 of a QSPI boot image (boot_rom.S)

// Addresses that answer with a bus error.
#define UNMAPPED_ADDR   0x40000000UL
#define EMPTY_SLOT_ADDR 0x10080000UL

// CLINT
#define CLINT_BASE      0x02000000UL
#define CLINT_MSIP      0x0000
#define CLINT_MTIMECMP  0x4000         // 64 bits
#define CLINT_MTIME     0xBFF8         // 64 bits
#define MTIMECMP_NEVER  0xFFFFFFFFFFFFFFFFUL

// PLIC. Context 0 is machine mode, context 1 supervisor.
#define PLIC_BASE        0x0C000000UL
#define PLIC_PRIORITY(s) (4 * (s))
#define PLIC_PENDING     0x1000
#define PLIC_ENABLE(c)   (0x2000 + 0x80 * (c))
#define PLIC_THRESHOLD(c) (0x200000 + 0x1000 * (c))
#define PLIC_CLAIM(c)    (0x200004 + 0x1000 * (c))  // read claims, write completes
#define CTX_M 0
#define CTX_S 1

// PLIC sources
#define SRC_UART0  1
#define SRC_UART1  2
#define SRC_GPIO   3
#define SRC_TIMER0 4    // timers 0-7 are sources 4-11
#define SRC_SPI    12
#define SRC_QSPI   14
#define SRC_PWM0   15   // PWM timers 0-3 are sources 15-18
#define SRC_WDT    19
#define SRC_AES    20
#define SRC_BMON   21
#define SRC_DMA    22
#define SRC_I2C    23
#define SRC_ADC    24
#define SRC_OTP    25
#define SRC_AON    26
#define SRC_ETH    27
#define SRC_USB    28

// ---------------------------------------------------------------------------
// UART0, UART1 (16550, registers 4 bytes apart)
// ---------------------------------------------------------------------------
#define UART0_BASE 0x10000000UL
#define UART1_BASE 0x10001000UL
#define UART_THR   0x00   // write
#define UART_RBR   0x00   // read
#define UART_DLL   0x00   // with LCR.DLAB
#define UART_IER   0x04
#define UART_DLM   0x04   // with LCR.DLAB
#define UART_IIR   0x08   // read
#define UART_FCR   0x08   // write
#define UART_LCR   0x0C
#define UART_MCR   0x10
#define UART_LSR   0x14
#define UART_MSR   0x18
#define UART_SCR   0x1C
#define UART_IER_RX_DATA  0x01
#define UART_IER_THRE     0x02
#define UART_IER_LINE     0x04   // receiver line status (errors, break)
#define UART_IIR_ID_MASK  0x0F   // interrupt identification, bit 0 = no interrupt pending
#define UART_IIR_LINE     0x06   // receiver line status
#define UART_FCR_FIFO_EN  0x01
#define UART_FCR_RX_RESET 0x02
#define UART_FCR_TX_RESET 0x04
#define UART_LCR_8N1      0x03
#define UART_LCR_PARITY   0x08   // parity bit on
#define UART_LCR_EVEN     0x10   // even parity (with UART_LCR_PARITY)
#define UART_LCR_DLAB     0x80
#define UART_LSR_DATA_READY 0x01
#define UART_LSR_OVERRUN  0x02
#define UART_LSR_PARITY   0x04
#define UART_LSR_FRAMING  0x08
#define UART_LSR_BREAK    0x10
#define UART_LSR_ERRORS   0x1E   // overrun, parity, framing, break
#define UART_LSR_THRE     0x20
#define UART_LSR_TX_IDLE  0x40
#define UART_LSR_FIFO_ERR 0x80   // an error byte is in the receive FIFO

// ---------------------------------------------------------------------------
// GPIO
// ---------------------------------------------------------------------------
#define GPIO_BASE      0x10002000UL
#define GPIO_DIR       0x00
#define GPIO_EN        0x04
#define GPIO_IN        0x08
#define GPIO_OUT       0x0C
#define GPIO_SET       0x10
#define GPIO_CLR       0x14
#define GPIO_INT_EN    0x18
#define GPIO_INT_TYPE  0x1C
#define GPIO_INT_STAT  0x24
#define GPIO_TYPE_FALL 0U
#define GPIO_TYPE_RISE 1U
#define GPIO_TYPE_BOTH 2U

// ---------------------------------------------------------------------------
// Timers (8, 0x10 apart)
// ---------------------------------------------------------------------------
#define TIMER_BASE        0x10003000UL
#define TIMER(k)          (0x10 * (k))
#define TIMER_COUNT       0x0
#define TIMER_CTRL        0x4
#define TIMER_CMP         0x8
#define TIMER_CTRL_ENABLE 0x1U
#define TIMER_CTRL_PRESCALE(p) ((uint32_t)(p) << 3)
#define NUM_TIMERS        8

// ---------------------------------------------------------------------------
// SPI and QSPI (same register layout)
// ---------------------------------------------------------------------------
#define SPI_BASE   0x10004000UL
#define QSPI_BASE  0x10006000UL
#define SPI_STATUS 0x00
#define SPI_CLKDIV 0x04
#define SPI_CMD    0x08
#define SPI_ADDR   0x0C
#define SPI_LEN    0x10
#define SPI_DUMMY  0x14
#define SPI_TXFIFO 0x18
#define SPI_RXFIFO 0x20
#define SPI_START_READ       0x1U
#define SPI_START_WRITE      0x2U
#define SPI_START_QUAD_READ  0x4U
#define SPI_START_QUAD_WRITE 0x8U
#define SPI_STATUS_IDLE      0x1U
#define SPI_RX_COUNT(status) (((status) >> 16) & 0xFFU)
// Commands understood by the bench's SPI flash/memory model.
#define FLASH_READ_ID 0x9FU
#define FLASH_READ    0x03U
#define FLASH_WRITE   0x02U

// ---------------------------------------------------------------------------
// I2C
// ---------------------------------------------------------------------------
#define I2C_BASE       0x10007000UL
#define I2C_STATUS     0x00
#define I2C_COMMAND    0x04
#define I2C_DATA       0x08
#define I2C_PRESCALE   0x0C
#define I2C_IRQ_ENABLE 0x10
#define I2C_IRQ_STATUS 0x14
#define I2C_STATUS_BUSY      (1U << 0)
#define I2C_STATUS_MISS_ACK  (1U << 3)
#define I2C_STATUS_CMD_EMPTY (1U << 8)
#define I2C_STATUS_WR_EMPTY  (1U << 11)
#define I2C_STATUS_RD_EMPTY  (1U << 14)
#define I2C_STATUS_IDLE      (I2C_STATUS_CMD_EMPTY | I2C_STATUS_WR_EMPTY | I2C_STATUS_RD_EMPTY)
#define I2C_CMD_START  (1U << 8)
#define I2C_CMD_READ   (1U << 9)
#define I2C_CMD_WRITE  (1U << 10)
#define I2C_CMD_STOP   (1U << 12)
#define I2C_DATA_VALID (1U << 8)
#define I2C_DATA_LAST  (1U << 9)
#define I2C_IRQ_DONE     (1U << 0)
#define I2C_IRQ_MISS_ACK (1U << 1)
#define I2C_IRQ_RX_READY (1U << 2)
#define I2C_IRQ_OVERFLOW (1U << 3)
// Bench devices
#define I2C_DEVICE    0x50   // the bench's I2C memory
#define I2C_NO_DEVICE 0x60   // nothing answers

// ---------------------------------------------------------------------------
// PWM (4 timers, 0x40 apart; channels 0 and 1 of each drive the 8 outputs)
// ---------------------------------------------------------------------------
#define PWM_BASE        0x10009000UL
#define PWM_TIM(t)      (0x40 * (t))   // channel thresholds CH_TH(0..3); outputs use 0 and 1
#define PWM_CMD         0x00
#define PWM_CFG         0x04
#define PWM_TH          0x08
#define PWM_CH_TH(c)    (0x0C + 4 * (c))
#define PWM_COUNTER     0x2C
#define PWM_EVENT_CFG   0x100
#define PWM_CLK_EN      0x104
#define PWM_CMD_START   0x01U
#define PWM_CMD_STOP    0x02U
#define PWM_CMD_UPDATE  0x04U
#define PWM_CMD_RESET   0x08U
#define PWM_CFG_SAWTOOTH (1U << 12)
#define PWM_CFG_PRESC(p) ((uint32_t)(p) << 16)
#define PWM_OP_SET_THEN_RESET (2U << 16)  // high from the threshold to the end of the period
#define NUM_PWM_TIMERS  4

// ---------------------------------------------------------------------------
// Watchdog
// ---------------------------------------------------------------------------
#define WDT_BASE   0x1000A000UL
#define WDT_CTRL   0x00
#define WDT_LOAD   0x04
#define WDT_COUNT  0x08
#define WDT_KICK   0x0C
#define WDT_STATUS 0x10
#define WDT_KEY    0x5AFEC0DEU

// ---------------------------------------------------------------------------
// AES
// ---------------------------------------------------------------------------
#define AES_BASE   0x1000B000UL
#define AES_CTRL   0x00
#define AES_STATUS 0x04
#define AES_IRQ_EN 0x08
#define AES_KEY(i) (0x10 + 4 * (i))
#define AES_IN(i)  (0x30 + 4 * (i))
#define AES_OUT(i) (0x40 + 4 * (i))
#define AES_CTRL_START   1U
#define AES_CTRL_DECRYPT 2U
#define AES_CTRL_KEY(n)  ((uint32_t)(n) << 2)
#define AES_STATUS_BUSY  1U
#define AES_STATUS_DONE  2U

// ---------------------------------------------------------------------------
// Bus monitor
// ---------------------------------------------------------------------------
#define BMON_BASE    0x1000C000UL
#define BMON_STATUS  0x00
#define BMON_ADDR_LO 0x04
#define BMON_ADDR_HI 0x08
#define BMON_IRQ_EN  0x0C
#define BMON_READ_ERROR_CPU  (1U << 0)
#define BMON_READ_ERROR_DMA  (1U << 2)
#define BMON_READ_ERROR_ETH  (1U << 3)
#define BMON_WRITE_ERROR_CPU (1U << 4)
#define BMON_WRITE_ERROR_DMA (1U << 6)
#define BMON_WRITE_ERROR_ETH (1U << 7)
#define BMON_CLEAR_ALL       0xFFU

// ---------------------------------------------------------------------------
// System control
// ---------------------------------------------------------------------------
#define SYS_BASE      0x1000D000UL
#define SYS_CHIP_ID   0x00
#define SYS_VERSION   0x04
#define SYS_CAUSE     0x08
#define SYS_RESET     0x0C
#define SYS_SCRATCH0  0x10
#define SYS_SCRATCH1  0x14
#define SYS_BOOT_PINS 0x18
#define SYS_CLK_EN    0x1C
#define SYS_CAUSE_POWER_ON 1U
#define SYS_CAUSE_DEBUG    2U
#define SYS_CAUSE_WATCHDOG 4U
#define SYS_CAUSE_SOFTWARE 8U
#define SYS_SOFT_RESET_KEY 0x52535421U
#define SYS_CLK_UART1 (1U << 0)   // CLK_EN bits: each gates one peripheral's clock and APB slot
#define SYS_CLK_SPI   (1U << 1)
#define SYS_CLK_QSPI  (1U << 3)
#define SYS_CLK_I2C   (1U << 4)
#define SYS_CLK_PWM   (1U << 6)
#define SYS_CLK_GPIO  (1U << 7)
#define SYS_CLK_TIMER (1U << 8)
#define SYS_CLK_AES   (1U << 9)
#define SYS_CLK_ADC   (1U << 10)
#define SYS_CLK_FREE  ((1U << 2) | (1U << 5))   // bits with no block behind them

// ---------------------------------------------------------------------------
// DMA (4 channels, 0x20 apart)
// ---------------------------------------------------------------------------
#define DMA_BASE   0x1000E000UL
#define DMA_CH(ch) (0x20 * (ch))
#define DMA_SRC_LO 0x00
#define DMA_SRC_HI 0x04
#define DMA_DST_LO 0x08
#define DMA_DST_HI 0x0C
#define DMA_LEN    0x10
#define DMA_CTRL   0x14
#define DMA_STATUS 0x18
#define DMA_CTRL_START    1U
#define DMA_CTRL_IRQ_EN   2U
#define DMA_STATUS_BUSY   1U
#define DMA_STATUS_DONE   2U
#define DMA_STATUS_ERROR  4U
#define NUM_DMA_CHANNELS  4

// ---------------------------------------------------------------------------
// Pin mux, ADC, OTP, always-on timer
// ---------------------------------------------------------------------------
#define MUX_BASE  0x10010000UL
#define MUX_LOW   0x00
#define MUX_HIGH  0x04

#define ADC_BASE   0x10011000UL
#define ADC_CTRL   0x00
#define ADC_STATUS 0x04
#define ADC_DATA   0x08
#define ADC_DIV    0x0C
#define ADC_CTRL_START 1U
#define ADC_CTRL_CH1   2U
#define ADC_CTRL_IRQ   4U
#define ADC_STATUS_DONE 2U

#define OTP_BASE   0x10012000UL
#define OTP_ADDR   0x00
#define OTP_WDATA  0x04
#define OTP_RDATA  0x08
#define OTP_CMD    0x0C
#define OTP_KEY    0x10
#define OTP_STATUS 0x14
#define OTP_IRQ_EN 0x18
#define OTP_CMD_READ    1U
#define OTP_CMD_PROGRAM 2U
#define OTP_STATUS_BUSY  1U
#define OTP_STATUS_DONE  2U
#define OTP_STATUS_ERROR 4U
#define OTP_PROGRAM_KEY  0x4F545021U

#define AON_BASE     0x10013000UL
#define AON_CTRL     0x00
#define AON_COUNT_LO 0x04
#define AON_CMP_LO   0x0C
#define AON_CMP_HI   0x10
#define AON_STATUS   0x14

// ---------------------------------------------------------------------------
// Ethernet
// ---------------------------------------------------------------------------
#define ETH_BASE       0x10014000UL
#define ETH_CTRL       0x00
#define ETH_STATUS     0x04
#define ETH_TX_ADDR_LO 0x08
#define ETH_TX_ADDR_HI 0x0C
#define ETH_TX_LEN     0x10
#define ETH_TX_START   0x14
#define ETH_RX_ADDR_LO 0x18
#define ETH_RX_ADDR_HI 0x1C
#define ETH_RX_SIZE    0x20
#define ETH_RX_START   0x24
#define ETH_RX_LEN     0x28
#define ETH_CTRL_TX_EN  (1U << 0)
#define ETH_CTRL_RX_EN  (1U << 1)
#define ETH_CTRL_RX_IRQ (1U << 3)
#define ETH_ST_TX_BUSY  (1U << 0)
#define ETH_ST_TX_DONE  (1U << 1)
#define ETH_ST_TX_ERROR (1U << 2)
#define ETH_ST_RX_BUSY  (1U << 3)
#define ETH_ST_RX_DONE  (1U << 4)
#define ETH_ST_RX_ERROR (1U << 5)
#define ETH_ST_BAD_FRAME (1U << 6)   // a received frame was dropped (bad FCS or a bad block)
#define ETH_ST_TX_DROPPED (1U << 7)  // a frame to send was dropped (bus error, or over 4096 bytes)
#define ETH_ST_CLEAR    0xF6U
#define ETH_ST_BLOCK_LOCK (1U << 8)
#define ETH_ST_HIGH_BER   (1U << 9)
#define ETH_ST_LINK_GOOD  (1U << 10)

// ---------------------------------------------------------------------------
// USB device
// ---------------------------------------------------------------------------
#define USB_BASE          0x10015000UL
#define USB_INTR_STATE    0x00
#define USB_INTR_ENABLE   0x04
#define USB_CTRL          0x10
#define USB_EP_OUT_ENABLE 0x14
#define USB_EP_IN_ENABLE  0x18
#define USB_STAT          0x1C
#define USB_AV_OUT        0x20
#define USB_AV_SETUP      0x24
#define USB_RX_FIFO       0x28
#define USB_RX_EN_SETUP   0x2C
#define USB_RX_EN_OUT     0x30
#define USB_IN_SENT       0x38
#define USB_CONFIG_IN(ep) (0x44 + 4 * (ep))
#define USB_BUFFER(id, w) (0x800 + 64 * (id) + 4 * (w))
#define USB_STAT_FRAME(s)  ((s) & 0x7FFU)
#define USB_STAT_SENSE     (1U << 15)
#define USB_STAT_RX_EMPTY  (1U << 31)
#define USB_RX_BUFFER(r)   ((r) & 0x1FU)
#define USB_RX_SIZE(r)     (((r) >> 8) & 0x7FU)
#define USB_RX_SETUP       (1U << 19)
#define USB_RX_EP(r)       (((r) >> 20) & 0xFU)
#define USB_CONFIG_RDY     (1U << 31)
#define USB_INTR_PKT_RECEIVED (1U << 0)

// ---------------------------------------------------------------------------
// DDR4 controller
// ---------------------------------------------------------------------------
#define DDR_CTRL_BASE     0x10020000UL
#define DDR_DFII_CONTROL  0x1000

#endif
