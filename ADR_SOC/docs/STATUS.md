# ADR SoC verification status

Release of 2026-12-30 (documents and reports; the RTL and tests are those of 2026-12-23). Every test result on this page is from **Verilator 5.020**, on the RTL, with the Ethernet
block at 25G (runs of 2026-12-22). The raw summaries are in `results/summary_verilator.txt` (the
regression) and `results/summary_verilator_extra.txt` (the tests run on request), with each test's
`sim.log` in `results/verilator/<test>/`.

All 22 tests pass, with 522 checks. Every test also passes the log check (`scripts/check_sim_log.py`):
the simulator is built with assertions enabled (`--assert`), and a test fails if its log has any error,
fatal or warning message not listed with a reason in `scripts/sim_log_waivers.txt`.

## Regression (`make regress`)

| Test | Result | Checks | Cycles |
|---|---|---|---|
| `smoke` | PASS | 18 | 200,851 |
| `irq` | PASS | 31 | 390,578 |
| `debug` | PASS | 30 | 188,718 |
| `periph` | PASS | 31 | 451,489 |
| `serial` | PASS | 19 | 256,675 |
| `timers` | PASS | 18 | 537,961 |
| `aes` | PASS | 17 | 223,192 |
| `sys` | PASS | 23 | 348,380 |
| `eth` | PASS | 23 | 392,128 |
| `usb` | PASS | 12 | 160,958 |
| `ddr` | PASS | 18 | 356,192 |

240 checks in these 11 tests. The cycle counts are lower than in the release of 2026-12-12 mainly because the
UART now sends one stop bit, as set (bug B29). `eth` takes longer because it has new checks.

## Tests run on request (`make sim TEST=<name>`)

| Test | Covers | Result | Checks | Cycles |
|---|---|---|---|---|
| `dma` | DMA copies, cache coherency methods | PASS | 26 | 510,506 |
| `misc` | Pin mux, ADC, OTP, always-on timer | PASS | 35 | 526,958 |
| `clk_gate` | Clock gating of all nine gated blocks | PASS | 41 | 833,084 |
| `uart_i2c` | UART0, UART1 and I2C registers, I2C transfer and interrupt | PASS | 37 | 603,710 |
| `i2c` | The I2C part of `uart_i2c` alone | PASS | 23 | 375,230 |
| `amo` | Atomics to targets that reject them | PASS | 57 | 1,312,864 |
| `lrsc` | Load-reserved and store-conditional rules on SRAM and DDR4 | PASS | 20 | 259,002 |
| `mmu` | Supervisor and user mode, Sv39 paging, page faults | PASS | 17 | 305,239 |
| `reset_traffic` | Software and watchdog reset during DMA and Ethernet traffic | PASS | 16 | 631,253 |
| `boot_qspi` | Boot from QSPI flash | PASS | 4 | 951,629 |
| `boot_debug` | Boot from a debugger | PASS | 6 | 76,366 |

## RISC-V architecture tests (`make arch_test`)

The expected values come from Spike, the RISC-V reference simulator; the tests then run on the SoC.

| Result | Tests | Reason |
|---|---|---|
| Pass | 382 | |
| Fail | 14 | Floating-point divide and square root only: the third-party unit is not exact to IEEE 754 (`LIMITATIONS.md` item 118) |
| Skipped | 19 | They need scalar crypto instructions this CPU version does not have (item 119) |

## Changes since 2026-12-12

- 21 design bugs fixed (B13 to B33): UART, Ethernet receiver, floating-point flags, I2C, pin mux, debug
  reset and store-conditional. `docs/pdf/ADR_BUG_LIST.pdf` lists every bug, its fix and its test.
- Boot from QSPI flash or from a debugger, chosen by the boot pins.
- New tests, architecture tests, and formal proofs of the SoC's connections (`make conn`, 190 rows proven).
- Scripts for mapping to the open-source sky130 cell library and for static timing.

## Open, or not validated in this release

| Item | State |
|---|---|
| Code, functional and assertion coverage | Not closed; figures in `docs/reports/ADR_COVERAGE_REPORT.pdf` |
| Timing on sky130 | 50 MHz is not met. With clock trees, hold repair and estimated wires, the minimum clock period is 32.8 ns at the typical corner, 63.2 ns slow, 20.2 ns fast; hold is met at all three. See `docs/reports/ADR_TIMING_REPORT.pdf` |
| Timed gate-level simulation (SDF) | In progress on the netlist with clock trees. See `docs/reports/ADR_GATE_LEVEL_REPORT.pdf` |
| UVM environment (`tb/uvm/`, `TB=uvm`) | 36 tests, with agents, bus monitors, scoreboards, cover groups and assertions; needs a simulator with UVM 1.2 |
| Questa, VCS and Xcelium flows (`SIM=questa`, `SIM=vcs`, `SIM=xcelium`) | Set up in the Makefile; every test should give the cycle counts above |

## Next steps

1. Close code, functional and assertion coverage.
2. Timing closure at 50 MHz on sky130.
3. Timed gate-level simulation at all corners.

The detailed plan is `docs/pdf/ADR_VERIFICATION_PLAN.pdf`; every known gap is in `LIMITATIONS.md`.

---

© 2026 Vijay Bogati. All rights reserved. Third-party parts keep their own licences and copyright.
