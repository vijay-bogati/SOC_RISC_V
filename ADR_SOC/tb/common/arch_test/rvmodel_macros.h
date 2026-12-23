/***************************************************************
 Project name                  : ADR SoC
 File Name                     : rvmodel_macros.h
 Module/class Name             : -
 Author                        : Vijay Bogati
 Description                   : ADR SoC model macros for the RISC-V architecture tests (both benches and Spike)
***************************************************************/
// Used for the self-checking build of each test (RVTEST_SELFCHECK): the expected values come from
// a run of the test's signature build on Spike, the reference model (scripts/arch_test.py), and
// the test compares every result against them as it runs. The image runs on the SoC (either
// bench) and on Spike; marchid tells them apart (CVA6 reports 3, Spike 5), and only on the SoC do
// these macros touch the SoC's UART0. Messages (a failing check's details, the summary line) go
// through the bench print port (UART0 offset 0x1C, see adr_lib.h) and appear in the log as
// "[TB] C PRINT: ...".
#ifndef ADR_RVMODEL_MACROS_H
#define ADR_RVMODEL_MACROS_H

#define STANDARD_SM_SUPPORTED

#define ADR_MARCHID_CVA6 3
#define ADR_UART0        0x10000000
#define ADR_TB_PRINT     (ADR_UART0 + 0x1C)

// tohost/fromhost: Spike's host interface; plain memory on the SoC.
#define RVMODEL_DATA_SECTION                                  \
  .pushsection .tohost,"aw",@progbits;                        \
  .balign 64; .global tohost; tohost: .dword 0;               \
  .balign 64; .global fromhost; fromhost: .dword 0;           \
  .popsection

// Console set-up on the SoC, as adr_test_begin() does: divisor 2, 8N1, FIFOs on.
#define RVMODEL_IO_INIT(_R1, _R2, _R3)                        \
  csrr _R1, marchid;                                          \
  li   _R2, ADR_MARCHID_CVA6;                                 \
  bne  _R1, _R2, 89f;                                         \
  li   _R1, ADR_UART0;                                        \
  sw   zero, 0x04(_R1);         /* IER */                     \
  li   _R2, 0x80;                                             \
  sw   _R2, 0x0C(_R1);          /* LCR: divisor latch */      \
  li   _R2, 2;                                                \
  sw   _R2, 0x00(_R1);          /* DLL */                     \
  sw   zero, 0x04(_R1);         /* DLM */                     \
  li   _R2, 0x03;                                             \
  sw   _R2, 0x0C(_R1);          /* LCR: 8N1 */                \
  li   _R2, 0x07;                                             \
  sw   _R2, 0x08(_R1);          /* FCR: FIFOs on, cleared */  \
89:

// A string through the bench print port (SoC only; Spike prints nothing).
#define RVMODEL_IO_WRITE_STR(_R1, _R2, _R3, _STR_PTR)         \
  csrr _R1, marchid;                                          \
  li   _R2, ADR_MARCHID_CVA6;                                 \
  bne  _R1, _R2, 88f;                                         \
  li   _R2, ADR_TB_PRINT;                                     \
87:                                                           \
  lbu  _R1, 0(_STR_PTR);                                      \
  sw   _R1, 0(_R2);                                           \
  addi _STR_PTR, _STR_PTR, 1;                                 \
  bnez _R1, 87b;                                              \
88:

// End of test. On the SoC _CHAR goes to the console (EOT 0x04 pass, NAK 0x15 fail), which ends
// the run; on Spike _CODE goes to tohost (1 pass, 3 fail), which ends it with that status.
#define ADR_HALT(_CHAR, _CODE)                                \
  csrr t0, marchid;                                           \
  li   t1, ADR_MARCHID_CVA6;                                  \
  bne  t0, t1, 85f;                                           \
  li   t2, ADR_UART0;                                         \
84:                                                           \
  lw   t4, 0x14(t2);            /* LSR */                     \
  andi t4, t4, 0x20;            /* transmit holding empty */  \
  beqz t4, 84b;                                               \
  li   t4, _CHAR;                                             \
  sw   t4, 0x00(t2);            /* THR */                     \
85:                                                           \
  la   t0, tohost;                                            \
  li   t1, _CODE;                                             \
86:                                                           \
  sd   t1, 0(t0);                                             \
  j    86b;

#define RVMODEL_HALT_PASS ADR_HALT(0x04, 1)
#define RVMODEL_HALT_FAIL ADR_HALT(0x15, 3)

// CLINT (same layout on Spike): machine timer and software interrupt.
#define RVMODEL_MTIME_ADDRESS    0x0200BFF8
#define RVMODEL_MTIMECMP_ADDRESS 0x02004000
#define RVMODEL_MSIP_ADDRESS     0x02000000
#define RVMODEL_INTERRUPT_LATENCY 4096
#define RVMODEL_TIMER_INT_SOON_DELAY 1000
#define RVMODEL_SET_MSW_INT(_R1, _R2)                         \
  li _R1, 1; li _R2, RVMODEL_MSIP_ADDRESS; sw _R1, 0(_R2);
#define RVMODEL_CLR_MSW_INT(_R1, _R2)                         \
  li _R2, RVMODEL_MSIP_ADDRESS; sw zero, 0(_R2);

// An address with nothing behind it on either platform (the SoC's error target answers it).
#define RVMODEL_ACCESS_FAULT_ADDRESS 0x40000000

#endif
