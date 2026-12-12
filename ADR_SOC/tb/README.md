# tb/ - SoC testbenches

| Folder | Bench | Runs on |
|---|---|---|
| [`verilator/`](verilator/) | The SoC bench: the chip, the board around it and device models; C test programs run on the CPU and report through UART0 | Verilator (proven); flows provided for Questa, VCS and Xcelium |
| [`uvm/`](uvm/) | UVM SoC environment: one agent per pin group, AXI/APB protocol monitors, scoreboards, functional coverage, assertions, and a C-UVM handshake | a simulator with UVM 1.2 (Questa, VCS, Xcelium); not validated in this release |
| [`common/`](common/) | Definitions shared by both benches (`adr_tb_pkg.sv`), and the common C test library `c_lib/`: one register API for every block (`reg_write`/`reg_read` 8/16/32/64-bit, checks and polls, `adr_reg.h`), the SoC address map (`adr_soc_map.h`), reporting, interrupts, the bench print `tb_print` (C text straight into the simulation log) and the C-UVM handshake (`adr_lib.h/.c`) | both |

How to run them: [`sim/README.md`](../sim/README.md). The verification, test, coverage and assertion
plans are in `docs/pdf/` (`ADR_VERIFICATION_PLAN.pdf`, `ADR_TEST_PLAN.pdf`, `ADR_COVERAGE_PLAN.pdf`,
`ADR_ASSERTIONS_PLAN.pdf`).
