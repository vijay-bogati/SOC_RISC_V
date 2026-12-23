#!/bin/bash
#***************************************************************
# Project name                  : ADR SoC
# File Name                     : uvm_regress.sh
# Module/class Name             : UVM regression runner
# Author                        : Vijay Bogati
# Description                   : UVM regression on Questa, one test at a time, with a summary line per test
#***************************************************************
# Usage (from the ADR_SOC folder):  scripts/uvm_regress.sh <summary file> [tests...]
# Default tests: all 22 (rx_errors and concurrent exist on this bench only). Each runs without
# loopbacks (the VIP plays every device; the Makefile sets LOOPBACK per test, see LOOPBACKS_<test>),
# waveforms off. Then:
#   - one loopback sanity run, LB_SANITY (default periph_lb: periph with its own loopbacks);
#   - one i2c run with waveforms on (owner's Questa rule).
# Never +loopback_all. Waits first for any running "make regress" (one build at a time).
set -u
cd "$(dirname "$0")/.." || exit 1
summary=$1; shift
tests=${*:-"smoke irq debug periph serial timers aes sys eth usb ddr dma misc uart_i2c i2c amo lrsc sba rx_errors concurrent reset_traffic clk_gate mmu uart16550 reg_readonly spi_modes i2c_modes i2c_stretch_short i2c_stretch_long uart_modes uart_formats_56 uart_formats_78 sba_reset reset_drain boot_qspi boot_debug"}
lb_sanity=${LB_SANITY:-periph_lb}

while pgrep -f '^make .*regress' >/dev/null; do sleep 30; done
echo "start $(date +%F_%T)"

for t in $tests $lb_sanity; do make --no-print-directory sw SIM=questa TB=uvm TEST=$t || exit 1; done
make --no-print-directory questa_build SIM=questa TB=uvm || { echo "BUILD FAILED"; exit 1; }
rundir=results/questa_uvm
: > "$summary"

run_one() {  # test, waves
  local t=$1 w=$2 s rc log cyc uvm verdict logchk skips lb
  s=$(date +%s)
  make --no-print-directory run_questa SIM=questa TB=uvm TEST=$t WAVES=$w > /dev/null 2>&1
  rc=$?
  log=$rundir/$t/sim.log
  cyc=$(grep -oE '[0-9]+ cycles' $log | tail -1)
  uvm=$(grep -E '^# UVM_(WARNING|ERROR|FATAL) :' $log | tr -s ' ' | sed 's/^# //' | tr '\n' ' ')
  verdict=$(grep -oE '\[TOP\] VERDICT: [A-Z]+' $log | tail -1)
  skips=$(grep -cE '^(# )?  SKIP  ' $log)
  lb=$(grep -oE 'loopbacks: .*' $log | head -1 | sed 's/ (\([A-Za-z0-9]*\) driver)//g')
  # Log check (H3): no unwaived simulator error, fatal or warning, e.g. a third-party assertion.
  if python3 scripts/check_sim_log.py $log > /dev/null; then logchk="log clean"; else logchk="LOG CHECK FAILED"; fi
  echo "$t rc=$rc ${verdict:-NO VERDICT} ($cyc) skipped=$skips [$uvm] $logchk ${lb:-} waves=$w $(( $(date +%s) - s ))s" | tee -a "$summary"
  python3 scripts/check_sim_log.py $log | sed 's/^/    /' >> "$summary"
  grep -h 'C_PRINT\|C PRINT' $log | sed 's/^/    /' >> "$summary"
}

for t in $tests; do run_one $t 0; done
echo "regression done $(date +%F_%T)"
run_one $lb_sanity 0     # loopback mode, sanity
run_one i2c 1            # waveforms on, sanity
echo "i2c wlf $(du -h $rundir/i2c/waves.wlf | cut -f1)" | tee -a "$summary"
echo "end $(date +%F_%T)"
