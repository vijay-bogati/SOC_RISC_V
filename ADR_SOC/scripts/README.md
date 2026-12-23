# scripts/

| Script | Purpose |
|---|---|
| `bin2hex64.py` | Converts a raw binary to 64-bit hex words for `$readmemh` (used by the Makefile for every test image) |
| `gen_ddr.py` | Regenerates the LiteDRAM DDR4 core in `rtl/third_party_ip/ddr/` |
| `docs_to_pdf.py` | Builds `docs/pdf/*.pdf` from the Markdown documents |
| `ip_docs_to_pdf.py` | Builds the per-block datasheets in `docs/pdf/ip/` |
| `ip_ports.py` | Prints the parameter and port tables of a module as Markdown, for the datasheets |
| `block_svg.py`, `wave_svg.py` | Draw the block and timing diagrams in `docs/images/` from small JSON descriptions |
| `uvm_regress.sh` | UVM regression on Questa, one test at a time, then one loopback and one waveform sanity run |
| `check_sim_log.py` | Fails a simulation log with an unwaived simulator error, fatal or warning (`sim_log_waivers.txt`) |
| `arch_test.py` | RISC-V architecture tests (riscv-arch-test, outside the project) on the SoC, checked against Spike; files in `tb/common/arch_test/` |
| `nightly.sh` | Verilator and UVM regressions, architecture tests and `make conn` in one go; reruns failures with waveforms, keeps `results/history.csv` (no scheduler set up) |

The PDF builders need `weasyprint` and `markdown-it-py` (see the header of `docs_to_pdf.py`).
