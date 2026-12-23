/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_soc_test_pkg.sv
 Module/class Name             : adr_soc_test_pkg, adr_soc_base_test, adr_debug_test, adr_sba_test, adr_concurrent_test, adr_reset_test
 Author                        : Vijay Bogati
 Description                   : UVM SoC tests: the base test (C program, C-UVM handshake, verdict), the debug, SBA, concurrency and reset tests
***************************************************************/

// UVM bench only (a simulator with UVM 1.2). Selected with +UVM_TESTNAME (the Makefile picks it per test).
// adr_soc_base_test runs any of the C tests: the program is loaded with +sram= as in the
// Verilator bench, and the test ends when the program sends EOT or NAK on UART0, or on timeout.
// Tests that need the testbench to act extend this class and start their sequence (uvm_sequence/adr_soc_seq_pkg.sv)
// in test_body(). The Makefile maps a C test to its UVM test with UVM_TEST_<test>.
// The USB host is the USB agent's driver: usb_host() runs the SoC host sequence (the transfer
// usb.c expects) in every test; a test that sends its own USB transfers overrides usb_host().
// Loopbacks are run-time arguments (+loopback_<name>, see tb/uvm/adr_soc_tb_forces.svh), not test settings.

package adr_soc_test_pkg;

  import uvm_pkg::*;
  `include "uvm_macros.svh"
  import adr_tb_pkg::*;
  import adr_soc_env_pkg::*;
  import adr_soc_seq_pkg::*;

  class adr_soc_base_test extends uvm_test;
    `uvm_component_utils(adr_soc_base_test)

    adr_soc_env_config cfg;
    adr_soc_env        env;
    bit                timed_out;
    bit                c_sync_on;  // the program uses the C-UVM handshake (not +no_c_sync)

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      cfg = adr_soc_env_config::type_id::create("cfg");
      if (!$value$plusargs("max_cycles=%d", cfg.max_cycles)) cfg.max_cycles = DefaultMaxCycles;
      if ($test$plusargs("no_fabric_mon")) cfg.fabric_mon = 1'b0;
      if ($test$plusargs("no_cov"))        cfg.coverage   = 1'b0;
      uvm_config_db #(adr_soc_env_config)::set(this, "env", "cfg", cfg);
      env = adr_soc_env::type_id::create("env", this);
      c_sync_on = !$test$plusargs("no_c_sync");
    endfunction

    // Extended by tests that drive the testbench side; runs alongside the program.
    virtual task test_body();
    endtask

    // The USB host's part. By default the SoC host sequence: when the device connects, bus reset,
    // SOF, SETUP, OUT, then IN until the device answers, as the Verilator bench's host model does.
    // A test with its own USB transfers overrides this and starts its sequences on env.usb.sqr.
    virtual task usb_host();
      adr_soc_usb_host_seq seq = adr_soc_usb_host_seq::type_id::create("usb_host_seq");
      seq.start(env.usb.sqr);
    endtask

    // Extended by tests whose program asks the bench to act (adr_tb_request in the C test), for
    // codes below 0x10. It returns when the bench has done its part; the program is then
    // acknowledged. Codes 0x10 and up are board requests, served by env.board for every test.
    virtual task handle_request(int unsigned code);
      `uvm_error("C_SYNC", $sformatf("the program sent request %0d, which this test does not handle", code))
    endtask

    task serve_requests();
      forever begin
        adr_soc_request_t r;
        logic [31:0]      reply = '0;
        env.c_sync.requests.get(r);
        if (r.code[11:0] >= 12'h010) env.board.serve(r.code, r.arg, reply);
        else                         handle_request(r.code);
        env.c_sync.acknowledge(r.code, reply);
      end
    endtask

    task run_phase(uvm_phase phase);
      phase.raise_objection(this);
      fork
        test_body();
        serve_requests();
        usb_host();
      join_none
      fork
        wait (env.eot.done);
        begin
          do @(cfg.tb_vif.mon_cb); while (cfg.tb_vif.mon_cb.cycle < cfg.max_cycles);
          $display("\n[TB] TIMEOUT after %0d cycles", cfg.tb_vif.mon_cb.cycle);
          timed_out = 1'b1;
        end
      join_any
      disable fork;
      phase.drop_objection(this);
    endtask

    // The Makefile looks for this exact line, so a crash or a hang can never count as a pass.
    // With the handshake, the program's end-of-test word must have come and agree with the UART.
    function void report_phase(uvm_phase phase);
      uvm_report_server server = uvm_report_server::get_server();
      int errors;
      if (c_sync_on && env.eot.done) begin
        if (!env.c_sync.end_seen)
          `uvm_error("C_SYNC", "the program ended without its end-of-test word")
        else if ((env.c_sync.end_failures == 0) != env.eot.passed)
          `uvm_error("C_SYNC", "the end-of-test word and the UART result disagree")
      end
      errors = server.get_severity_count(UVM_ERROR) + server.get_severity_count(UVM_FATAL);
      if (env.eot.passed && !timed_out && errors == 0) $display("[TOP] VERDICT: PASS");
      else                                             $display("[TOP] VERDICT: FAIL");
    endfunction
  endclass

  // Test 'debug' (tb/uvm/c_tests/debug.c): the debugger sequence on the JTAG agent while the program runs.
  // The debugger must finish its steps before the program ends.
  class adr_debug_test extends adr_soc_base_test;
    `uvm_component_utils(adr_debug_test)

    adr_soc_debug_seq seq;
    bit               seq_done;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task test_body();
      seq = adr_soc_debug_seq::type_id::create("seq");
      seq.start(env.jtag.sqr);
      seq_done = !env.eot.done;
      $display("[JTAG] %0d failed", seq.failures);
    endtask

    function void report_phase(uvm_phase phase);
      if (!seq_done) `uvm_error("JTAG", "the program ended before the debugger sequence finished")
      super.report_phase(phase);
    endfunction
  endclass

  // Test 'boot_debug' (tb/uvm/c_tests/boot_debug.c, run with +boot_pins=0): the debugger starts the
  // program that waits in the boot ROM (adr_soc_boot_debug_seq), while the base test serves requests.
  class adr_boot_debug_test extends adr_soc_base_test;
    `uvm_component_utils(adr_boot_debug_test)

    adr_soc_boot_debug_seq seq;
    bit                    seq_done;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task test_body();
      seq = adr_soc_boot_debug_seq::type_id::create("seq");
      seq.start(env.jtag.sqr);
      seq_done = 1'b1;
      $display("[JTAG] %0d failed", seq.failures);
    endtask

    function void report_phase(uvm_phase phase);
      if (!seq_done) `uvm_error("JTAG", "the debugger never finished starting the program")
      super.report_phase(phase);
    endfunction
  endclass

  // Test 'sba' (tb/uvm/c_tests/sba.c): the program's request 1 runs the system bus access
  // sequence on the JTAG agent; the program then checks the results from its side.
  class adr_sba_test extends adr_soc_base_test;
    `uvm_component_utils(adr_sba_test)

    localparam int unsigned SbaRequest = 1;  // SBA_REQUEST in sba.c

    adr_soc_sba_seq seq;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task handle_request(int unsigned code);
      if (code != SbaRequest) begin
        super.handle_request(code);
        return;
      end
      seq = adr_soc_sba_seq::type_id::create("seq");
      seq.start(env.jtag.sqr);
      $display("[JTAG] %0d failed", seq.failures);
    endtask

    function void report_phase(uvm_phase phase);
      if (seq == null) `uvm_error("JTAG", "the program ended without asking for the system bus access sequence")
      super.report_phase(phase);
    endfunction
  endclass

  // Test 'concurrent' (tb/uvm/c_tests/concurrent.c): the program's request 2 starts the system bus
  // load on the JTAG agent in the background and is answered at once; the program keeps the rest
  // of the chip busy until the load writes its done word.
  class adr_concurrent_test extends adr_soc_base_test;
    `uvm_component_utils(adr_concurrent_test)

    localparam int unsigned SbaLoadStart = 2;  // CONC_SBA_START in concurrent.c
    adr_soc_sba_load_seq seq;
    bit                  seq_done;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task handle_request(int unsigned code);
      if (code != SbaLoadStart) begin
        super.handle_request(code);
        return;
      end
      seq = adr_soc_sba_load_seq::type_id::create("seq");
      fork
        begin
          seq.start(env.jtag.sqr);
          seq_done = 1'b1;
        end
      join_none
    endtask

    function void report_phase(uvm_phase phase);
      if (seq == null) `uvm_error("JTAG", "the program never started the system bus load")
      else if (!seq_done) `uvm_error("JTAG", "the program ended before the system bus load finished")
      super.report_phase(phase);
    endfunction
  endclass

  // Test 'sba_reset' (tb/uvm/c_tests/sba_reset.c, bug B21): request 1 holds a debugger system bus
  // read open (adr_soc_tb_if.sba_hold); the program then resets the SoC by software. Request 2,
  // after that reset, checks how the access ended and that a new one works.
  class adr_sba_reset_test extends adr_soc_base_test;
    `uvm_component_utils(adr_sba_reset_test)

    localparam int unsigned HoldRequest = 1, CheckRequest = 2;  // in sba_reset.c
    adr_soc_sba_reset_seq seq;
    bit held, checked;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task handle_request(int unsigned code);
      if (code != HoldRequest && code != CheckRequest) begin
        super.handle_request(code);
        return;
      end
      seq = adr_soc_sba_reset_seq::type_id::create("seq");
      if (code == HoldRequest) begin
        cfg.tb_vif.sba_hold = 1'b1;
        seq.mode = adr_soc_sba_reset_seq::Hold;
        held = 1'b1;
      end else begin
        seq.mode = adr_soc_sba_reset_seq::Check;
        checked = 1'b1;
      end
      seq.start(env.jtag.sqr);
    endtask

    function void report_phase(uvm_phase phase);
      if (!held || !checked) `uvm_error("JTAG", "the program did not ask for both sba_reset steps")
      super.report_phase(phase);
    endfunction
  endclass

  // Test 'reset_drain' (tb/uvm/c_tests/reset_drain.c): request 1 opens a debugger read that ends
  // during the drain of the reset that follows; request 2 checks how it ended; request 3 makes
  // the DDR4 port never report idle, so the next reset times out.
  class adr_reset_drain_test extends adr_soc_base_test;
    `uvm_component_utils(adr_reset_drain_test)

    adr_soc_sba_reset_seq seq;
    bit [3:1] asked;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task handle_request(int unsigned code);
      if (!(code inside {[1:3]})) begin
        super.handle_request(code);
        return;
      end
      asked[code] = 1'b1;
      if (code == 3) begin
        cfg.tb_vif.ddr_stuck = 1'b1;
        return;
      end
      seq = adr_soc_sba_reset_seq::type_id::create("seq");
      if (code == 1) cfg.tb_vif.sba_delay = 1'b1;
      seq.mode = (code == 1) ? adr_soc_sba_reset_seq::Hold : adr_soc_sba_reset_seq::CheckDone;
      seq.start(env.jtag.sqr);
    endtask

    function void report_phase(uvm_phase phase);
      if (asked != '1) `uvm_error("JTAG", "the program did not ask for all three reset_drain steps")
      super.report_phase(phase);
    endfunction
  endclass

  // Test 'reset_traffic' (tb/uvm/c_tests/reset_traffic.c): the program's request 3 is answered at
  // once; the debugger then resets the SoC while the program's traffic runs.
  class adr_reset_test extends adr_soc_base_test;
    `uvm_component_utils(adr_reset_test)

    localparam int unsigned ResetNdmRequest = 3;  // RESET_NDM_REQUEST in reset_traffic.c
    adr_soc_ndmreset_seq seq;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    task handle_request(int unsigned code);
      if (code != ResetNdmRequest) begin
        super.handle_request(code);
        return;
      end
      seq = adr_soc_ndmreset_seq::type_id::create("seq");
      fork
        seq.start(env.jtag.sqr);
      join_none
    endtask

    function void report_phase(uvm_phase phase);
      if (seq == null) `uvm_error("JTAG", "the program never asked for the debugger reset")
      super.report_phase(phase);
    endfunction
  endclass

endpackage
