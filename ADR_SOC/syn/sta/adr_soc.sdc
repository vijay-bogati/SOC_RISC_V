#***************************************************************
# Project name                  : ADR SoC
# File Name                     : adr_soc.sdc
# Module/class Name             : Timing constraints
# Author                        : Vijay Bogati
# Description                   : Pre-layout constraints for adr_soc_top on sky130_fd_sc_hd: clocks, clock groups, I/O delays
#***************************************************************

# Pre-layout: ideal clocks (no latency, small uncertainty for skew and jitter), no wire load.
# Periods in ns come from Tcl variables so the STA script can sweep them; defaults below.
if {![info exists CLK_PERIOD]}  { set CLK_PERIOD  20.0 }   ;# system clock, 50 MHz target in sky130 hd
if {![info exists ETH_PERIOD]}  { set ETH_PERIOD  6.4  }   ;# 10G SerDes word clock, 156.25 MHz
if {![info exists USB_PERIOD]}  { set USB_PERIOD  20.833 } ;# 48 MHz
if {![info exists JTAG_PERIOD]} { set JTAG_PERIOD 100.0 }  ;# 10 MHz TCK
if {![info exists RTC_PERIOD]}  { set RTC_PERIOD  1000.0 } ;# time base input

create_clock -name clk    -period $CLK_PERIOD  [get_ports clk_i]
create_clock -name eth_tx -period $ETH_PERIOD  [get_ports eth_tx_clk_i]
create_clock -name eth_rx -period $ETH_PERIOD  [get_ports eth_rx_clk_i]
create_clock -name usb    -period $USB_PERIOD  [get_ports usb_clk_i]
create_clock -name tck    -period $JTAG_PERIOD [get_ports jtag_tck_i]
create_clock -name rtc    -period $RTC_PERIOD  [get_ports rtc_i]
set_clock_uncertainty 0.25 [all_clocks]

# The clock domains only meet through synchronizers and async FIFOs (MICROARCHITECTURE section 6):
# no timed paths between them.
set_clock_groups -asynchronous -group clk -group eth_tx -group eth_rx -group usb -group tck -group rtc

# Inputs other than the named ports (portable: OpenSTA has no remove_from_collection).
proc adr_inputs_except {names} {
  set r {}
  foreach p [all_inputs] { if {[lsearch -exact $names [get_property $p name]] < 0} { lappend r $p } }
  return $r
}

# Board-level I/O budget: 30% of the period on each side, against the clock of the pin's domain.
set clk_ins  [adr_inputs_except {clk_i eth_tx_clk_i eth_rx_clk_i usb_clk_i jtag_tck_i rtc_i rst_ni jtag_trst_ni}]
set_input_delay  [expr 0.3 * $CLK_PERIOD]  -clock clk    $clk_ins
set_output_delay [expr 0.3 * $CLK_PERIOD]  -clock clk    [all_outputs]
set_input_delay  [expr 0.3 * $ETH_PERIOD]  -clock eth_rx [get_ports {eth_serdes_rx_data_i* eth_serdes_rx_hdr_i*}]
set_output_delay [expr 0.3 * $ETH_PERIOD]  -clock eth_tx [get_ports {eth_serdes_tx_data_o* eth_serdes_tx_hdr_o*}]
set_input_delay  [expr 0.3 * $USB_PERIOD]  -clock usb    [get_ports {usb_dp_i usb_dn_i usb_sense_i}]
set_output_delay [expr 0.3 * $USB_PERIOD]  -clock usb    [get_ports {usb_dp_o usb_dp_en_o usb_dn_o usb_dn_en_o usb_dp_pullup_o usb_dn_pullup_o}]
set_input_delay  [expr 0.3 * $JTAG_PERIOD] -clock tck    [get_ports {jtag_tms_i jtag_tdi_i}]
set_output_delay [expr 0.3 * $JTAG_PERIOD] -clock tck    [get_ports {jtag_tdo_o jtag_tdo_oe_o}]

# Asynchronous inputs that the chip synchronizes (UART RX, GPIO, I2C, boot pins, ADC compare):
# they are constrained above for a bound but do not set the clock period.
set_false_path -from [get_ports {uart0_rx_i uart1_rx_i gpio_in_i* i2c_scl_i i2c_sda_i boot_pins_i* adc_compare_i}]
# Resets: asserted asynchronously, released through reset synchronizers (adr_rst_gen).
set_false_path -from [get_ports {rst_ni jtag_trst_ni}]

set_driving_cell -lib_cell sky130_fd_sc_hd__buf_4 [adr_inputs_except {clk_i eth_tx_clk_i eth_rx_clk_i usb_clk_i jtag_tck_i rtc_i}]
set_load 0.02 [all_outputs]
