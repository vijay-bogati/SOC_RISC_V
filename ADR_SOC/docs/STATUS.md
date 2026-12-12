# ADR SoC verification status

Release of 2026-12-12. Every result below is from **Verilator 5.020**, on the RTL, with the
Ethernet block at 25G. The raw summaries are in `results/summary_verilator.txt` (the regression) and
`results/summary_verilator_extra.txt` (the tests run on request), with each test's `sim.log` in
`results/verilator/<test>/`.

## Regression (`make regress`)

| Test | Result | Cycles |
|---|---|---|
| `smoke` | PASS | 218,473 |
| `irq` | PASS | 429,224 |
| `debug` | PASS | 202,228 |
| `periph` | PASS | 492,631 |
| `serial` | PASS | 280,697 |
| `timers` | PASS | 563,967 |
| `aes` | PASS | 245,326 |
| `sys` | PASS | 382,230 |
| `eth` | PASS | 285,782 |
| `usb` | PASS | 177,108 |
| `ddr` | PASS | 377,654 |

All 11 pass: 230 checks, 210 by the C programs and 20 by the testbench's JTAG debugger in `debug`.
The C programs use one common library for both benches (`tb/common/c_lib/`); an exception that a
test does not announce counts as a failed check.
Every test also passes the log check (`scripts/check_sim_log.py`): the simulator is built with
assertions enabled (`--assert`; 453 assertion instances in this build), and a test fails if
its log has any error, fatal or warning message not listed with a reason in `scripts/sim_log_waivers.txt`.

## Tests run on request (`make sim TEST=<name>`)

| Test | Covers | Result | Cycles |
|---|---|---|---|
| `dma` | DMA copies, cache coherency methods | PASS | 547,616 |
| `misc` | Pin mux, ADC, OTP, always-on timer, clock gating | PASS | 578,282 |
| `uart_i2c` | UART0/UART1 and I2C registers, I2C transfer and interrupt | PASS | 667,092 |
| `i2c` | The I2C part of uart_i2c alone | PASS | 411,604 |
| `amo` | Atomics to targets that reject them (NEG-06..NEG-10) | PASS | 1,443,510 |

## Provided, not validated in this release

| Item | State |
|---|---|
| Questa, VCS and Xcelium flows (`SIM=questa`, `SIM=vcs`, `SIM=xcelium`) | Set up in the Makefile; every test should give the cycle counts above |
| UVM environment (`tb/uvm/`, `TB=uvm`) | Agents, bus monitors, scoreboards, cover groups and assertions written; needs a simulator with UVM 1.2 |
| `sba` (debug system bus access sizes and errors) | UVM bench only |
| Code coverage (`make coverage`) | Flow exists; nothing collected |
| Gate-level regression (`NETLIST=1`) | Netlist builds with `make syn`; the gate-level regression is the next step |

## Next steps

1. Gate-level regression on Verilator, comparing every cycle count with RTL.
2. Validate the baseline bench and the UVM environment on a commercial simulator.
3. Collect code and functional coverage, and close the gaps in `ADR_COVERAGE_PLAN.pdf`.
4. The planned tests in `ADR_TEST_PLAN.pdf` section 6.

The detailed plan is `docs/pdf/ADR_VERIFICATION_PLAN.pdf`; every known gap is in `LIMITATIONS.md`.
