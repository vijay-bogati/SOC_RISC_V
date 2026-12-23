#***************************************************************
# Project name                  : ADR SoC
# File Name                     : adr_soc_sky130.tcl
# Module/class Name             : Yosys Tcl script
# Author                        : Vijay Bogati
# Description                   : Full-chip synthesis step 2b: checkpoint to a sky130_fd_sc_hd cell netlist for STA and SDF GLS
#***************************************************************

# Same checkpoint as adr_soc_gate.ys (step 1, adr_soc_coarse.ys), mapped to the open-source
# SkyWater sky130_fd_sc_hd library at the typical corner. Pre-layout: cell delays only, no wires,
# ideal clock and reset networks. adr_mem_model (boot ROM, SRAM) stays a black box, as in the
# generic netlist. Memories of 8 Kbit and more (SIZE >= 256 words and WIDTH >= 32: the DDR storage,
# which models the off-chip DRAM, the cache data and tag arrays, the Ethernet FIFOs and the USB
# buffer) stand for SRAM macros: each becomes a module of its own, behavioural for simulation and a
# black box for STA and OpenROAD, with no delays. Smaller memories (2 Kbit and less: FIFOs, decode
# tables) are mapped to flip-flops.
# Mapping everything (synth -run fine) turned the 256 Mbit DDR storage into flip-flops and passed
# the 8 GB limit (2026-12-19).
# Run: yosys -c syn/scripts/adr_soc_sky130.tcl, with SKY130_HD set (the Makefile does it).
yosys -import
# Not for ordinary logic: power-domain isolation and level-shift cells, probes, spare cells.
set dont_use {-dont_use *lpflow* -dont_use *probe* -dont_use *macro_sparecell*}
set lib $::env(SKY130_HD)/lib/sky130_fd_sc_hd__tt_025C_1v80.lib

set coarse [expr {[info exists ::env(COARSE)] ? $::env(COARSE) : {syn/out/adr_soc_top_coarse.il}}]
set out [expr {[info exists ::env(OUTDIR)] ? $::env(OUTDIR) : {syn/out}}]
# Optional restart points: with CKPT=<folder on a local disk> the design is saved before and after ABC (the
# longest pass), and a rerun starts from the latest one that is newer than the coarse checkpoint.
# Delete the folder after a change to this script or to the constraint file.
set ckpt [expr {[info exists ::env(CKPT)] ? $::env(CKPT) : {}}]
proc ckpt_ok {name} {
  global ckpt coarse
  set f $ckpt/$name.il
  return [expr {$ckpt ne "" && [file exists $f] && [file mtime $f] > [file mtime $coarse]}]
}
proc ckpt_save {name} {
  global ckpt
  if {$ckpt eq ""} { return }
  file mkdir $ckpt
  write_rtlil $ckpt/$name.tmp
  exec sync $ckpt/$name.tmp
  file rename -force $ckpt/$name.tmp $ckpt/$name.il
}
if {![ckpt_ok abc]} {
if {![ckpt_ok pre_abc]} {
read_rtlil $coarse
hierarchy -top adr_soc_top
select -set macros t:\$mem_v2 r:SIZE>=256 %i r:WIDTH>=32 %i t:adr_mem_model %u
tee -o $out/macros_sky130.txt select -list @macros
# Each memory (and each boot ROM / SRAM storage box) moves into a module of its own, adr_soc_top_mac_<n>, which is
# a black box from here on. One netlist then serves STA, OpenROAD and simulation: the tools link the
# macros from generated LEF and Liberty views, the simulator from adr_soc_macros.v.
set f [open $out/macros_sky130.txt]
set n 0
while {[gets $f cell] >= 0} {
  if {$cell eq ""} { continue }
  setattr -set submod "\"mac_$n\"" $cell
  incr n
}
close $f
submod
select adr_soc_top_mac_*
write_verilog -noattr -selected $out/adr_soc_macros.v
write_json -selected $out/adr_soc_macros.json
select -clear
yosys blackbox adr_soc_top_mac_*
if {[info exists ::env(PREP_ONLY)]} { exit 0 }
# synth's fine step, with memory_map limited to the small memories.
opt -fast -full
memory_map
opt -full
techmap
opt -fast
opt -fast -full
# Flip-flops and latches to library cells (dfflibmap legalizes first), then logic with ABC.
dfflibmap -liberty $lib {*}$dont_use
opt -fast
ckpt_save pre_abc
} else { read_rtlil $ckpt/pre_abc.il }
# The constraint file turns on ABC's buffering of high-fanout nets and its gate sizing; without it
# every cell has drive 1 and the delays of high-fanout nets mean nothing. Delay target in ps.
# ABC's default script without its area-oriented dc2 pass, which takes the adders apart (F09). One pass over the whole chip:
# splitting the cells over two passes breaks chained arithmetic.
abc -liberty $lib -constr syn/scripts/adr_soc_sky130.constr -D 10000 {*}$dont_use -script {+strash;&get,-n;&fraig,-x;&put;scorr;dretime;retime,-o,-D,10000;strash;&get,-n;&dch,-f;&nf,-D,10000;&put;buffer;upsize,-D,10000;dnsize,-D,10000;stime,-p}
ckpt_save abc
} else { read_rtlil $ckpt/abc.il }
opt_clean -purge
# Pin directions of the library cells, so that check knows the drivers.
read_liberty -lib -ignore_miss_func $lib
# Internal buses split to single-bit nets (ports keep their names).
splitnets
setundef -zero
opt_clean -purge
tee -o $out/adr_soc_top_sky130_stat.txt stat -liberty $lib
tee -o $out/check_sky130.txt check
# Anything still generic (not a library cell or memory) is listed here and must be empty.
tee -o $out/unmapped_sky130.txt select -list t:\$_* 
# Assertion and print cells are simulation only and not in the library (OpenSTA cannot read them).
delete t:\$check t:\$print
hilomap -singleton -hicell sky130_fd_sc_hd__conb_1 HI -locell sky130_fd_sc_hd__conb_1 LO
opt_clean -purge
write_verilog -noattr -noexpr $out/adr_soc_top_sky130.v
