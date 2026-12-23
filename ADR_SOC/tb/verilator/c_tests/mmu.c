/***************************************************************
 Project name                  : ADR SoC
 File Name                     : mmu.c
 Module/class Name             : main (test 'mmu')
 Author                        : Vijay Bogati
 Description                   : Supervisor mode and Sv39 test: page tables, page faults, SUM, sfence.vma, MPRV and user mode
***************************************************************/
// ADR SoC - supervisor mode and Sv39 virtual memory (review G11, first step). The program builds
// page tables in SRAM:
//   identity 1 GiB pages: 0x0000_0000 (boot ROM and peripherals, read/write), 0x8000_0000 (SRAM
//     and DDR, read/write/execute) and their uncached alias 0x1_8000_0000;
//   an alias of the SRAM page at 0xC000_0000 for user mode (U, read/write/execute);
//   4 KiB pages at 0x4000_0000 through two more table levels: page 0 read/write, page 1 read only,
//     page 2 invalid, page 3 a user page.
// A physical memory protection entry opens all memory to S and U mode (with entries implemented
// and none matching, S and U mode accesses fail). The program then:
//   S mode (mret into a C function): translation is on, a 4 KiB page reaches its physical page,
//     a store to the read-only page, a load from the invalid page and a load from the user page
//     without SUM fault with the right cause and address; with SUM the user page reads;
//     sfence.vma makes a changed page table entry visible.
//   M mode with MPRV: loads are translated as in S mode.
//   U mode (a few instructions in the user alias): the user page reads and writes, a supervisor
//     page faults, ecall returns to M mode.
// While in S or U mode a small trap handler of this test (not the library's) records each trap and
// skips the faulting instruction; ecall from S or U mode returns to M mode. The instructions
// that fault on purpose are 4 bytes long (.option norvc), so the handler skips 4 bytes.
// Register access only through the common API (adr_reg.h) on addresses from adr_soc_map.h.
#include "adr_lib.h"

#define PT_ROOT (TEST_AREA_B + 0x10000)   // 4 KiB aligned page tables
#define PT_L1   (PT_ROOT + 0x1000)
#define PT_L0   (PT_ROOT + 0x2000)
#define PAGE_RW (TEST_AREA_A + 0x2000)    // physical pages behind the 4 KiB virtual pages
#define PAGE_RO (TEST_AREA_A + 0x3000)
#define PAGE_U  (TEST_AREA_A + 0x4000)
#define PAGE_C  (TEST_AREA_A + 0x5000)    // the new target of virtual page 0 after sfence.vma

#define VA_BASE 0x40000000UL              // virtual 4 KiB pages
#define VA_RW   (VA_BASE + 0x0000)
#define VA_RO   (VA_BASE + 0x1000)
#define VA_BAD  (VA_BASE + 0x2000)
#define VA_U    (VA_BASE + 0x3000)
#define U_ALIAS 0x40000000UL              // user alias of SRAM = physical + U_ALIAS

#define PTE_V (1UL << 0)
#define PTE_R (1UL << 1)
#define PTE_W (1UL << 2)
#define PTE_X (1UL << 3)
#define PTE_U (1UL << 4)
#define PTE_A (1UL << 6)
#define PTE_D (1UL << 7)
#define PTE(pa, flags) ((((uint64_t)(pa) >> 12) << 10) | (flags))
#define LEAF (PTE_V | PTE_A | PTE_D)

#define SATP_SV39 (8UL << 60)
#define MSTATUS_MPRV (1UL << 17)
#define MSTATUS_SUM  (1UL << 18)
#define MSTATUS_MPP  (3UL << 11)
#define CAUSE_LOAD_PAGE_FAULT  13
#define CAUSE_STORE_PAGE_FAULT 15
#define CAUSE_ECALL_U 8

#define PAT_RW 0x1111222233334444UL
#define PAT_RO 0x5555666677778888UL
#define PAT_U  0x9999AAAABBBBCCCCUL
#define PAT_C  0xDDDDEEEEFFFF0000UL
#define PAT_S  0x0F0E0D0C0B0A0908UL       // stored by S mode through VA_RW

// Trap record of the local handler: saved t1, last mcause, last mtval, number of traps.
volatile uint64_t mmu_trap_area[4];
uint64_t mmu_saved_sp, mmu_saved_mtvec;
void run_lower(uint64_t entry, uint64_t mode, uint64_t arg0, uint64_t arg1);
void user_snippet(void);

// run_lower(entry, mode, arg0, arg1): enter S mode (1) or U mode (0) at entry with a0/a1 = args,
// using mmu_trap as the trap handler; returns in M mode once the code there does ecall (or, for
// a C function in S mode, returns: its return address is an ecall).
__asm__(
    "  .text\n"
    "  .globl run_lower\n"
    "run_lower:\n"
    "  addi sp, sp, -112\n"
    "  sd ra, 0(sp)\n  sd s0, 8(sp)\n  sd s1, 16(sp)\n  sd s2, 24(sp)\n  sd s3, 32(sp)\n"
    "  sd s4, 40(sp)\n  sd s5, 48(sp)\n  sd s6, 56(sp)\n  sd s7, 64(sp)\n  sd s8, 72(sp)\n"
    "  sd s9, 80(sp)\n  sd s10, 88(sp)\n  sd s11, 96(sp)\n"
    "  la t0, mmu_saved_sp\n  sd sp, 0(t0)\n"
    "  csrr t0, mtvec\n  la t1, mmu_saved_mtvec\n  sd t0, 0(t1)\n"
    "  la t0, mmu_trap\n  csrw mtvec, t0\n"
    "  li t0, 0x1800\n  csrc mstatus, t0\n"
    "  slli t0, a1, 11\n  csrs mstatus, t0\n"
    "  csrw mepc, a0\n"
    "  la ra, lower_exit\n"
    "  mv a0, a2\n  mv a1, a3\n"
    "  mret\n"
    "lower_exit:\n"
    "  ecall\n"
    "  .align 4\n"
    "mmu_trap:\n"
    "  csrw mscratch, t0\n"
    "  la t0, mmu_trap_area\n"
    "  sd t1, 0(t0)\n"
    "  csrr t1, mcause\n  sd t1, 8(t0)\n"
    "  csrr t1, mtval\n  sd t1, 16(t0)\n"
    "  ld t1, 24(t0)\n  addi t1, t1, 1\n  sd t1, 24(t0)\n"
    "  csrr t1, mcause\n"
    "  addi t1, t1, -8\n  beqz t1, 1f\n"   // ecall from U mode
    "  addi t1, t1, -1\n  beqz t1, 1f\n"   // ecall from S mode
    "  csrr t1, mepc\n  addi t1, t1, 4\n  csrw mepc, t1\n"
    "  ld t1, 0(t0)\n  csrr t0, mscratch\n"
    "  mret\n"
    "1:\n"
    "  la t0, mmu_saved_mtvec\n  ld t0, 0(t0)\n  csrw mtvec, t0\n"
    "  la t0, mmu_saved_sp\n  ld sp, 0(t0)\n"
    "  ld ra, 0(sp)\n  ld s0, 8(sp)\n  ld s1, 16(sp)\n  ld s2, 24(sp)\n  ld s3, 32(sp)\n"
    "  ld s4, 40(sp)\n  ld s5, 48(sp)\n  ld s6, 56(sp)\n  ld s7, 64(sp)\n  ld s8, 72(sp)\n"
    "  ld s9, 80(sp)\n  ld s10, 88(sp)\n  ld s11, 96(sp)\n"
    "  addi sp, sp, 112\n"
    "  ret\n"
    // U mode, entered at its user alias: a0 = user page, a1 = a supervisor page.
    "  .align 2\n"
    "  .globl user_snippet\n"
    "user_snippet:\n"
    "  .option push\n  .option norvc\n"
    "  ld t1, 0(a0)\n"
    "  sd t1, 8(a0)\n"
    "  ld t2, 0(a1)\n"
    "  ecall\n"
    "  .option pop\n");

static inline uint64_t load_4b(uint64_t va) {
  uint64_t v = 0xBADBADBADBADBADBUL;
  __asm__ volatile(".option push\n.option norvc\nld %0, 0(%1)\n.option pop" : "+r"(v) : "r"(va) : "memory");
  return v;
}

static inline void store_4b(uint64_t va, uint64_t v) {
  __asm__ volatile(".option push\n.option norvc\nsd %1, 0(%0)\n.option pop" : : "r"(va), "r"(v) : "memory");
}

static uint64_t traps(void) { return mmu_trap_area[3]; }
static int trapped(uint64_t before, uint64_t cause, uint64_t tval) {
  return traps() == before + 1 && mmu_trap_area[1] == cause && mmu_trap_area[2] == tval;
}

static void build_tables(void) {
  for (uint32_t i = 0; i < 512; i++) {
    reg_write64(PT_ROOT + 8 * i, 0);
    reg_write64(PT_L1 + 8 * i, 0);
    reg_write64(PT_L0 + 8 * i, 0);
  }
  reg_write64(PT_ROOT + 8 * 0, PTE(0x00000000UL, LEAF | PTE_R | PTE_W));
  reg_write64(PT_ROOT + 8 * 1, PTE(PT_L1, PTE_V));
  reg_write64(PT_ROOT + 8 * 2, PTE(0x80000000UL, LEAF | PTE_R | PTE_W | PTE_X));
  reg_write64(PT_ROOT + 8 * 3, PTE(0x80000000UL, LEAF | PTE_R | PTE_W | PTE_X | PTE_U));
  reg_write64(PT_ROOT + 8 * 6, PTE(0x180000000UL, LEAF | PTE_R | PTE_W));
  reg_write64(PT_L1 + 8 * 0, PTE(PT_L0, PTE_V));
  reg_write64(PT_L0 + 8 * 0, PTE(PAGE_RW, LEAF | PTE_R | PTE_W));
  reg_write64(PT_L0 + 8 * 1, PTE(PAGE_RO, LEAF | PTE_R));
  reg_write64(PT_L0 + 8 * 2, 0);
  reg_write64(PT_L0 + 8 * 3, PTE(PAGE_U, LEAF | PTE_R | PTE_W | PTE_U));
  FENCE();
}

// ---- S mode ----
static void s_main(void) {
  check("S mode: satp has Sv39 and the root table", READ_CSR(satp) == (SATP_SV39 | (PT_ROOT >> 12)));
  check("S mode: a 4 KiB page reads its physical page", load_4b(VA_RW) == PAT_RW);
  store_4b(VA_RW + 8, PAT_S);
  check("S mode: a 4 KiB page takes a store", load_4b(VA_RW + 8) == PAT_S);

  uint64_t n = traps();
  store_4b(VA_RO, 0);
  check("S mode: a store to a read-only page is a store page fault", trapped(n, CAUSE_STORE_PAGE_FAULT, VA_RO));
  check("S mode: the read-only page still reads", load_4b(VA_RO) == PAT_RO);

  n = traps();
  uint64_t v = load_4b(VA_BAD);
  check("S mode: a load from an invalid page is a load page fault",
        trapped(n, CAUSE_LOAD_PAGE_FAULT, VA_BAD) && v == 0xBADBADBADBADBADBUL);

  n = traps();
  v = load_4b(VA_U);
  check("S mode: a user page faults without SUM", trapped(n, CAUSE_LOAD_PAGE_FAULT, VA_U));
  SET_CSR(sstatus, MSTATUS_SUM);
  n = traps();
  v = load_4b(VA_U);
  CLEAR_CSR(sstatus, MSTATUS_SUM);
  check("S mode: with SUM the user page reads", traps() == n && v == PAT_U);

  // Point virtual page 0 at another physical page; sfence.vma makes it visible.
  reg_write64(PT_L0 + 8 * 0, PTE(PAGE_C, LEAF | PTE_R | PTE_W));
  __asm__ volatile("sfence.vma" ::: "memory");
  check("S mode: after sfence.vma a changed entry is used", load_4b(VA_RW) == PAT_C);
  reg_write64(PT_L0 + 8 * 0, PTE(PAGE_RW, LEAF | PTE_R | PTE_W));
  __asm__ volatile("sfence.vma" ::: "memory");
}

int main(void) {
  adr_test_begin("ADR SoC supervisor mode and Sv39 test");
  reg_write64(PAGE_RW, PAT_RW);
  reg_write64(PAGE_RW + 8, 0);
  reg_write64(PAGE_RO, PAT_RO);
  reg_write64(PAGE_U, PAT_U);
  reg_write64(PAGE_U + 8, 0);
  reg_write64(PAGE_C, PAT_C);
  build_tables();

  // All memory open to S and U mode: one NAPOT entry over everything, R/W/X.
  __asm__ volatile("li t0, -1\n csrw pmpaddr0, t0\n li t0, 0x1F\n csrw pmpcfg0, t0" ::: "t0");
  __asm__ volatile("csrw satp, %0\n sfence.vma" : : "r"(SATP_SV39 | (PT_ROOT >> 12)) : "memory");
  check("M mode: satp accepts Sv39", READ_CSR(satp) == (SATP_SV39 | (PT_ROOT >> 12)));

  uint64_t before = traps();
  run_lower((uint64_t)s_main, 1, 0, 0);
  check("S mode: ecall returns to M mode", traps() > before && mmu_trap_area[1] == 9);
  check("M mode: the S mode store reached the physical page", reg_read64(PAGE_RW + 8) == PAT_S);
  check("M mode: the read-only page is unchanged", reg_read64(PAGE_RO) == PAT_RO);

  // MPRV: M mode loads translated as in S mode.
  SET_CSR(mstatus, MSTATUS_MPRV);
  CLEAR_CSR(mstatus, MSTATUS_MPP);
  SET_CSR(mstatus, 1UL << 11);
  uint64_t v = load_4b(VA_RW);
  CLEAR_CSR(mstatus, MSTATUS_MPRV);
  check("M mode with MPRV: loads are translated as in S mode", v == PAT_RW);

  // U mode: the snippet runs at its user alias.
  before = traps();
  run_lower((uint64_t)user_snippet + U_ALIAS, 0, VA_U, VA_RW);
  check("U mode: a user page reads and writes", reg_read64(PAGE_U + 8) == PAT_U);
  check("U mode: a supervisor page is a load page fault, ecall returns to M mode",
        traps() == before + 2 && mmu_trap_area[1] == CAUSE_ECALL_U);

  __asm__ volatile("csrw satp, zero\n sfence.vma" ::: "memory");
  check("M mode: translation off again", READ_CSR(satp) == 0);
  return adr_test_end();
}
