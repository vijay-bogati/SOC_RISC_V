/***************************************************************
 Project name                  : ADR SoC
 File Name                     : rvtest_config.h
 Module/class Name             : -
 Author                        : Vijay Bogati
 Description                   : What the ADR SoC CPU implements, for the RISC-V architecture tests
***************************************************************/
// The architecture-test environment (tests/env of riscv-arch-test) reads these macros to set up
// boot, privilege modes, PMP and trap handling. Its framework generates this file from a
// configuration database; scripts/arch_test.py does not use that framework, so the values are
// written here by hand from the CPU configuration (cv64a6_imafdc_sv39_config_pkg.sv: RV64IMAFDC,
// B with Zbc, Zcb, Zicond, Zkn, Zicntr, Zihpm, S and U modes, Sv39, 8 PMP entries).
// A macro left undefined means "not implemented".
#ifndef ADR_RVTEST_CONFIG_H
#define ADR_RVTEST_CONFIG_H

#define UDB_MXLEN 64
#define UDB_MXLEN_64

// Unprivileged extensions
#define I_SUPPORTED
#define M_SUPPORTED
#define A_SUPPORTED
#define F_SUPPORTED
#define D_SUPPORTED
#define ZCA_SUPPORTED
#define ZCD_SUPPORTED
#define ZCB_SUPPORTED
#define ZICSR_SUPPORTED
#define ZIFENCEI_SUPPORTED
#define ZICNTR_SUPPORTED
#define ZIHPM_SUPPORTED

// Privileged architecture: machine, supervisor and user modes, version 1.12
#define S_SUPPORTED
#define U_SUPPORTED
#define S1P12P0_SUPPORTED
#define SM1P12P0_SUPPORTED
#define SV39_SUPPORTED
#define UDB_SATP_MODE_BARE

// PMP: 8 entries, 8-byte granularity (G = 3 in the specification's numbering is 2^(G+2) bytes)
#define UDB_NUM_PMP_ENTRIES 8
#define UDB_NUM_USABLE_PMP_ENTRIES 8
#define UDB_PMP_GRANULARITY 3
#define UDB_PMP_NAPOT_SUPPORTED
#define UDB_PMP_TOR_SUPPORTED

// Trap vectors: direct and vectored, 256-byte base alignment when vectored
#define UDB_MTVEC_MODES_0
#define UDB_MTVEC_MODES_1
#define UDB_MTVEC_BASE_ALIGNMENT_DIRECT 4
#define UDB_MTVEC_BASE_ALIGNMENT_VECTORED 256
#define UDB_STVEC_MODES_0
#define UDB_STVEC_MODES_1
#define UDB_STVEC_BASE_ALIGNMENT_VECTORED 256

// mtval / stval hold the instruction bits on an illegal instruction
#define UDB_REPORT_ENCODING_IN_MTVAL_ON_ILLEGAL_INSTRUCTION
#define UDB_REPORT_ENCODING_IN_STVAL_ON_ILLEGAL_INSTRUCTION

// Interrupts from the CLINT (timer, software); counters
#define UDB_MTI_INTR_IMPL
#define UDB_MSI_INTR_IMPL
#define UDB_MCOUNTINHIBIT_IMPLEMENTED
// The time CSR is not implemented (reads trap); the environment emulates it from mtime.

#endif
