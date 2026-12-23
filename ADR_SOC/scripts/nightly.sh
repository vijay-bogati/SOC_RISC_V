#!/bin/bash
#***************************************************************
# Project name                  : ADR SoC
# File Name                     : nightly.sh
# Module/class Name             : nightly regression
# Author                        : Vijay Bogati
# Description                   : Full regression in one go: Verilator, UVM, arch tests, connectivity; history and reruns with waves
#***************************************************************
# Usage (from anywhere):  scripts/nightly.sh [verilator] [uvm] [arch] [conn]    (default: all four)
# Starts nothing by itself: run it by hand, or from a scheduler the owner sets up.
# Steps, one at a time (one build or test at a time, JOBS=2, memory caps from the Makefile):
#   verilator  make regress SIM=verilator, every Verilator test (VERILATOR_TESTS)
#   uvm        scripts/uvm_regress.sh, every UVM test, then its loopback and waveform sanity runs
#   arch       scripts/arch_test.py, RISC-V architecture tests checked against Spike (Verilator)
#   conn       make conn, the formal connectivity proofs
# Then every failed Verilator or UVM test runs again with waveforms on (its result folder then
# holds the waves), and one line per test goes into results/history.csv:
#   date,flow,test,result,cycles,seconds
# The report results/nightly/<date>/report.txt lists the failures and what changed since the
# previous night in the history (new failures, fixed tests).
set -u
cd "$(dirname "$0")/.." || exit 1
steps=${*:-"verilator uvm arch conn"}
day=$(date +%F_%H%M)
out=results/nightly/$day
hist=results/history.csv
mkdir -p "$out"
[ -f $hist ] || echo "date,flow,test,result,cycles,seconds" > $hist
VERILATOR_TESTS=${VERILATOR_TESTS:-"smoke irq debug periph serial timers aes sys eth usb ddr dma misc uart_i2c i2c amo lrsc reset_traffic clk_gate mmu boot_qspi boot_debug"}
report=$out/report.txt
: > "$report"
log() { echo "$*" | tee -a "$report"; }

# One build at a time: wait for a regression, build or simulation already running.
while pgrep -f 'make .*(regress|verilate|questa_build|sim)|vsimk|Vtb_top' > /dev/null; do sleep 60; done
log "nightly $day: $steps"

# result <flow> <test> <log> <seconds>: one history line, PASS only with the bench verdict.
result() {
  local r cyc
  if grep -qE '^(# )?\[TOP\] VERDICT: PASS' "$3" 2> /dev/null && python3 scripts/check_sim_log.py "$3" > /dev/null; then
    r=PASS
  else
    r=FAIL
  fi
  cyc=$(grep -oE '[0-9]+ cycles' "$3" 2> /dev/null | tail -1 | cut -d' ' -f1)
  echo "$day,$1,$2,$r,${cyc:-},$4" >> $hist
  [ $r = PASS ]
}

failed_v=""; failed_u=""
for step in $steps; do
  s=$(date +%s)
  case $step in
    verilator)
      make --no-print-directory regress SIM=verilator TB=sv TESTS="$VERILATOR_TESTS" > "$out/verilator.log" 2>&1
      for t in $VERILATOR_TESTS; do
        result verilator $t results/verilator/$t/sim.log 0 || failed_v="$failed_v $t"
      done
      log "verilator: $(grep -c PASS results/summary_verilator.txt) of $(echo $VERILATOR_TESTS | wc -w) pass;${failed_v:- no} failures ($(( $(date +%s) - s )) s)" ;;
    uvm)
      scripts/uvm_regress.sh "$out/summary_questa_uvm.txt" > "$out/uvm.log" 2>&1
      while read -r t rest; do
        case $rest in *waves=1*) continue ;; esac      # the waveform sanity run repeats a test
        [ -f results/questa_uvm/$t/sim.log ] || continue
        sec=$(echo "$rest" | grep -oE '[0-9]+s$' | tr -d s)
        result uvm $t results/questa_uvm/$t/sim.log "${sec:-0}" || failed_u="$failed_u $t"
      done < <(grep -E '^[a-z_0-9]+ rc=' "$out/summary_questa_uvm.txt")
      log "uvm:${failed_u:- no} failures ($(( $(date +%s) - s )) s)" ;;
    arch)
      python3 scripts/arch_test.py > "$out/arch_test.log" 2>&1
      cp results/arch_test/verilator/summary.txt "$out/arch_test_summary.txt" 2> /dev/null
      while read -r st ext t rest; do
        case $st in PASS|FAIL|ERROR) echo "$day,arch,$t,$st,," >> $hist ;; esac
      done < results/arch_test/verilator/summary.txt
      log "arch tests: $(sed -n 3p results/arch_test/verilator/summary.txt) ($(( $(date +%s) - s )) s)" ;;
    conn)
      if make --no-print-directory conn > "$out/conn.log" 2>&1; then r=PASS; else r=FAIL; fi
      echo "$day,conn,all,$r,,$(( $(date +%s) - s ))" >> $hist
      log "connectivity proofs: $r ($(( $(date +%s) - s )) s)" ;;
    *) log "unknown step $step" ;;
  esac
done

# Failed tests again, waveforms on, so the morning starts with waves to look at.
for t in $failed_v; do
  make --no-print-directory sim SIM=verilator TB=sv TEST=$t WAVES=1 > "$out/rerun_verilator_$t.log" 2>&1
  log "rerun with waves: verilator $t -> results/verilator/$t"
done
for t in $failed_u; do
  make --no-print-directory run_questa SIM=questa TB=uvm TEST=$t WAVES=1 > "$out/rerun_uvm_$t.log" 2>&1
  log "rerun with waves: uvm $t -> results/questa_uvm/$t"
done

# Changes against the previous night in the history.
prev=$(cut -d, -f1 $hist | grep -v '^date$' | sort -u | grep -v "^$day$" | tail -1)
if [ -n "$prev" ]; then
  log "since $prev:"
  join -t, -j1 <(grep "^$prev," $hist | awk -F, '{print $2":"$3","$4}' | sort -u) \
               <(grep "^$day," $hist | awk -F, '{print $2":"$3","$4}' | sort -u) |
    awk -F, '$2 != $3 {print "  " $1 ": " $2 " -> " $3}' | tee -a "$report"
fi
log "report: $report"
grep -q ",FAIL," <(grep "^$day," $hist) && exit 1 || exit 0
