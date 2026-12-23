#***************************************************************
# Project name                  : ADR SoC
# File Name                     : adr_soc_sta.tcl
# Module/class Name             : OpenSTA script
# Author                        : Vijay Bogati
# Description                   : Pre-layout STA of the sky130 netlist at one corner; reports and SDF for gate-level simulation
#***************************************************************

# Run from the project root: sta -exit syn/sta/adr_soc_sta.tcl, with environment:
#   SKY130_HD   library folder; CORNER ss (setup, ss_100C_1v60), tt or ff (hold, ff_n40C_1v95)
#   CLK_PERIOD  optional system clock period in ns (default in adr_soc.sdc)
#   SIZED=1     netlist after OpenROAD sizing, with its placement wire estimate (SPEF) and its real reset
#               buffers: no ideal reset network. Output then goes to syn/out/sta_sized_<corner>/.
#   CTS=1       database with clock trees (with SIZED=1 and ODB): real clock delays instead of ideal clocks.
#               Output then goes to syn/out/sta_cts_<corner>/.
#   ODB         run under OpenROAD on this sized database instead of a netlist and SPEF (with SIZED=1)
#   NETLIST, SPEF, SDC, TOP, MACROS, STA_OUT   optional other files (small test designs)
# Output in syn/out/sta_<corner>/: summary, worst paths, unconstrained endpoints, SDF.
set corner $::env(CORNER)
set libs [dict create ss sky130_fd_sc_hd__ss_100C_1v60 tt sky130_fd_sc_hd__tt_025C_1v80 ff sky130_fd_sc_hd__ff_n40C_1v95]
proc env_or {name dflt} { return [expr {[info exists ::env($name)] ? $::env($name) : $dflt}] }
set sized [env_or SIZED 0]
set out [env_or STA_OUT syn/out/sta_[expr {[env_or CTS 0] ? "cts_" : $sized ? "sized_" : ""}]$corner]
set top [env_or TOP adr_soc_top]
set netlist [env_or NETLIST syn/out/adr_soc_top_sky130[expr {$sized ? "_sized" : ""}].v]
file mkdir $out
if {[info exists ::env(CLK_PERIOD)]} { set CLK_PERIOD $::env(CLK_PERIOD) }

read_liberty $::env(SKY130_HD)/lib/[dict get $libs $corner].lib
# Memory macros: pins only, no timing arcs, so paths end at their pins.
read_liberty [env_or MACROS syn/out/adr_soc_macros].lib
if {[env_or ODB ""] ne ""} {
  # Run by OpenROAD: the sized design with its placement, wires estimated here. Its SPEF writer crashes on the chip (F15).
  read_db $::env(ODB)
  read_sdc [env_or SDC syn/sta/adr_soc.sdc]
  set_wire_rc -signal -layer met2
  set_wire_rc -clock -layer met5
  estimate_parasitics -placement
} else {
  read_verilog $netlist
  link_design $top
  read_sdc [env_or SDC syn/sta/adr_soc.sdc]
  if {$sized} {
    read_spef [env_or SPEF ${netlist}.spef]
    report_parasitic_annotation
  }
}
if {[env_or CTS 0]} { set_propagated_clock [all_clocks]; estimate_parasitics -placement; report_clock_skew }
# Pre-layout: the reset synchronizer outputs fan out to most flops with no buffer tree yet (that comes
# with layout, like the clock tree), so they are ideal networks here; otherwise one dfrtp_1 driving
# thousands of pins dominates every path. The flops are found by their D net in adr_rst_gen;
# the memory macros also have pins on these nets and must not match (OpenSTA crashes on the missing CLK pin).
set rst_q {}
if {!$sized} { foreach n [get_nets -hierarchical {i_rst_gen.*synch_regs_q*}] {
  foreach p [get_pins -of_objects $n -filter "name == D"] {
    set q [get_pins -quiet -of_objects [get_cells -of_objects $p] -filter "direction == output"]
    if {[llength $q]} { lappend rst_q {*}$q }
  }
} }
puts "ideal reset networks: [llength $rst_q] synchronizer outputs"
if {[llength $rst_q] > 40} { puts "Error: too many reset synchronizer outputs, check the net pattern"; exit 1 }
if {[llength $rst_q]} { set_ideal_network $rst_q }
# The driving flop's own CLK->Q arc would still see the full load: give it a fixed delay that stands
# for a buffered reset tree (RST_TREE_NS, default 1.0 ns), so reset release stays timed.
set rst_tree [expr {[info exists ::env(RST_TREE_NS)] ? $::env(RST_TREE_NS) : 1.0}]
foreach q $rst_q {
  set ck [get_pins -of_objects [get_cells -of_objects $q] -filter "name == CLK"]
  set_assigned_delay -cell -from $ck -to $q $rst_tree
  set_assigned_transition 0.2 $q
}

# OpenROAD's built-in OpenSTA is older and has the former name of this option.
set group_count [expr {[env_or ODB ""] ne "" ? "-group_count" : "-group_path_count"}]
report_checks -path_delay max $group_count 20 -format full_clock_expanded > $out/setup_paths.txt
report_checks -path_delay min $group_count 20 -format full_clock_expanded > $out/hold_paths.txt
report_check_types -max_slew -max_capacitance -max_fanout -violators > $out/drv.txt
check_setup -verbose > $out/check_setup.txt
set f [open $out/summary.txt w]
puts $f "corner $corner  clk period [get_property [get_clocks clk] period] ns"
close $f
report_worst_slack -max >> $out/summary.txt
report_worst_slack -min >> $out/summary.txt
report_tns >> $out/summary.txt
report_clock_min_period > $out/min_period.txt
# report_clock_min_period can miss a register path when an input path to the same flop is worse. This is the
# direct figure: period minus the worst slack between registers of the same clock (single-cycle paths; a
# half-cycle path needs more than this shows). Use it to choose the clock of the timed simulations.
set f [open $out/min_period_reg.txt w]
foreach clk [all_clocks] {
  set ck_pins [all_registers -clock $clk -clock_pins]
  set d_pins [all_registers -clock $clk -data_pins]
  if {![llength $ck_pins] || ![llength $d_pins]} { continue }
  set pe [find_timing_paths -from $ck_pins -to $d_pins -path_delay max]
  if {![llength $pe]} { continue }
  # One path per path group comes back, in no useful order: take the worst.
  set slack 1e9
  foreach e $pe { set v [get_property $e slack]; if {$v < $slack} { set slack $v } }
  set period [get_property $clk period]
  puts $f [format "%s period %.3f reg-to-reg slack %.3f min period %.3f" [get_name $clk] $period $slack [expr {$period - $slack}]]
}
close $f
write_sdf -divider . -no_timestamp $out/${top}_$corner.sdf
