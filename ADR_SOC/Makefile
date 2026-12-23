#***************************************************************
# Project name                  : ADR SoC
# File Name                     : Makefile
# Module/class Name             : Makefile
# Author                        : Vijay Bogati
# Description                   : Build, simulation (RTL or netlist; Verilator, Questa, VCS or Xcelium), regression and synthesis flow
#***************************************************************

# ADR SoC - build and simulate. SIM selects the simulator: verilator (default), questa, vcs or xcelium.
#   make regress      run every test in TESTS, PARALLEL at once (default 1), and write a summary
#   make regress_all  run every test on both simulators, sharing PARALLEL slots, and compare them
#   make sim          build what is missing and run one test (TEST=name)
#   make sw           build software images only
#   make verilate     build the Verilator simulator only
#   make questa_build compile the design for Questa once; every test shares this build
#   make vcs_build    the same for VCS (SIM=vcs), make xcelium_build for Xcelium (SIM=xcelium)
#   make coverage     run every test on Questa with code coverage and report it in results/coverage/
#   make xprop        run the tests on Questa with X-propagation checks (trap mode) in results/xprop/
#   make conn         prove the SoC connectivity table formally (SymbiYosys), reports in results/formal/
#   make arch_test    RISC-V architecture tests, expected values from Spike, on the Verilator bench
#   make clean        remove build outputs
# Each simulator has one shared build, and each test has its own folder: results/<sim>/<test>/.
# Waveforms (Questa .wlf, VCS .vpd, Xcelium .shm) are on for make sim and off for make regress.
# WAVES=0 or 1 overrides make sim.
# NETLIST=1 runs any of these on the synthesized gate netlist (syn/out/adr_soc_top_syn.v, from make syn)
# instead of the RTL, on either simulator, with its own build and results/<sim>_netlist/<test>/ folders.
# TB=uvm (Questa, VCS or Xcelium: a simulator with UVM 1.2) runs the tests on the UVM bench (tb/uvm/)
# instead of the Verilator bench (tb/verilator/), with its own build and results/<sim>_uvm/<test>/
# folders. UVM_TEST= picks the UVM test.
# Testbench layout: tb/common/ is shared by both benches; each bench has its own C tests
# (tb/verilator/c_tests/, tb/uvm/c_tests/), built into their own image folders.
# Loopbacks (review H6): LOOPBACK= a list of uart1 gpio pwm eth, or none. It becomes the bench's
# +loopback_<name> arguments and the program's ADR_LOOPBACKS, so one cannot differ from the other.
# Defaults: the Verilator bench all four (as it always had); the UVM bench none, the VIP then
# playing each device. A test named <test>_lb is <test> with its own loopbacks (LOOPBACKS_<test>),
# a separate test with its own image and results folder. Never +loopback_all.

ROOT      := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
BUILD_DIR ?= $(HOME)/.cache/adr_soc_build
TEST      ?= smoke
# Load limits for this VM (10 GB of memory). Building uses the memory, not the CPU: the Verilator
# step alone peaks at 6.7 GB (measured 2026-11-07), so only one build may run at a time, and
# JOBS=nproc (10) C++ compiles got the desktop killed by systemd-oomd. A test run is small (45 MB
# for smoke on Verilator). Every build and run is started in its own memory-capped scope at low
# priority, so if one grows too large only that job is killed. LIMIT= turns this off.
JOBS      ?= 2
# Verilator 5.020 is the tested version; the OS package moved to 5.032, which stops with an internal
# error on axi_dw_downsizer.sv. Use a 5.020 build in ~/tools when it is there, else the one on PATH.
VERILATOR ?= $(firstword $(wildcard $(HOME)/tools/verilator-5.020/bin/verilator) verilator)
PARALLEL  ?= 1
MEM_MAX   ?= 8G
LIMIT     ?= systemd-run --user --scope --quiet -p MemoryMax=$(MEM_MAX) nice -n 10
SIM       ?= verilator
WAVES     ?= 1
REGRESS_WAVES ?= 0
COVER     ?= 0
RESULTS_DIR ?= $(ROOT)/results
NETLIST   ?= 0
VIEW_0    :=
VIEW_1    := _netlist
TB        ?= sv
TBVIEW_sv :=
TBVIEW_uvm := _uvm
# Ethernet line rate: 25 (default, the spec rate: 390.625 MHz SerDes clock) or 10 (156.25 MHz).
# ETH_RATE=10 defines ADR_ETH_10G for the RTL and both benches, and builds and runs in its own
# folders (suffix _eth10g), so the two rates never share a build. The netlist is synthesized at 25G.
ETH_RATE  ?= 25
ifeq ($(ETH_RATE),10)
  ETHVIEW            := _eth10g
  ETH_DEFS_verilator := -DADR_ETH_10G
  ETH_DEFS_questa    := +define+ADR_ETH_10G
  ETH_DEFS_vcs       := +define+ADR_ETH_10G
  ETH_DEFS_xcelium   := +define+ADR_ETH_10G
  ifeq ($(NETLIST),1)
    $(error ETH_RATE=10 with NETLIST=1: the netlist is synthesized at 25G)
  endif
else ifneq ($(ETH_RATE),25)
  $(error ETH_RATE must be 25 or 10)
endif
VIEW      := $(VIEW_$(NETLIST))$(TBVIEW_$(TB))$(ETHVIEW)
ifeq ($(TB),uvm)
  ifeq ($(filter questa vcs xcelium,$(SIM)),)
    $(error TB=uvm needs SIM=questa, vcs or xcelium: Verilator 5.020 cannot run UVM)
  endif
  ifeq ($(NETLIST),1)
    $(error TB=uvm with NETLIST=1 is not set up yet)
  endif
endif
RUN_DIR     := $(RESULTS_DIR)/$(SIM)$(VIEW)
# C tests and their images, per bench. The Verilator bench's are also used for NETLIST=1.
C_DIR_sv    := tb/verilator/c_tests
C_DIR_uvm   := tb/uvm/c_tests
C_DIR       := $(C_DIR_$(TB))
# Common C test library for both benches: the one register API, the SoC map, reporting, traps.
C_LIB       := tb/common/c_lib
C_LIB_FILES := $(C_LIB)/adr_lib.c $(C_LIB)/adr_lib.h $(C_LIB)/adr_reg.h $(C_LIB)/adr_soc_map.h
# The UVM bench's C tests use the C-UVM handshake (-DADR_TB_SYNC). TB_SYNC=0 builds them without
# it, into their own folder: the images then equal the Verilator bench's, for an exact cycle check.
TB_SYNC     ?= 1
SYNC_DEFS_uvm_1 := -DADR_TB_SYNC -DADR_QUIET
SYNCVIEW_uvm_0  := _nosync
SW_DIR      := $(BUILD_DIR)/sw$(TBVIEW_$(TB))$(SYNCVIEW_$(TB)_$(TB_SYNC))
QUESTA_DIR  := $(BUILD_DIR)/questa$(VIEW)
VCS_DIR     := $(BUILD_DIR)/vcs$(VIEW)
XCELIUM_DIR := $(BUILD_DIR)/xcelium$(VIEW)
VERILATOR_DIR := $(BUILD_DIR)/verilator$(VIEW)

TP := $(ROOT)/rtl/third_party_ip
TESTS ?= smoke irq debug periph serial timers aes sys eth usb ddr

# The C program of a test: <test>_lb runs <test>.c with its loopbacks.
C_TEST    := $(patsubst %_lb,%,$(TEST))

# Loopbacks each test uses, for its <test>_lb variant. Recorded loopback tests: LB_TESTS; the
# regression runs LB_SANITY as one sanity run of the loopback mode.
LOOPBACKS_periph   := uart1 gpio
LOOPBACKS_timers   := gpio pwm
LOOPBACKS_eth      := eth
LOOPBACKS_misc     := gpio
LOOPBACKS_uart_i2c := uart1
LB_TESTS  := periph_lb timers_lb eth_lb misc_lb uart_i2c_lb
LB_SANITY ?= periph_lb
LB_ALL    := uart1 gpio pwm eth
LB_DEFAULT_sv  := $(LB_ALL)
LB_DEFAULT_uvm := $(if $(filter %_lb,$(TEST)),$(LOOPBACKS_$(C_TEST)),none)
LOOPBACK  ?= $(LB_DEFAULT_$(TB))
LB_LIST   := $(filter-out none,$(LOOPBACK))
ifneq ($(filter-out $(LB_ALL) none,$(LOOPBACK)),)
  $(error LOOPBACK takes uart1 gpio pwm eth or none, not: $(filter-out $(LB_ALL) none,$(LOOPBACK)))
endif
ifneq ($(filter all,$(LOOPBACK)),)
  $(error no +loopback_all: list the loopbacks)
endif
# Bit mask for the program (LB_UART1 1, LB_GPIO 2, LB_PWM 4, LB_ETH 8 in adr_lib.h).
LB_MASK   := $(shell echo $$(( 0 $(if $(filter uart1,$(LB_LIST)),+1) $(if $(filter gpio,$(LB_LIST)),+2) \
               $(if $(filter pwm,$(LB_LIST)),+4) $(if $(filter eth,$(LB_LIST)),+8) )))
# Bench arguments. The Verilator bench has all four with no argument, so its default runs keep
# their exact command line; the UVM bench has none by default.
LB_ARGS_sv  := $(if $(filter 15,$(LB_MASK)),,$(if $(LB_LIST),$(addprefix +loopback_,$(LB_LIST)),+loopback_none))
LB_ARGS_uvm := $(addprefix +loopback_,$(LB_LIST))
LB_ARGS     := $(LB_ARGS_$(TB))
# The image depends on the loopback mask: a stamp file that changes only when the mask does
# (after SW_DIR and LB_MASK are both set).
LB_STAMP    := $(SW_DIR)/$(TEST).lbmask
$(shell mkdir -p $(SW_DIR) && (echo $(LB_MASK) | cmp -s - $(LB_STAMP) 2>/dev/null || echo $(LB_MASK) > $(LB_STAMP)))

# Extra simulator arguments for particular tests
TEST_ARGS_debug := +jtag_test
# sba_reset: a stuck debug port (B21) hangs the test; Questa runs ~275 cycles/s here, so the 20M default
# would take about 20 hours. 600k is 3x a passing sba run (198k cycles).
TEST_ARGS_sba_reset := +max_cycles=600000
TEST_ARGS_reset_drain := +max_cycles=600000
TEST_ARGS_i2c_modes := +i2c_nack_byte=9
TEST_ARGS_i2c_stretch_short := +i2c_stretch_ns=500
TEST_ARGS_i2c_stretch_long := +i2c_stretch_ns=3000
TEST_ARGS_uart_formats_56 := +max_cycles=1500000
TEST_ARGS_uart_formats_78 := +max_cycles=1500000
# Boot flows (boot_rom.S reads BOOT_PINS[1:0]). boot_qspi: the program only in QSPI flash, SRAM
# not preloaded (the model starts at zero), so the boot ROM's copy is what runs. boot_debug: the
# CPU waits in the boot ROM until the bench's debugger writes the go word (tb_top +boot_debug /
# adr_boot_debug_test).
TEST_ARGS_boot_qspi  := +boot_pins=1 +qspi_image=$(SW_DIR)/$(TEST).flash.hex
TEST_ARGS_boot_debug := +boot_pins=0 +boot_debug
NO_SRAM_boot_qspi    := 1
SRAM_ARG = $(if $(NO_SRAM_$(C_TEST)),,+sram=$(SW_DIR)/$(TEST).hex)
SW_EXTRA_boot_qspi   = $(SW_DIR)/$(TEST).flash.hex

# UVM bench: the UVM test for each C test (UVM_TEST_<test>), else the base test, which just runs the program.
UVM_TEST_debug         := adr_debug_test
UVM_TEST_sba           := adr_sba_test
UVM_TEST_concurrent    := adr_concurrent_test
UVM_TEST_reset_traffic := adr_reset_test
UVM_TEST_sba_reset     := adr_sba_reset_test
UVM_TEST_reset_drain   := adr_reset_drain_test
UVM_TEST_boot_debug    := adr_boot_debug_test
UVM_TEST ?= $(or $(UVM_TEST_$(C_TEST)),adr_soc_base_test)
QUESTA_VSIM_uvm = -L $(UVM_HOME) -sv_lib $(UVM_HOME)/linux_x86_64/uvm_dpi +UVM_TESTNAME=$(UVM_TEST) +UVM_NO_RELNOTES \
  $(if $(filter 0,$(TB_SYNC)),+no_c_sync)

export ADR_ROOT := $(ROOT)

CROSS   := riscv64-unknown-elf-
SW_FLAGS := -march=rv64gc -mabi=lp64d -mcmodel=medany -O2 -g -ffreestanding \
            -fno-builtin -fno-common -nostdlib -nostartfiles -Wall -Wextra

# --assert: the RTL's and the bench's assertions run; a failing one is caught by check_sim_log.py.
VERILATOR_FLAGS := --binary -j $(JOBS) -O2 --assert -Wno-fatal -Wno-style -Wno-lint \
  -Wno-PINCONNECTEMPTY -Wno-ASSIGNDLY -Wno-DECLFILENAME -Wno-UNUSED \
  -Wno-UNOPTFLAT -Wno-BLKANDNBLK --unroll-count 256 \
  -CFLAGS "-O1" --top-module tb_top --prefix Vtb_top $(VERILATOR_EXTRA)
VERILATOR_RTL_FLAGS := $(ETH_DEFS_verilator)

.PHONY: all syn syn_gate syn_sky130 conn arch_test xprop regress regress_all regress_summary coverage coverage_uvm sim sim_verilator sim_questa sim_vcs sim_xcelium \
  run_verilator run_questa run_vcs run_xcelium sw verilate questa_build vcs_build xcelium_build clean
all: regress

BUILD_verilator := verilate
BUILD_questa    := questa_build
BUILD_vcs       := vcs_build
BUILD_xcelium   := xcelium_build

# Everything is built first, then up to PARALLEL tests run from that one shared build. The runs
# use run_<sim>, which has no build steps, so clock skew on the shared folder can't start several
# rebuilds at once. Every test runs even after a failure, then the target fails if any test failed.
regress:
	@mkdir -p $(RUN_DIR)
	@rm -f $(RESULTS_DIR)/summary_$(SIM)$(VIEW).txt
	@for t in $(TESTS); do $(MAKE) --no-print-directory sw TEST=$$t || exit 1; done
	@$(MAKE) --no-print-directory $(BUILD_$(SIM))
	@printf '%s\n' $(TESTS) | xargs -P $(PARALLEL) -I{} sh -c \
	  '$(MAKE) --no-print-directory run_$(SIM) WAVES=$(REGRESS_WAVES) TEST={} > $(RUN_DIR)/{}.out 2>&1; echo "finished {}"'
	@$(MAKE) --no-print-directory regress_summary

# Both simulators together, sharing up to PARALLEL slots across all their runs.
regress_all:
	@mkdir -p $(RESULTS_DIR)/verilator$(VIEW) $(RESULTS_DIR)/questa$(VIEW)
	@rm -f $(RESULTS_DIR)/summary_verilator$(VIEW).txt $(RESULTS_DIR)/summary_questa$(VIEW).txt
	@for t in $(TESTS); do $(MAKE) --no-print-directory sw TEST=$$t || exit 1; done
	@$(MAKE) --no-print-directory verilate
	@$(MAKE) --no-print-directory questa_build
	@for s in verilator questa; do for t in $(TESTS); do echo $$s:$$t; done; done | xargs -P $(PARALLEL) -I{} sh -c \
	  'x={}; s=$${x%%:*}; t=$${x##*:}; $(MAKE) --no-print-directory run_$$s SIM=$$s WAVES=$(REGRESS_WAVES) TEST=$$t > $(RESULTS_DIR)/$$s$(VIEW)/$$t.out 2>&1; echo "finished {}"'
	@failed=0; \
	$(MAKE) --no-print-directory regress_summary SIM=verilator || failed=1; \
	$(MAKE) --no-print-directory regress_summary SIM=questa || failed=1; \
	if cmp -s $(RESULTS_DIR)/summary_verilator$(VIEW).txt $(RESULTS_DIR)/summary_questa$(VIEW).txt; then \
	  echo "=== simulators agree on every cycle count ==="; \
	else echo "=== simulators differ ==="; failed=1; fi; \
	exit $$failed

regress_summary:
	@summary=$(RESULTS_DIR)/summary_$(SIM)$(VIEW).txt; : > $$summary; failed=0; \
	for t in $(TESTS); do \
	  log=$(RUN_DIR)/$$t/sim.log; \
	  if [ -d $(RUN_DIR)/$$t ]; then cat $(RUN_DIR)/$$t.out > $(RUN_DIR)/$$t/run.out; fi; \
	  rm -f $(RUN_DIR)/$$t.out; \
	  if grep -qE '^(# )?\[TOP\] VERDICT: PASS' $$log; then r=PASS; else r=FAIL; failed=1; fi; \
	  n=$$(grep -cE '^(# )?  SKIP  ' $$log); if [ "$$n" != 0 ]; then r="$$r ($$n skipped)"; fi; \
	  if ! python3 scripts/check_sim_log.py $$log; then r="FAIL (log check)"; failed=1; fi; \
	  echo "$$t $$r $$(grep -oE '[0-9]+ cycles' $$log | tail -1)" >> $$summary; \
	done; \
	cat $$summary; \
	if [ $$failed = 0 ]; then echo "=== all tests passed: $(TESTS) ==="; fi; \
	exit $$failed

sim: sim_$(SIM)

sw: $(SW_DIR)/boot_rom.hex $(SW_DIR)/$(TEST).hex $(SW_EXTRA_$(C_TEST))

$(SW_DIR)/boot_rom.elf: $(C_DIR)/boot_rom.S
	@mkdir -p $(@D)
	$(CROSS)gcc $(SW_FLAGS) -Wl,-Ttext=0x10000 -o $@ $<

$(SW_DIR)/$(TEST).elf: $(C_DIR)/crt0.S $(C_LIB_FILES) $(C_DIR)/$(C_TEST).c $(C_DIR)/link.ld $(LB_STAMP)
	@mkdir -p $(@D)
	$(CROSS)gcc $(SW_FLAGS) -I$(C_LIB) $(SYNC_DEFS_$(TB)_$(TB_SYNC)) -DADR_LOOPBACKS=$(LB_MASK) -T $(C_DIR)/link.ld -o $@ $(C_DIR)/crt0.S $(C_LIB)/adr_lib.c $(C_DIR)/$(C_TEST).c

# QSPI boot image (test boot_qspi): header and program, one byte per line.
$(SW_DIR)/%.flash.hex: $(SW_DIR)/%.hex scripts/mk_flash_image.py
	python3 scripts/mk_flash_image.py $(basename $<).bin $@

$(SW_DIR)/%.hex: $(SW_DIR)/%.elf scripts/bin2hex64.py
	$(CROSS)objcopy -O binary $< $(basename $@).bin
	python3 scripts/bin2hex64.py $(basename $@).bin $@

verilate: $(VERILATOR_DIR)/Vtb_top

# Third-party files fixed in place (docs/THIRD_PARTY.md, "Bug fixes made in place"): listed so a
# change to them rebuilds the benches. Other third-party files are frozen and not tracked.
TP_PATCHED := $(addprefix rtl/third_party_ip/, cva6/core/cvfpu/src/fpnew_fma.sv \
  cva6/core/cvfpu/src/fpnew_cast_multi.sv cva6/common/local/util/instr_tracer.sv \
  ethernet/rtl/axis_baser_rx_64.v common/axi_riscv_atomics/src/axi_res_tbl.sv common/axi/src/axi_dw_downsizer.sv $(addprefix uart/rtl/, obi_uart_rx.sv obi_uart_tx.sv obi_uart_interrupts.sv \
  obi_uart_baudgen.sv obi_uart_pkg.sv obi_uart_register.sv))
SIM_SOURCES := sim/adr_soc.f sim/cva6.f sim/usb_files.sv \
  $(shell find rtl/adr_soc rtl/adr_ip tb/common tb/verilator -name '*.sv' -not -path '*/uvm/*') \
  $(wildcard rtl/third_party_ip/*/tb/*.sv rtl/third_party_ip/*/backport/*.sv) $(TP_PATCHED)

$(BUILD_DIR)/verilator$(ETHVIEW)/Vtb_top: sim/verilator.vlt $(SIM_SOURCES)
	@mkdir -p $(@D)
	$(LIMIT) $(VERILATOR) $(VERILATOR_FLAGS) $(VERILATOR_RTL_FLAGS) --Mdir $(@D) $(TP)/cva6/verilator_config.vlt sim/verilator.vlt -f sim/adr_soc.f

syn/out/adr_soc_top_syn.v:
	@echo 'No netlist yet: run make syn first (about 2 hours).'; exit 1

# Gate level: the netlist is one flat module, so it is built with the same flags and its own folder.
NETLIST_SOURCES := sim/adr_soc_netlist.f syn/out/adr_soc_top_syn.v rtl/adr_soc/mem/adr_mem_model.sv $(wildcard tb/common/*.sv tb/verilator/*.sv) \
  $(wildcard rtl/adr_ip/*/tb/*.sv rtl/third_party_ip/*/tb/*.sv)
$(BUILD_DIR)/verilator_netlist/Vtb_top: $(NETLIST_SOURCES)
	@mkdir -p $(@D)
	$(LIMIT) $(VERILATOR) $(VERILATOR_FLAGS) --Mdir $(@D) -f sim/adr_soc_netlist.f

# A run passes only if it prints the verdict line, so a crash or a hang cannot count as a pass.
sim_verilator: sw verilate run_verilator

run_verilator:
	rm -rf $(RUN_DIR)/$(TEST)
	mkdir -p $(RUN_DIR)/$(TEST)
	cd $(RUN_DIR)/$(TEST) && $(LIMIT) $(VERILATOR_DIR)/Vtb_top \
	  +rom=$(SW_DIR)/boot_rom.hex $(SRAM_ARG) $(TEST_ARGS_$(C_TEST)) $(LB_ARGS) $(SIM_ARGS) \
	  > sim.log 2>&1
	grep -q '^\[TOP\] VERDICT: PASS' $(RUN_DIR)/$(TEST)/sim.log

# One compile, shared by every test. +acc keeps all signals visible for waveforms.
questa_build: $(QUESTA_DIR)/.built

# +acc=bcglnprst, not plain +acc: without the g flag, vopt 2021.2_1 crashes on this design.
# Suppressing 7033 is safe: usbdev.sv drives different fields of one struct from two always_comb blocks.
# Suppressing 13276 is safe: those errors are in apb_to_obi generate branches that are not built.
$(BUILD_DIR)/questa$(ETHVIEW)/.built: sim/questa.f $(wildcard sim/compat_fixes/*.sv) $(SIM_SOURCES)
	@mkdir -p $(@D)
	rm -f $@
	cd $(@D) && rm -rf work && vlib work
	cd $(@D) && $(LIMIT) vlog -sv -work work -timescale 1ns/1ps -suppress 7033 $(ETH_DEFS_questa) -f $(ROOT)/sim/questa.f -l vlog.log
	cd $(@D) && $(LIMIT) vopt -work work +acc=bcglnprst $(COVER_VOPT_$(COVER)) $(XPROP_VOPT_$(XPROP)) -suppress 13276 tb_top -o tb_top_opt -l vopt.log
	touch $@

# UVM bench on Questa: the Questa design list plus the UVM files, against Questa's precompiled UVM 1.2
# (Questa links UVM 1.1d unless told otherwise). Same optimised top name, so run_questa serves both.
QUESTA_HOME ?= $(abspath $(dir $(shell which vsim 2>/dev/null))..)
UVM_HOME    ?= $(QUESTA_HOME)/uvm-1.2
UVM_SRC     ?= $(QUESTA_HOME)/verilog_src/uvm-1.2/src
UVM_SOURCES := sim/adr_soc_uvm.f $(shell find tb/uvm rtl/adr_ip rtl/third_party_ip -path '*/uvm/*' \( -name '*.sv' -o -name '*.svh' \))
$(BUILD_DIR)/questa_uvm$(ETHVIEW)/.built: sim/questa.f $(wildcard sim/compat_fixes/*.sv) $(SIM_SOURCES) $(UVM_SOURCES)
	@mkdir -p $(@D)
	rm -f $@
	cd $(@D) && rm -rf work && vlib work
	cd $(@D) && $(LIMIT) vlog -sv -work work -L $(UVM_HOME) +incdir+$(UVM_SRC) -timescale 1ns/1ps -suppress 7033 $(ETH_DEFS_questa) -f $(ROOT)/sim/questa.f -f $(ROOT)/sim/adr_soc_uvm.f -l vlog.log
	cd $(@D) && $(LIMIT) vopt -work work -L $(UVM_HOME) +acc=bcglnprst $(COVER_VOPT_UVM_$(COVER)) -suppress 13276 adr_soc_uvm_top adr_soc_probes_bind -o tb_top_opt -l vopt.log
	touch $@

# Gate level on Questa: same steps from the netlist file list, in its own folder.
$(BUILD_DIR)/questa_netlist/.built: $(NETLIST_SOURCES)
	@mkdir -p $(@D)
	rm -f $@
	cd $(@D) && rm -rf work && vlib work
	cd $(@D) && $(LIMIT) vlog -sv -work work -timescale 1ns/1ps -f $(ROOT)/sim/adr_soc_netlist.f -l vlog.log
	cd $(@D) && $(LIMIT) vopt -work work +acc=bcglnprst tb_top -o tb_top_opt -l vopt.log
	touch $@

QUESTA_DO_1 := log -r /*; run -all; quit -f
QUESTA_DO_0 := run -all; quit -f

# Only make coverage sets COVER=1. It uses its own build folder, as a coverage build differs from a normal one.
COVER_VOPT_1 := +cover=bcesft
# UVM bench: code coverage on the chip only (i_dut and below), not on the UVM classes.
# UVM code coverage scope: our own RTL (OWN_MODULES) and the third-party files fixed in place
# (TP_PATCHED). Other vendor IP is outside the closure scope (waived as vendor-verified), and
# instrumenting the whole DUT made vopt stall on this bench (2026-12-19). No FSM (f): FSM states
# are covered through branch coverage.
COV_UNITS_TP := obi_uart_rx obi_uart_tx obi_uart_interrupts obi_uart_baudgen obi_uart_register \
  axis_baser_rx_64 fpnew_fma fpnew_cast_multi
COVER_VOPT_UVM_1 = +cover=bcest+$(subst $(eval) ,+,$(strip $(OWN_MODULES) $(COV_UNITS_TP)))
COVER_VSIM_1 := -coverage
COVER_DO_1   = coverage save -onexit -testname $(TEST) cov.ucdb;

# Only make xprop sets XPROP=1, with its own build folder (review item G6). vopt -xprop in trap mode
# leaves the simulation unchanged and reports each X on a condition (if, case, ?:, FSM state) inside
# the SoC as a warning, which check_sim_log.py fails. Checks start at XPROP_FROM, after reset, since
# every flip-flop is X before it; with WAVES=1 the waves also start there. XPROP_MODE=resolve or
# pass changes the simulation (X pessimism): for a deliberate look only. No -debugdb with -xprop.
XPROP_MODE   ?= trap
XPROP_REPORT ?= warning
XPROP_OBJ    ?= /tb_top/i_bench/i_dut.
XPROP_FROM   ?= 1us
XPROP_TESTS  ?= $(TESTS)
XPROP_VOPT_1  = -xprop,mode=$(XPROP_MODE),report=$(XPROP_REPORT),object=$(XPROP_OBJ)
XPROP_DO_1    = xprop disable; run $(XPROP_FROM); xprop enable;

# Each test only loads its own program into the shared build, in its own results folder.
sim_questa: sw questa_build run_questa

run_questa:
	rm -rf $(RUN_DIR)/$(TEST)
	mkdir -p $(RUN_DIR)/$(TEST)
	cd $(RUN_DIR)/$(TEST) && $(LIMIT) vsim -c -lib $(QUESTA_DIR)/work tb_top_opt $(COVER_VSIM_$(COVER)) $(QUESTA_VSIM_$(TB)) -suppress 7033 -wlf waves.wlf -l sim.log \
	  +rom=$(SW_DIR)/boot_rom.hex $(SRAM_ARG) $(TEST_ARGS_$(C_TEST)) $(LB_ARGS) $(SIM_ARGS) \
	  -do "$(COVER_DO_$(COVER)) $(XPROP_DO_$(XPROP)) $(QUESTA_DO_$(WAVES))" > /dev/null
	grep -q '^# \[TOP\] VERDICT: PASS' $(RUN_DIR)/$(TEST)/sim.log

# ---- VCS and Xcelium ----------------------------------------------------------------------------
# Set up like the Questa flow: one shared build per simulator and bench, every test in its own
# results folder, the same plusargs, and a pass only on the verdict line. The design file list is
# sim/vcs.f or sim/xcelium.f; TB=uvm adds sim/adr_soc_uvm.f and the UVM 1.2 library that ships with
# the simulator; NETLIST=1 uses sim/adr_soc_netlist.f. Waveforms (WAVES=1) are VPD for VCS and SHM
# for Xcelium, in the test's results folder.
# These simulators stop on a module defined twice, so the design list is generated per build with
# CVA6's write buffer replaced by its fixed copy (sim/compat_fixes/); the other two fixed copies
# replace modules that are otherwise found through -y, so sim/<sim>.f just lists them.
CS_DIR         = $(BUILD_DIR)/$(SIM)$(VIEW)
CS_UPSTREAM_WBUFFER := /rtl/third_party_ip/cva6/core/cache_subsystem/wt_dcache_wbuffer.sv
CS_FLIST_sv_0  = -f $(CS_DIR)/design.f -f $(ROOT)/sim/$(SIM).f
CS_FLIST_uvm_0 = $(CS_FLIST_sv_0) -f $(ROOT)/sim/adr_soc_uvm.f
CS_FLIST_sv_1  = -f $(ROOT)/sim/adr_soc_netlist.f
CS_FLIST       = $(CS_FLIST_$(TB)_$(NETLIST))
CS_DEPS_0      = $(CS_DIR)/design.f sim/$(SIM).f $(wildcard sim/compat_fixes/*.sv) $(SIM_SOURCES) $(if $(filter uvm,$(TB)),$(UVM_SOURCES))
CS_DEPS_1      = $(NETLIST_SOURCES)
CS_TOPS_sv     := tb_top
CS_TOPS_uvm    := adr_soc_uvm_top adr_soc_probes_bind
CS_TOP         = $(firstword $(CS_TOPS_$(TB)))
CS_PLUSARGS_uvm = +UVM_TESTNAME=$(UVM_TEST) +UVM_NO_RELNOTES $(if $(filter 0,$(TB_SYNC)),+no_c_sync)
CS_RUN_ARGS    = +rom=$(SW_DIR)/boot_rom.hex $(SRAM_ARG) $(TEST_ARGS_$(C_TEST)) $(LB_ARGS) $(CS_PLUSARGS_$(TB)) $(SIM_ARGS)

$(BUILD_DIR)/%/design.f: sim/adr_soc.f sim/cva6.f
	@mkdir -p $(@D)
	sed 's#$(CS_UPSTREAM_WBUFFER)#/sim/compat_fixes/wt_dcache_wbuffer.sv#' sim/cva6.f > $(@D)/cva6.f
	sed 's#^-f .*/sim/cva6.f#-f $(@D)/cva6.f#' sim/adr_soc.f > $@

# VCS: compile and elaborate once into simv; UVM from -ntb_opts uvm-1.2.
VCS_UVM_uvm := -ntb_opts uvm-1.2
VCS_FLAGS   ?= -full64 -sverilog -timescale=1ns/1ps -debug_access+all +lint=TFIPC-L -j$(JOBS)
VCS_DO_1    := dump -file waves.vpd -type VPD; dump -add / -depth 0; run; quit
VCS_DO_0    := run; quit
vcs_build: $(VCS_DIR)/simv

$(VCS_DIR)/simv: $(CS_DEPS_$(NETLIST))
	@mkdir -p $(@D)
	cd $(@D) && $(LIMIT) vcs $(VCS_FLAGS) $(VCS_UVM_$(TB)) $(ETH_DEFS_vcs) $(CS_FLIST) \
	  $(addprefix -top ,$(CS_TOPS_$(TB))) -o simv -l vcs_build.log

sim_vcs: sw vcs_build run_vcs

run_vcs:
	rm -rf $(RUN_DIR)/$(TEST)
	mkdir -p $(RUN_DIR)/$(TEST)
	cd $(RUN_DIR)/$(TEST) && echo '$(VCS_DO_$(WAVES))' > run.tcl && \
	  $(LIMIT) $(VCS_DIR)/simv -l sim.log $(CS_RUN_ARGS) -ucli -do run.tcl > /dev/null 2>&1
	grep -q '^\[TOP\] VERDICT: PASS' $(RUN_DIR)/$(TEST)/sim.log

# Xcelium: elaborate once into a snapshot in the build folder, then run it per test with -R.
XRUN_UVM_uvm := -uvm -uvmhome CDNS-1.2
XRUN_FLAGS   ?= -64bit -sv -timescale 1ns/1ps -access +rwc
XRUN_DO_1     = database -open waves -shm -default; probe -create $(CS_TOP) -all -depth all -database waves; run; exit
XRUN_DO_0    := run; exit
xcelium_build: $(XCELIUM_DIR)/.built

$(XCELIUM_DIR)/.built: $(CS_DEPS_$(NETLIST))
	@mkdir -p $(@D)
	rm -f $@
	cd $(@D) && $(LIMIT) xrun $(XRUN_FLAGS) $(XRUN_UVM_$(TB)) $(ETH_DEFS_xcelium) $(CS_FLIST) \
	  $(addprefix -top ,$(CS_TOPS_$(TB))) -xmlibdirname $(@D)/xcelium.d -elaborate -l xrun_build.log
	touch $@

sim_xcelium: sw xcelium_build run_xcelium

run_xcelium:
	rm -rf $(RUN_DIR)/$(TEST)
	mkdir -p $(RUN_DIR)/$(TEST)
	cd $(RUN_DIR)/$(TEST) && echo '$(XRUN_DO_$(WAVES))' > run.tcl && \
	  $(LIMIT) xrun -64bit -R -xmlibdirname $(XCELIUM_DIR)/xcelium.d $(XRUN_UVM_$(TB)) -l sim.log $(CS_RUN_ARGS) \
	  -input run.tcl > /dev/null 2>&1
	grep -q '^\[TOP\] VERDICT: PASS' $(RUN_DIR)/$(TEST)/sim.log

COVER_DIR := $(RESULTS_DIR)/coverage
OWN_MODULES := $(basename $(notdir $(wildcard rtl/adr_ip/*/rtl/*.sv) $(filter-out %_pkg.sv,$(wildcard rtl/adr_soc/*.sv rtl/adr_soc/*/*.sv))))

# UVM bench: every C test of tb/uvm/c_tests with code coverage, in its own build folder, then merged.
# A failing test is still merged (its coverage counts only if it passed: see uvm_cov_pass.txt).
UVM_COV_TESTS ?= $(basename $(notdir $(wildcard tb/uvm/c_tests/*.c)))
UVM_COV_DIR   := $(RESULTS_DIR)/coverage_uvm
coverage_uvm:
	@mkdir -p $(UVM_COV_DIR)
	@rm -f $(UVM_COV_DIR)/uvm_cov_pass.txt
	@for t in $(UVM_COV_TESTS); do \
	  $(MAKE) --no-print-directory sim SIM=questa TB=uvm TEST=$$t WAVES=0 COVER=1 \
	    BUILD_DIR=$(BUILD_DIR)/coverage RESULTS_DIR=$(UVM_COV_DIR) && echo $$t >> $(UVM_COV_DIR)/uvm_cov_pass.txt; \
	done; true
	cd $(UVM_COV_DIR) && vcover merge merged.ucdb $$(sed 's|.*|questa_uvm/&/cov.ucdb|' uvm_cov_pass.txt)
	cd $(UVM_COV_DIR) && vcover report -summary merged.ucdb > summary.txt
	cd $(UVM_COV_DIR) && for m in $(OWN_MODULES); do vcover report -du=$$m merged.ucdb; done > own_rtl.txt

# Runs every test with waveforms off, then merges them. Stops without a report if a test fails.
coverage:
	$(MAKE) --no-print-directory regress SIM=questa COVER=1 BUILD_DIR=$(BUILD_DIR)/coverage RESULTS_DIR=$(COVER_DIR)
	cd $(COVER_DIR) && vcover merge merged.ucdb $(TESTS:%=questa/%/cov.ucdb)
	cd $(COVER_DIR) && vcover report -summary merged.ucdb > summary.txt
	cd $(COVER_DIR) && for m in $(OWN_MODULES); do vcover report -du=$$m merged.ucdb; done > own_rtl.txt

# X propagation: every test in XPROP_TESTS on the Questa bench built with -xprop (see XPROP_* above).
# Summary and logs in results/xprop/; a test with an X report shows as FAIL (log check).
xprop:
	$(MAKE) --no-print-directory regress SIM=questa XPROP=1 BUILD_DIR=$(BUILD_DIR)/xprop RESULTS_DIR=$(RESULTS_DIR)/xprop TESTS="$(XPROP_TESTS)"

# Full-chip synthesis with Yosys (oss-cad-suite, yosys-slang), generic gates, no PDK.
# Results go to syn/out/, beside results/; `make clean` does not touch them.
# syn runs both steps (about 2 h); syn_gate reruns only step 2 from the saved checkpoint (about 15 min).
YOSYS ?= $(firstword $(wildcard $(HOME)/tools/oss-cad-suite/bin/yosys) yosys)
# Synthesis reads its own copy of the simulation file lists: without the testbench files (paths
# containing /tb/), as it builds only adr_soc_top and slang rejects bench code that the simulators
# accept; and with syn/fixes/tc_sram_wrapper_syn.sv instead of CVA6's tc_sram_wrapper.sv, because
# yosys-slang drops that wrapper's type-parameter ports, which removed the cache memories.
SYN_CVA6_SRAM_WRAPPER := /rtl/third_party_ip/cva6/common/local/util/tc_sram_wrapper.sv
# ETH_RATE=10 (used for the sky130 netlist, whose STA times the 10G clock) stops after the checkpoint,
# so the 25G generic netlist of NETLIST=1 is not replaced.
syn:
	@mkdir -p syn/out
	sed 's#$(SYN_CVA6_SRAM_WRAPPER)#/syn/fixes/tc_sram_wrapper_syn.sv#' sim/cva6.f > syn/out/cva6_syn.f
	grep -v '/tb/' sim/adr_soc.f | sed 's#/sim/cva6.f#/syn/out/cva6_syn.f#' > syn/out/adr_soc_syn.f
	$(if $(ETHVIEW),echo '+define+ADR_ETH_10G' >> syn/out/adr_soc_syn.f)
	cd $(ROOT) && ADR_ROOT=$(ROOT) $(LIMIT) $(YOSYS) -q -l syn/out/coarse.log syn/scripts/adr_soc_coarse.ys
	$(if $(ETHVIEW),@echo 'ETH_RATE=10: checkpoint for syn_sky130 only; the generic netlist stays at 25G',$(MAKE) syn_gate)

syn_gate:
	cd $(ROOT) && $(LIMIT) $(YOSYS) -q -l syn/out/gate.log syn/scripts/adr_soc_gate.ys

# sky130 cell netlist (step 2b) from the same checkpoint, for STA and SDF gate-level simulation.
SKY130_HD ?= $(HOME)/tools/pdk/sky130A/libs.ref/sky130_fd_sc_hd
syn_sky130:
	cd $(ROOT) && SKY130_HD=$(SKY130_HD) $(LIMIT) $(YOSYS) -q -l syn/out/sky130.log -c syn/scripts/adr_soc_sky130.tcl
	cd $(ROOT) && python3 syn/scripts/gen_macro_views.py syn/out/adr_soc_macros.json syn/out/adr_soc_macros syn/out/adr_soc_top_sky130.v

# Connectivity proofs: the table formal/conn/adr_conn_table.csv (interrupts, clocks and gates,
# resets, APB slots and address rules, pads and pin mux) proven with yosys-slang and SymbiYosys
# from oss-cad-suite, leaf blocks as blackboxes. About 20 s. Reports in results/formal/conn_*.txt.
# CONN_ARGS="--mutate <row>[,<row>]" inverts rows, to check that the flow catches them.
conn:
	cd $(ROOT) && BUILD_DIR=$(BUILD_DIR) $(LIMIT) python3 formal/conn/adr_conn.py $(CONN_ARGS)

# RISC-V architecture tests (riscv-arch-test, outside the project: ARCH_TEST_DIR, default
# ~/tools/src/riscv-arch-test) on the Verilator bench, each checked against Spike (~/tools/spike).
# Our side: tb/common/arch_test/. One test at a time; each simulation runs in its own memory cap.
# ARCH_ARGS="--ext I,M --tests add" picks tests; "--sim none" stops after the Spike steps.
# Summary in results/arch_test/<sim>/summary.txt.
arch_test:
	cd $(ROOT) && BUILD_DIR=$(BUILD_DIR) MEM_MAX=$(MEM_MAX) python3 scripts/arch_test.py $(ARCH_ARGS)

clean:
	rm -rf $(BUILD_DIR)
