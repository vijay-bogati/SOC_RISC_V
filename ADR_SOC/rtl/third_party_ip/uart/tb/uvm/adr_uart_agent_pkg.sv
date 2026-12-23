/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_uart_agent_pkg.sv
 Module/class Name             : adr_uart_agent_pkg
 Author                        : Vijay Bogati
 Description                   : UVM UART agent: item, configuration, monitors, driver, coverage and agent; 8N1, optional parity, error injection
***************************************************************/

// UVM benches only (a simulator with UVM 1.2). Reusable at IP level and SoC level.
// The monitor decodes 8N1 frames from adr_uart_if.tx, counting system clocks per bit, and writes
// one adr_uart_item per byte to its analysis port, on the clock where the middle of the stop bit
// is reached. That is the same clock on which the Verilator bench's decoder handles the byte, so a
// subscriber that reads its bench's cycle count in write() counts the way the Verilator bench does
// (the counts of a whole test still differ between the benches, which run different builds). The agent has no time base of its own. The number of bytes is reported at the end.
// With cfg.monitor_rx a second monitor (rx_mon) decodes the rx line the same way: the bytes sent
// into the DUT, whoever drives the line.
// cfg.parity adds a parity bit to every frame (driver and monitors); the default is none (8N1).
// Error injection (driver, per item): bad_parity sends the wrong parity bit, bad_stop sends a low
// stop bit (framing error), break_frame holds the line low for two frame times (a break: longer
// than one frame, stop bit included). The monitors check the parity and stop bits and set parity_err / frame_err on the item
// (a break is data 0 with frame_err); after a low stop bit they wait for the line to go high
// before looking for the next start bit, as a receiver does.
// adr_uart_coverage holds cg_uart (ADR_COVERAGE_PLAN 4.2): one sample per byte, from the
// monitors it is connected to (tx_export: from the DUT, rx_export: to the DUT).

package adr_uart_agent_pkg;

  import uvm_pkg::*;
  `include "uvm_macros.svh"

  // One byte seen on the line.
  class adr_uart_item extends uvm_sequence_item;
    rand logic [7:0] data;
    bit bad_parity;   // driver: send the wrong parity bit (cfg.parity on)
    bit bad_stop;     // driver: send a low stop bit
    bit break_frame;  // driver: hold the line low for two frame times (a break), then idle
    bit parity_err;   // monitor: the parity bit was wrong
    bit frame_err;    // monitor: the stop bit was low (with data 0: a break)

    `uvm_object_utils_begin(adr_uart_item)
      `uvm_field_int(data, UVM_ALL_ON)
      `uvm_field_int(bad_parity, UVM_ALL_ON)
      `uvm_field_int(bad_stop, UVM_ALL_ON)
      `uvm_field_int(break_frame, UVM_ALL_ON)
      `uvm_field_int(parity_err, UVM_ALL_ON)
      `uvm_field_int(frame_err, UVM_ALL_ON)
    `uvm_object_utils_end

    function new(string name = "adr_uart_item");
      super.new(name);
    endfunction
  endclass

  class adr_uart_config extends uvm_object;
    `uvm_object_utils(adr_uart_config)

    virtual adr_uart_if vif;
    int unsigned        cycles_per_bit = 32;  // system clocks per bit: divisor x 16
    uvm_active_passive_enum is_active = UVM_PASSIVE;  // active: the driver owns the rx line
    bit                 monitor_rx = 1'b0;    // also decode the rx line (rx_mon)
    int unsigned        parity = 0;           // parity bit: 0 none (8N1), 1 odd, 2 even

    function new(string name = "adr_uart_config");
      super.new(name);
    endfunction
  endclass

  // The parity bit of a byte: odd (1) makes the number of ones odd, even (2) makes it even.
  function automatic logic parity_bit(int unsigned parity, logic [7:0] data);
    return (parity == 1) ? ~^data : ^data;
  endfunction

  class adr_uart_monitor extends uvm_monitor;
    `uvm_component_utils(adr_uart_monitor)

    uvm_analysis_port #(adr_uart_item) ap;
    adr_uart_config                    cfg;
    bit                                rx_side;  // decode the rx line instead of tx
    int unsigned                       bytes;
    int unsigned                       parity_errors, frame_errors;

    function new(string name, uvm_component parent);
      super.new(name, parent);
      ap = new("ap", this);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      if (!uvm_config_db #(adr_uart_config)::get(this, "", "cfg", cfg))
        `uvm_fatal("NOCFG", "adr_uart_config not set for the monitor")
    endfunction

    // Wait half a bit after the falling edge, check the start bit is still low,
    // take 8 bits one bit apart (LSB first), the parity bit if cfg.parity is on, then report in
    // the middle of the stop bit. After a low stop bit, wait for the line to go high again.
    task run_phase(uvm_phase phase);
      typedef enum { Idle, Start, Data, Parity, Stop, WaitHigh } state_e;
      state_e      state   = Idle;
      int unsigned count   = 0;
      int unsigned bit_idx = 0;
      logic [7:0]  shift   = '0;
      logic        par     = 1'b0;
      logic        line;
      forever begin
        @(cfg.vif.mon_cb);
        line = rx_side ? cfg.vif.mon_cb.rx : cfg.vif.mon_cb.tx;
        if (cfg.vif.mon_cb.rst_n !== 1'b1) begin
          state = Idle;
          count = 0;
          bit_idx = 0;
          shift = '0;
          continue;
        end
        case (state)
          Idle: if (line === 1'b0) begin
            state = Start;
            count = cfg.cycles_per_bit / 2 - 1;
          end
          Start: if (count == 0) begin
            state   = (line === 1'b0) ? Data : Idle;  // high again: a glitch
            count   = cfg.cycles_per_bit - 1;
            bit_idx = 0;
          end else count--;
          Data: if (count == 0) begin
            shift = {line, shift[7:1]};
            count = cfg.cycles_per_bit - 1;
            if (bit_idx == 7) state = (cfg.parity != 0) ? Parity : Stop;
            bit_idx++;
          end else count--;
          Parity: if (count == 0) begin
            par   = line;
            count = cfg.cycles_per_bit - 1;
            state = Stop;
          end else count--;
          Stop: if (count == 0) begin
            adr_uart_item item = adr_uart_item::type_id::create("item");
            item.data       = shift;
            item.frame_err  = (line !== 1'b1);
            item.parity_err = (cfg.parity != 0) && (par !== parity_bit(cfg.parity, shift));
            bytes++;
            if (item.frame_err) frame_errors++;
            if (item.parity_err) parity_errors++;
            if (item.frame_err || item.parity_err)
              `uvm_info("UART", $sformatf("%s byte %h with%s%s", rx_side ? "rx" : "tx", shift,
                                          item.parity_err ? " a parity error" : "",
                                          item.frame_err ? (shift == 8'h00 ? " a break" : " a framing error") : ""), UVM_MEDIUM)
            ap.write(item);
            state = item.frame_err ? WaitHigh : Idle;
          end else count--;
          WaitHigh: if (line === 1'b1) state = Idle;
        endcase
      end
    endtask

    function void report_phase(uvm_phase phase);
      string errors = "";
      if (parity_errors + frame_errors != 0)
        errors = $sformatf(" (%0d with a parity error, %0d with a framing error or break)", parity_errors, frame_errors);
      `uvm_info("UART", $sformatf("%0d bytes %s%s", bytes, rx_side ? "sent to the DUT (rx line)" : "received from the DUT", errors), UVM_LOW)
    endfunction
  endclass

  // Sends each item's byte on the rx line: start bit, 8 data bits LSB first, the parity bit when
  // cfg.parity is on, one stop bit, cycles_per_bit clocks per bit. The line is idle high between
  // bytes. The item's error fields change the frame (see the top of this file).
  class adr_uart_driver extends uvm_driver #(adr_uart_item);
    `uvm_component_utils(adr_uart_driver)

    adr_uart_config cfg;
    int unsigned    sent;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      if (!uvm_config_db #(adr_uart_config)::get(this, "", "cfg", cfg))
        `uvm_fatal("NOCFG", "adr_uart_config not set for the driver")
    endfunction

    task run_phase(uvm_phase phase);
      cfg.vif.rx <= 1'b1;
      forever begin
        seq_item_port.get_next_item(req);
        send(req);
        sent++;
        seq_item_port.item_done();
      end
    endtask

    task send(adr_uart_item t);
      logic [10:0] frame;
      int unsigned bits;
      if (cfg.parity == 0) begin
        frame = {1'b0, !t.bad_stop, t.data, 1'b0};
        bits  = 10;
      end else begin
        frame = {!t.bad_stop, parity_bit(cfg.parity, t.data) ^ t.bad_parity, t.data, 1'b0};
        bits  = 11;
      end
      @(posedge cfg.vif.clk);
      if (t.break_frame) begin
        cfg.vif.rx <= 1'b0;
        repeat (2 * bits * cfg.cycles_per_bit) @(posedge cfg.vif.clk);
        cfg.vif.rx <= 1'b1;
        repeat (cfg.cycles_per_bit) @(posedge cfg.vif.clk);  // one idle bit before the next byte
        return;
      end
      for (int i = 0; i < bits; i++) begin
        cfg.vif.rx <= frame[i];
        repeat (cfg.cycles_per_bit) @(posedge cfg.vif.clk);
      end
      cfg.vif.rx <= 1'b1;  // idle (already high after a good stop bit)
    endtask

    function void report_phase(uvm_phase phase);
      `uvm_info("UART", $sformatf("%0d bytes sent to the chip", sent), UVM_LOW)
    endfunction
  endclass

  // Sends the given bytes in order, each with the error fields given here (none by default).
  class adr_uart_send_seq extends uvm_sequence #(adr_uart_item);
    `uvm_object_utils(adr_uart_send_seq)
    logic [7:0] bytes [$];
    bit         bad_parity, bad_stop, break_frame;

    function new(string name = "adr_uart_send_seq");
      super.new(name);
    endfunction

    task body();
      foreach (bytes[i]) begin
        req = adr_uart_item::type_id::create("req");
        start_item(req);
        req.data        = bytes[i];
        req.bad_parity  = bad_parity;
        req.bad_stop    = bad_stop;
        req.break_frame = break_frame;
        finish_item(req);
      end
    endtask
  endclass

  // cg_uart: one sample per byte. Data class, direction, crossed; bit time against the configured
  // rate. The line format has no coverpoint yet; cg_uart_err covers the error classes of bytes
  // into the DUT (from error injection).
  `uvm_analysis_imp_decl(_uart_tx)
  `uvm_analysis_imp_decl(_uart_rx)

  class adr_uart_coverage extends uvm_component;
    `uvm_component_utils(adr_uart_coverage)

    uvm_analysis_imp_uart_tx #(adr_uart_item, adr_uart_coverage) tx_export;  // from the DUT
    uvm_analysis_imp_uart_rx #(adr_uart_item, adr_uart_coverage) rx_export;  // to the DUT
    adr_uart_config cfg;

    covergroup cg_uart with function sample(logic [7:0] data, bit to_dut, bit nominal_rate);
      option.per_instance       = 1;
      option.get_inst_coverage  = 1;  // get_inst_coverage() reports this instance only
      cp_data: coverpoint data {
        bins zero      = {8'h00};
        bins ones      = {8'hFF};
        bins printable = {[8'h20:8'h7E]};
        bins control   = {[8'h01:8'h1F], 8'h7F};
        bins others    = {[8'h80:8'hFE]};
      }
      cp_dir: coverpoint to_dut {
        bins from_dut = {1'b0};
        bins to_dut   = {1'b1};
      }
      cp_rate: coverpoint nominal_rate {
        bins configured = {1'b1};
      }
      x_dir_data: cross cp_dir, cp_data;
    endgroup

    // cg_uart_err: the error classes seen on bytes into the DUT (sampled for rx bytes only).
    covergroup cg_uart_err with function sample(bit parity_err, bit frame_err, bit is_break);
      option.per_instance      = 1;
      option.get_inst_coverage = 1;
      cp_class: coverpoint {is_break, frame_err, parity_err} {
        bins good        = {3'b000};
        bins parity      = {3'b001};
        bins framing     = {3'b010};
        bins brk         = {3'b110};
      }
    endgroup

    function new(string name, uvm_component parent);
      super.new(name, parent);
      tx_export = new("tx_export", this);
      rx_export = new("rx_export", this);
      cg_uart   = new();
      cg_uart.set_inst_name({get_full_name(), ".cg_uart"});
      cg_uart_err = new();
      cg_uart_err.set_inst_name({get_full_name(), ".cg_uart_err"});
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      if (cfg == null && !uvm_config_db #(adr_uart_config)::get(this, "", "cfg", cfg))
        `uvm_fatal("NOCFG", "adr_uart_config not set for the coverage")
    endfunction

    // The bit time in use: the interface's (kept up to date by a scoreboard), else the configured.
    function bit nominal();
      return cfg.vif.cycles_per_bit == 0 || cfg.vif.cycles_per_bit == cfg.cycles_per_bit;
    endfunction

    function void write_uart_tx(adr_uart_item t);
      cg_uart.sample(t.data, 1'b0, nominal());
    endfunction

    function void write_uart_rx(adr_uart_item t);
      cg_uart.sample(t.data, 1'b1, nominal());
      cg_uart_err.sample(t.parity_err, t.frame_err, t.frame_err && t.data == 8'h00);
    endfunction
    function void report_phase(uvm_phase phase);
      `uvm_info("COV", $sformatf("cg_uart %.1f%%, cg_uart_err %.1f%%", cg_uart.get_inst_coverage(),
                                 cg_uart_err.get_inst_coverage()), UVM_LOW)
    endfunction
  endclass

  // Passive: monitor only. Active (cfg.is_active): also a sequencer and a driver on the rx line.
  // cfg.monitor_rx adds rx_mon on the rx line.
  class adr_uart_agent extends uvm_agent;
    `uvm_component_utils(adr_uart_agent)

    adr_uart_config                 cfg;
    adr_uart_monitor                mon;
    adr_uart_monitor                rx_mon;
    uvm_sequencer #(adr_uart_item)  sqr;
    adr_uart_driver                 drv;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      if (!uvm_config_db #(adr_uart_config)::get(this, "", "cfg", cfg))
        `uvm_fatal("NOCFG", "adr_uart_config not set for the agent")
      uvm_config_db #(adr_uart_config)::set(this, "mon", "cfg", cfg);
      mon = adr_uart_monitor::type_id::create("mon", this);
      if (cfg.monitor_rx) begin
        uvm_config_db #(adr_uart_config)::set(this, "rx_mon", "cfg", cfg);
        rx_mon = adr_uart_monitor::type_id::create("rx_mon", this);
        rx_mon.rx_side = 1'b1;
      end
      if (cfg.is_active == UVM_ACTIVE) begin
        uvm_config_db #(adr_uart_config)::set(this, "drv", "cfg", cfg);
        sqr = uvm_sequencer #(adr_uart_item)::type_id::create("sqr", this);
        drv = adr_uart_driver::type_id::create("drv", this);
      end
    endfunction

    function void connect_phase(uvm_phase phase);
      if (cfg.is_active == UVM_ACTIVE) drv.seq_item_port.connect(sqr.seq_item_export);
      cfg.vif.cycles_per_bit = cfg.cycles_per_bit;  // bit time for the interface's checks
    endfunction
  endclass

endpackage
