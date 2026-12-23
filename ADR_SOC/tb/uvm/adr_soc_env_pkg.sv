/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_soc_env_pkg.sv
 Module/class Name             : adr_soc_env_pkg
 Author                        : Vijay Bogati
 Description                   : UVM SoC environment: pin agents, fabric AXI/APB monitors, scoreboards, coverage, end-of-test checker and C-UVM handshake
***************************************************************/

// UVM bench only (a simulator with UVM 1.2). The Verilator bench (tb/verilator/) does not use it.
//
// The C program on the CPU does the checking and reports on UART0. The end-of-test checker
// prints that text and ends the test on EOT (pass) or NAK (fail), printing the same
// "[TB] RESULT" line as the Verilator bench (each bench's counts are compared with its own baseline).
//
// Agents, one per pin group of the chip (interfaces and board wiring are in adr_soc_uvm_top):
//   uart0  passive  the program's report, read by the end-of-test checker
//   uart1  active   UART1 receive driver; passive when the run loops UART1 back (+loopback_uart1)
//   jtag   active   TRST with reset; the debugger when a test starts a sequence on jtag.sqr;
//                    the monitor checks the TAP's TDO enable
//   gpio   active   GPIO input driver; passive with both +loopback_gpio and +loopback_pwm
//   pwm    passive  PWM outputs (to GPIO inputs 0-7 with +loopback_pwm)
//   spi    slave    SPI memory on chip select 0
//   qspi   slave    QSPI memory on chip select 0
//   i2c    slave    I2C device with a one-byte register
//   otp    slave    OTP macro
//   adc    slave    analog input levels for the ADC comparator
//   eth    active   Ethernet frames out, SerDes receive driver; passive with +loopback_eth
//   usb    active   USB host driver and packet monitor; the base test runs the host sequence
// Loopbacks are chosen per run with +loopback_<name> (uart1, gpio, pwm, eth, all);
// adr_soc_tb_forces.svh (included in the top) makes the connections, and the environment reads
// the same arguments.
// Fabric monitors (step 3): an AXI4 monitor on each initiator and target port of the crossbar,
// and an APB monitor on each APB slot. They check the bus protocol and count transactions; their
// summary is printed at the end.
//
// Scoreboards (adr_soc_sb_pkg.sv): UART0, UART1, SPI, QSPI and I2C, each fed by its APB slot
// monitor and its pin monitors. They need the APB monitors, so +no_fabric_mon leaves them out.
// UART1's bytes into the chip come from its rx monitor, or from its tx monitor when the run loops
// UART1 back.
// Functional coverage: cg_uart (UART0, UART1), cg_spi (SPI, QSPI), cg_i2c, from the agents'
// coverage components; +no_cov leaves them out. Each prints its coverage at the end.
//
// C-UVM handshake: the program writes tagged words to system control SCRATCH0 (see adr_lib.h in
// tb/common/c_lib). adr_soc_c_sync watches the system control APB slot, records the end-of-test
// word and checkpoints, and passes requests to the test, which answers by writing SCRATCH1
// through the HDL backdoor.
//
// The slaves use the same settings as the Verilator bench's models (from adr_tb_pkg). The SPI and
// I2C slaves are protocol devices timed by SCLK and SCL, the OTP slave uses the macro port clock.

package adr_soc_env_pkg;

  import uvm_pkg::*;
  `include "uvm_macros.svh"
  import adr_tb_pkg::*;
  import adr_uart_agent_pkg::*;
  import adr_jtag_agent_pkg::*;
  import adr_gpio_agent_pkg::*;
  import adr_pwm_agent_pkg::*;
  import adr_spi_agent_pkg::*;
  import adr_i2c_agent_pkg::*;
  import adr_otp_agent_pkg::*;
  import adr_adc_agent_pkg::*;
  import adr_eth_agent_pkg::*;
  import adr_usb_agent_pkg::*;
  import adr_axi_monitor_pkg::*;
  import adr_apb_monitor_pkg::*;
  import adr_soc_sb_pkg::*;

  // Monitored crossbar ports; adr_soc_probes sets their interfaces as "axi_<name>_vif".
  localparam int unsigned NumAxiPorts = 9;
  localparam string AxiPortNames [NumAxiPorts] = '{
    "cpu", "debug_init", "dma", "eth",                // initiators
    "rom", "sram", "ddr", "clint", "debug_tgt"        // targets
  };

  // APB slots, in slot order (adr_soc_pkg); adr_soc_probes sets their interfaces as "apb_vif_<n>".
  localparam int unsigned NumApbSlots = adr_soc_pkg::NumApbSlots;
  localparam string ApbSlotNames [NumApbSlots] = '{
    "uart0", "uart1", "gpio", "timer", "plic", "spi", "qspi", "i2c", "pwm", "wdt", "aes",
    "busmon", "sys", "dma", "mux", "adc", "otp", "aon", "eth", "usb", "ddr"
  };

  class adr_soc_env_config extends uvm_object;
    `uvm_object_utils(adr_soc_env_config)

    longint max_cycles = DefaultMaxCycles;

    // Loopbacks of this run (+loopback_<name>), filled by the environment.
    // With one off, that pin group's agent is active and its driver feeds the chip.
    bit loopback_uart1;
    bit loopback_gpio;  // GPIO pins 0-7 to inputs 8-15
    bit loopback_pwm;   // PWM outputs to GPIO inputs 0-7
    bit loopback_eth;

    // Fabric monitors, on by default. +no_fabric_mon (base test) clears it: the AXI monitors and
    // the APB monitors are then left out, apart from the system control slot's, which carries the
    // C-UVM handshake. This makes long regressions faster but skips the bus protocol checks.
    bit fabric_mon = 1'b1;

    // Functional coverage components, on by default; +no_cov (base test) clears it.
    bit coverage = 1'b1;

    // Filled by the environment from the interfaces set by the top module and adr_soc_probes.
    virtual adr_soc_tb_if     tb_vif;     // time base: clocks since reset
    virtual adr_uart_if       uart0_vif, uart1_vif;
    virtual adr_jtag_if       jtag_vif;
    virtual adr_gpio_if       gpio_vif;
    virtual adr_pwm_if        pwm_vif;
    virtual adr_spi_if        spi_vif, qspi_vif;
    virtual adr_i2c_if        i2c_vif;
    virtual adr_otp_if        otp_vif;
    virtual adr_adc_if        adc_vif;
    virtual adr_eth_serdes_if eth_vif;
    virtual adr_usb_if        usb_vif;

    function new(string name = "adr_soc_env_config");
      super.new(name);
    endfunction
  endclass

  // Prints UART0 and decides the result from the program's last character. The cycle count comes
  // from the bench's time base (adr_soc_tb_if). write() runs in the UART monitor's process on the
  // rising edge where the byte is decoded. It reads the count through the clocking block, i.e. as
  // sampled just before that edge: the count the clocked logic sees on that edge, the same count
  // the Verilator bench prints. (A direct read of tb_vif.cycle can already see that edge's update.)
  class adr_soc_eot extends uvm_subscriber #(adr_uart_item);
    `uvm_component_utils(adr_soc_eot)

    virtual adr_soc_tb_if tb_vif;
    bit                   done;
    bit                   passed;
    longint               end_cycle;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void write(adr_uart_item t);
      longint cycle = tb_vif.mon_cb.cycle;
      if (done) return;
      if (t.data == EndPass) begin
        $display("\n[TB] RESULT: PASS (%0d cycles)", cycle);
        passed    = 1'b1;
        done      = 1'b1;
        end_cycle = cycle;
      end else if (t.data == EndFail) begin
        $display("\n[TB] RESULT: FAIL (%0d cycles)", cycle);
        done      = 1'b1;
        end_cycle = cycle;
      end else begin
        $write("%c", t.data);
        $fflush();
      end
    endfunction
  endclass

  // One program request: its code (bits 15:0 of the request word) and the 32-bit argument the
  // program wrote to SCRATCH1 just before it.
  typedef struct {
    logic [15:0] code;
    logic [31:0] arg;
  } adr_soc_request_t;

  // The C-UVM handshake, on the system control slot. Words written to SCRATCH0 (offset 0x10):
  // bits 31:24 0xC5, bits 23:16 the event, bits 15:0 its argument. A request's 32-bit argument
  // is the program's last write to SCRATCH1 (offset 0x14) before it.
  class adr_soc_c_sync extends uvm_subscriber #(adr_apb_item);
    `uvm_component_utils(adr_soc_c_sync)

    localparam logic [7:0] Tag = 8'hC5;
    localparam logic [7:0] EventEnd = 8'd1, EventCheckpoint = 8'd2, EventRequest = 8'd3;

    string                  ack_path;      // HDL path of SCRATCH1, set by adr_soc_probes
    string                  reply_path;    // HDL path of SCRATCH0 (from ack_path)
    bit                     end_seen;
    int unsigned            end_failures;  // failed checks, as the program counted them
    int unsigned            checkpoints;
    logic [31:0]            arg;           // last program write to SCRATCH1
    mailbox #(adr_soc_request_t) requests = new();

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void write(adr_apb_item t);
      logic [31:0] word = t.data;
      if (t.write && t.addr[11:0] == 12'h014) arg = word;
      if (!t.write || t.addr[11:0] != 12'h010 || word[31:24] != Tag) return;
      case (word[23:16])
        EventEnd: begin
          end_seen     = 1'b1;
          end_failures = word[15:0];
          `uvm_info("C_SYNC", $sformatf("program finished with %0d failed checks", end_failures), UVM_LOW)
        end
        EventCheckpoint: begin
          checkpoints++;
          `uvm_info("C_SYNC", $sformatf("program checkpoint %0d", word[15:0]), UVM_MEDIUM)
        end
        EventRequest: begin
          adr_soc_request_t r;
          r.code = word[15:0];
          r.arg  = arg;
          `uvm_info("C_SYNC", $sformatf("program request %h, argument %h", r.code, r.arg), UVM_HIGH)
          void'(requests.try_put(r));
        end
        default: `uvm_error("C_SYNC", $sformatf("unknown handshake word %h", word))
      endcase
    endfunction

    // Tells the program its request is done: the reply goes into SCRATCH0, then the request word
    // into SCRATCH1, which the program waits for before it reads the reply.
    function void acknowledge(int unsigned code, logic [31:0] reply = '0);
      uvm_hdl_data_t word = {Tag, EventRequest, code[15:0]};
      if (reply_path == "") reply_path = {ack_path.substr(0, ack_path.len() - 4), "[0]"};
      if (!uvm_hdl_deposit(reply_path, reply))
        `uvm_error("C_SYNC", {"could not write the reply into ", reply_path})
      if (!uvm_hdl_deposit(ack_path, word))
        `uvm_error("C_SYNC", {"could not write the acknowledge into ", ack_path})
    endfunction
  endclass

  // Bench print from C (tb_print in tb/common/c_lib/adr_lib.c), on the UART0 slot: characters
  // written to UART0's scratch offset 0x1C, which the UART ignores, ended by a 0. Each finished
  // line is printed as "C PRINT: <message>". Needs the APB monitors (not with +no_fabric_mon).
  class adr_soc_c_print extends uvm_subscriber #(adr_apb_item);
    `uvm_component_utils(adr_soc_c_print)

    localparam int unsigned MaxLength = 128;
    string       line;
    int unsigned lines;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void write(adr_apb_item t);
      if (!t.write || t.error || t.addr[11:0] != 12'h01C) return;
      if (t.data[7:0] == 8'h00) begin
        `uvm_info("C_PRINT", line, UVM_LOW)
        lines++;
        line = "";
      end else if (line.len() < MaxLength) begin
        line = {line, string'(t.data[7:0])};
      end
    endfunction
  endclass

  // The board's devices, played by the VIP when a loopback is off (review H6). The program asks
  // for them through the handshake (board_req in tb/common/c_lib/adr_lib.h); request codes 0x10
  // and up, with the program's loopback set in bits 15:12 of the code. serve() returns the reply.
  //   0x10 UART1_SEND  the UART1 agent sends byte arg[7:0] to the chip; replies when it is sent
  //   0x11 UART1_SEEN  bytes the UART1 monitor has seen the chip send
  //   0x13 UART1_BIT_TIME the UART1 agent and scoreboard use arg clocks per bit from now on
  //                    (16 x the divisor the program sets); replies with it
  //   0x20 GPIO_DRIVE  GPIO inputs 15-0 (where nothing loops back) = arg[15:0]
  //   0x21 GPIO_SAMPLE bits 15:0 pads driven high (out & dir); bits 23:16 pads 0-7 that changed
  //                    since the last sample
  //   0x30 PWM_LEVEL   bits 7:0 PWM outputs now; bits 15:8 outputs that rose since the last one
  //   0x31 PWM_MEASURE the next full period on channel arg: high time in parts per 1000, or
  //                    0xFFFF if none comes within MeasureWait clocks
  //   0x40 ETH_SEND    the Ethernet driver sends a frame of arg[19:8] bytes, byte i = arg[7:0] + 7i
  //   0x41 ETH_LAST_TX frame number arg[31:20] (from 1) sent by the chip, once it has come:
  //                    bit 0 it came, bit 1 FCS good, bit 2 bytes are the pattern (seed arg[7:0],
  //                    arg[19:8] bytes) then zeros, bits 31:16 its length without the FCS
  `uvm_analysis_imp_decl(_board_uart1)
  `uvm_analysis_imp_decl(_board_pwm)
  `uvm_analysis_imp_decl(_board_eth)

  class adr_soc_board extends uvm_component;
    `uvm_component_utils(adr_soc_board)

    localparam int unsigned MeasureWait = 200_000;  // clocks
    localparam logic [11:0] Uart1Send = 12'h010, Uart1Seen = 12'h011, Uart1SendErr = 12'h012,
                            GpioDrive = 12'h020, GpioSample = 12'h021, PwmLevel = 12'h030,
                            PwmMeasure = 12'h031, EthSend = 12'h040, EthLastTx = 12'h041,
                            EthSendErr = 12'h042, Uart1BitTime = 12'h013;

    uvm_analysis_imp_board_uart1 #(adr_uart_item, adr_soc_board) uart1_export;
    uvm_analysis_imp_board_pwm   #(adr_pwm_item,  adr_soc_board) pwm_export;
    uvm_analysis_imp_board_eth   #(adr_eth_item,  adr_soc_board) eth_export;

    adr_soc_env_config cfg;
    adr_uart_agent     uart1;
    adr_uart_sb        uart1_sb;         // null when the scoreboard is not built
    adr_gpio_agent     gpio;
    adr_eth_agent      eth;

    int unsigned uart1_bytes;            // bytes the chip sent on UART1
    int unsigned pwm_periods [8];        // full periods measured per channel
    adr_pwm_item pwm_last [8];
    logic [7:0]  pwm_rose;               // since the last PWM_LEVEL
    logic [7:0]  pads_changed;           // pads 0-7, since the last GPIO_SAMPLE
    adr_eth_item eth_frames [$];         // frames the chip sent, in order
    int unsigned requests;

    function new(string name, uvm_component parent);
      super.new(name, parent);
      uart1_export = new("uart1_export", this);
      pwm_export   = new("pwm_export", this);
      eth_export   = new("eth_export", this);
    endfunction

    function void write_board_uart1(adr_uart_item t);
      uart1_bytes++;
    endfunction

    function void write_board_pwm(adr_pwm_item t);
      pwm_last[t.channel] = t;
      pwm_periods[t.channel]++;
    endfunction

    function void write_board_eth(adr_eth_item t);
      eth_frames.push_back(t);
    endfunction

    // Pads driven high: 1 only where both out and dir are 1 (X counts as 0).
    function logic [15:0] pads();
      logic [15:0] p;
      for (int i = 0; i < 16; i++) p[i] = (cfg.gpio_vif.out[i] === 1'b1) && (cfg.gpio_vif.dir[i] === 1'b1);
      return p;
    endfunction

    // Pad changes and PWM rises between requests.
    task run_phase(uvm_phase phase);
      logic [7:0] last_pads = '0, last_pwm = '0;
      pads_changed = '0;
      pwm_rose     = '0;
      forever begin
        logic [7:0] p, w;
        @(cfg.gpio_vif.out or cfg.gpio_vif.dir or cfg.pwm_vif.pwm);
        #0;
        p = pads()[7:0];
        for (int i = 0; i < 8; i++) w[i] = cfg.pwm_vif.pwm[i] === 1'b1;
        pads_changed |= p ^ last_pads;
        pwm_rose     |= w & ~last_pwm;
        last_pads = p;
        last_pwm  = w;
      end
    endtask

    task wait_clocks(int unsigned n);
      repeat (n) @(cfg.tb_vif.mon_cb);
    endtask

    // The program's loopback set must be the bench's, or the program and the board disagree.
    function void check_loopbacks(logic [3:0] program_set);
      logic [3:0] bench_set = {cfg.loopback_eth, cfg.loopback_pwm, cfg.loopback_gpio, cfg.loopback_uart1};
      if (program_set !== bench_set)
        `uvm_fatal("BOARD", $sformatf({"the program was built for loopbacks %b (eth pwm gpio uart1) but the bench ",
                                       "has %b: build and run with the same LOOPBACK"}, program_set, bench_set))
    endfunction

    task serve(logic [15:0] code, logic [31:0] arg, output logic [31:0] reply);
      reply = '0;
      requests++;
      check_loopbacks(code[15:12]);
      case (code[11:0])
        Uart1Send: begin
          adr_uart_send_seq seq = adr_uart_send_seq::type_id::create("uart1_send");
          seq.bytes.push_back(arg[7:0]);
          seq.start(uart1.sqr);
        end
        Uart1SendErr: begin  // arg: byte, error kind 9:8 (1 parity, 2 framing, 3 break), parity 11:10
          adr_uart_send_seq seq = adr_uart_send_seq::type_id::create("uart1_send_err");
          seq.bytes.push_back(arg[7:0]);
          seq.bad_parity  = arg[9:8] == 2'd1;
          seq.bad_stop    = arg[9:8] == 2'd2;
          seq.break_frame = arg[9:8] == 2'd3;
          uart1.cfg.parity = arg[11:10];   // the driver and the monitors use it for this byte
          seq.start(uart1.sqr);
          wait_clocks(uart1.cfg.cycles_per_bit);  // past the monitor's stop bit check
          uart1.cfg.parity = 0;
        end
        Uart1BitTime: begin
          if (arg < 32'd8 || arg > 32'd1_048_560)
            `uvm_error("BOARD", $sformatf("UART1_BIT_TIME %0d clocks per bit is out of range", arg))
          else begin
            uart1.cfg.cycles_per_bit = arg;
            if (uart1_sb != null) uart1_sb.monitor_cycles_per_bit = arg;
            reply = arg;
          end
        end
        Uart1Seen: begin
          wait_clocks(2 * uart1.cfg.cycles_per_bit);  // the monitor reports a byte after its stop bit
          reply = uart1_bytes;
        end
        GpioDrive: begin
          adr_gpio_drive_seq seq = adr_gpio_drive_seq::type_id::create("gpio_drive");
          seq.in = arg[15:0];
          seq.start(gpio.sqr);
        end
        GpioSample: begin
          reply = {8'h0, pads_changed, pads()};
          pads_changed = '0;
        end
        PwmLevel: begin
          for (int i = 0; i < 8; i++) reply[i] = cfg.pwm_vif.pwm[i] === 1'b1;
          reply[15:8] = pwm_rose;
          pwm_rose = '0;
        end
        PwmMeasure: begin
          int unsigned ch = arg[2:0];
          int unsigned start = pwm_periods[ch];
          reply = 32'hFFFF;
          // The outer fork keeps 'disable fork' to these two waits: without it, it would also kill
          // every other process the caller forked, such as a test's background debugger sequence.
          fork begin
            fork
              wait (pwm_periods[ch] != start);
              wait_clocks(MeasureWait);
            join_any
            disable fork;
          end join
          if (pwm_periods[ch] != start && pwm_last[ch].period > 0)
            reply = int'(pwm_last[ch].high * 1000.0 / pwm_last[ch].period + 0.5);
        end
        EthSend: begin
          adr_eth_frame_seq seq = adr_eth_frame_seq::type_id::create("eth_send");
          for (int i = 0; i < int'(arg[19:8]); i++) seq.bytes.push_back(arg[7:0] + 8'(7 * i));
          seq.start(eth.sqr);
        end
        EthSendErr: begin  // arg: seed, length 19:8, error kind 23:20 (adr_lib.h ETH_ERR_*)
          adr_eth_frame_seq seq = adr_eth_frame_seq::type_id::create("eth_send_err");
          case (arg[23:20])
            4'd1: begin
              seq.bad_fcs = 1'b1;
              eth.cfg.bad_fcs_expected++;
            end
            4'd2: begin  // the monitor loses the block's 8 bytes, so it also sees a bad FCS
              seq.bad_sync_in_frame = 1'b1;
              eth.cfg.bad_sync_expected++;
              eth.cfg.bad_fcs_expected++;
            end
            4'd3: begin
              seq.bad_sync_blocks = arg[19:8];
              eth.cfg.bad_sync_expected += arg[19:8];
            end
            4'd4: begin
              seq.no_pad = 1'b1;
              eth.cfg.runt_expected++;
            end
            4'd5: begin  // as kind 2, on data block 3, inside the frame
              seq.bad_sync_in_frame = 1'b1;
              seq.bad_sync_block    = 3;
              eth.cfg.bad_sync_expected++;
              eth.cfg.bad_fcs_expected++;
            end
            default: `uvm_error("BOARD", $sformatf("unknown Ethernet error kind %0d", arg[23:20]))
          endcase
          if (arg[23:20] != 4'd3)
            for (int i = 0; i < int'(arg[19:8]); i++) seq.bytes.push_back(arg[7:0] + 8'(7 * i));
          seq.start(eth.sqr);
        end
        EthLastTx: begin
          int unsigned n = arg[31:20];
          fork begin  // isolates 'disable fork', as in PwmMeasure
            fork
              wait (eth_frames.size() >= n);
              wait_clocks(MeasureWait);
            join_any
            disable fork;
          end join
          if (n != 0 && eth_frames.size() >= n) begin
            adr_eth_item fr = eth_frames[n - 1];
            int unsigned len = fr.bytes.size() - 4;
            bit data_ok = 1'b1;
            for (int i = 0; i < int'(len); i++)
              if (fr.bytes[i] !== (i < int'(arg[19:8]) ? arg[7:0] + 8'(7 * i) : 8'h00)) data_ok = 1'b0;
            reply = {16'(len), 13'h0, data_ok, fr.fcs_ok, 1'b1};
          end
        end
        default: `uvm_error("BOARD", $sformatf("unknown board request %h", code))
      endcase
      `uvm_info("BOARD", $sformatf("request %h argument %h reply %h", code, arg, reply), UVM_HIGH)
    endtask

    function void report_phase(uvm_phase phase);
      if (requests != 0) `uvm_info("BOARD", $sformatf("%0d board requests served", requests), UVM_LOW)
    endfunction
  endclass

  `define ADR_GET_VIF(TYPE, NAME) \
    if (!uvm_config_db #(virtual TYPE)::get(this, "", `"NAME`", cfg.NAME)) \
      `uvm_fatal("NOVIF", `"NAME not set by the top module`")

  class adr_soc_env extends uvm_env;
    `uvm_component_utils(adr_soc_env)

    adr_soc_env_config cfg;
    adr_soc_eot        eot;
    adr_uart_agent     uart0, uart1;
    adr_jtag_agent     jtag;
    adr_gpio_agent     gpio;
    adr_pwm_agent      pwm;
    adr_spi_agent      spi, qspi;
    adr_i2c_agent      i2c;
    adr_otp_agent      otp;
    adr_adc_agent      adc;
    adr_eth_agent      eth;
    adr_usb_agent      usb;
    adr_axi_agent      axi [NumAxiPorts];
    adr_apb_agent      apb [NumApbSlots];
    adr_soc_c_sync     c_sync;
    adr_soc_board      board;
    adr_soc_c_print    c_print;
    adr_uart_sb        uart0_sb, uart1_sb;
    adr_spi_sb         spi_sb, qspi_sb;
    adr_i2c_sb         i2c_sb;
    adr_uart_coverage  uart0_cov, uart1_cov;
    adr_spi_coverage   spi_cov, qspi_cov;
    adr_i2c_coverage   i2c_cov;

    function new(string name, uvm_component parent);
      super.new(name, parent);
    endfunction

    function void build_phase(uvm_phase phase);
      super.build_phase(phase);
      if (!uvm_config_db #(adr_soc_env_config)::get(this, "", "cfg", cfg))
        `uvm_fatal("NOCFG", "adr_soc_env_config not set")
      get_interfaces();
      read_loopbacks();
      eot = adr_soc_eot::type_id::create("eot", this);
      eot.tb_vif = cfg.tb_vif;
      build_serial_agents();
      build_memory_slaves();
      build_other_agents();
      build_fabric_monitors();
      build_scoreboards();
      build_coverage();
      c_sync = adr_soc_c_sync::type_id::create("c_sync", this);
      board  = adr_soc_board::type_id::create("board", this);
      board.cfg = cfg;
      if (apb[adr_soc_pkg::SlotUart0] != null) c_print = adr_soc_c_print::type_id::create("c_print", this);
      else `uvm_info("C_PRINT", "C prints off: they need the UART0 APB monitor (off with +no_fabric_mon)", UVM_LOW)
      if (!uvm_config_db #(string)::get(this, "", "c_sync_ack_path", c_sync.ack_path))
        `uvm_fatal("NOCFG", "c_sync_ack_path not set by adr_soc_probes")
    endfunction

    function void get_interfaces();
      `ADR_GET_VIF(adr_soc_tb_if, tb_vif)
      `ADR_GET_VIF(adr_uart_if, uart0_vif)
      `ADR_GET_VIF(adr_uart_if, uart1_vif)
      `ADR_GET_VIF(adr_jtag_if, jtag_vif)
      `ADR_GET_VIF(adr_gpio_if, gpio_vif)
      `ADR_GET_VIF(adr_pwm_if, pwm_vif)
      `ADR_GET_VIF(adr_spi_if, spi_vif)
      `ADR_GET_VIF(adr_spi_if, qspi_vif)
      `ADR_GET_VIF(adr_i2c_if, i2c_vif)
      `ADR_GET_VIF(adr_otp_if, otp_vif)
      `ADR_GET_VIF(adr_adc_if, adc_vif)
      `ADR_GET_VIF(adr_eth_serdes_if, eth_vif)
      `ADR_GET_VIF(adr_usb_if, usb_vif)
    endfunction

    static function string on_off(bit on, string driver);
      string s;
      if (on) s = "on";
      else    s = {"off (", driver, " driver)"};
      return s;
    endfunction

    // Reads the run's loopbacks: the same +loopback_<name> arguments as adr_soc_tb_forces.svh.
    // Any other +loopback_<name>, e.g. a typo, stops the run: it would otherwise be ignored and
    // the test would run without the loopback it expects.
    function void read_loopbacks();
      bit    all = $test$plusargs("loopback_all");
      string old_arg;
      string args[$];
      if ($value$plusargs("no_loopback=%s", old_arg) || $value$plusargs("loopback=%s", old_arg))
        `uvm_fatal("ARGS", "use +loopback_uart1, +loopback_gpio, +loopback_pwm, +loopback_eth or +loopback_none; loopbacks are off by default")
      uvm_cmdline_processor::get_inst().get_plusargs(args);
      foreach (args[i]) begin
        string name;
        if (args[i].len() <= 10 || args[i].substr(0, 9) != "+loopback_") continue;
        name = args[i].substr(10, args[i].len() - 1);
        if (!(name inside {"uart1", "gpio", "pwm", "eth", "none", "all"}))
          `uvm_fatal("ARGS", {"unknown loopback argument ", args[i],
                              " (use +loopback_uart1, +loopback_gpio, +loopback_pwm, +loopback_eth or +loopback_none)"})
      end
      cfg.loopback_uart1 = all || $test$plusargs("loopback_uart1");
      cfg.loopback_gpio  = all || $test$plusargs("loopback_gpio");
      cfg.loopback_pwm   = all || $test$plusargs("loopback_pwm");
      cfg.loopback_eth   = all || $test$plusargs("loopback_eth");
      `uvm_info("BOARD", {"loopbacks: uart1 ", on_off(cfg.loopback_uart1, "UART1"),
                          ", gpio ", on_off(cfg.loopback_gpio, "GPIO"),
                          ", pwm ",  on_off(cfg.loopback_pwm, "GPIO"),
                          ", eth ",  on_off(cfg.loopback_eth, "Ethernet")}, UVM_LOW)
    endfunction

    // UART0, UART1 and JTAG.
    function void build_serial_agents();
      adr_uart_config uart0_cfg = adr_uart_config::type_id::create("uart0_cfg");
      adr_uart_config uart1_cfg = adr_uart_config::type_id::create("uart1_cfg");
      adr_jtag_config jtag_cfg  = adr_jtag_config::type_id::create("jtag_cfg");

      uart0_cfg.vif            = cfg.uart0_vif;
      uart0_cfg.cycles_per_bit = UartCyclesPerBit;
      uvm_config_db #(adr_uart_config)::set(this, "uart0", "cfg", uart0_cfg);
      uart0 = adr_uart_agent::type_id::create("uart0", this);

      uart1_cfg.vif            = cfg.uart1_vif;
      uart1_cfg.cycles_per_bit = UartCyclesPerBit;  // the tests set UART1 to the UART0 rate
      uart1_cfg.is_active      = cfg.loopback_uart1 ? UVM_PASSIVE : UVM_ACTIVE;
      uart1_cfg.monitor_rx     = !cfg.loopback_uart1;  // looped back, rx is tx: mon sees it
      uvm_config_db #(adr_uart_config)::set(this, "uart1", "cfg", uart1_cfg);
      uart1 = adr_uart_agent::type_id::create("uart1", this);

      jtag_cfg.vif             = cfg.jtag_vif;
      jtag_cfg.tck_half_cycles = TckHalfCycles;
      jtag_cfg.reset_tcks      = TapResetTcks;
      jtag_cfg.ir_bits         = $bits(IrIdcode);
      jtag_cfg.reset_ir        = 32'(IrIdcode);
      jtag_cfg.trst_state      = TapRunTestIdle;  // the chip's TAP (dmi_jtag_tap) resets to Run-Test/Idle
      uvm_config_db #(adr_jtag_config)::set(this, "jtag", "cfg", jtag_cfg);
      jtag = adr_jtag_agent::type_id::create("jtag", this);
    endfunction

    // The slaves that replace the Verilator bench's memory-type device models.
    function void build_memory_slaves();
      adr_spi_config spi_cfg  = adr_spi_config::type_id::create("spi_cfg");
      adr_spi_config qspi_cfg = adr_spi_config::type_id::create("qspi_cfg");
      adr_i2c_config i2c_cfg  = adr_i2c_config::type_id::create("i2c_cfg");
      adr_otp_config otp_cfg  = adr_otp_config::type_id::create("otp_cfg");
      adr_adc_config adc_cfg  = adr_adc_config::type_id::create("adc_cfg");

      spi_cfg.vif       = cfg.spi_vif;
      spi_cfg.device_id = SpiDeviceId;
      spi_cfg.single_line = 1'b1;  // SPI master: one data line each way (SPI-A06)
      uvm_config_db #(adr_spi_config)::set(this, "spi", "cfg", spi_cfg);
      spi = adr_spi_agent::type_id::create("spi", this);

      qspi_cfg.vif       = cfg.qspi_vif;
      qspi_cfg.device_id = QspiDeviceId;
      uvm_config_db #(adr_spi_config)::set(this, "qspi", "cfg", qspi_cfg);
      qspi = adr_spi_agent::type_id::create("qspi", this);

      i2c_cfg.vif         = cfg.i2c_vif;
      i2c_cfg.device_addr = I2cDeviceAddr;
      // +i2c_stretch_ns=<n>: the I2C slave stretches SCL by n ns once per byte (default 0: never)
      void'($value$plusargs("i2c_stretch_ns=%d", i2c_cfg.stretch_ns));
      void'($value$plusargs("i2c_nack_byte=%d", i2c_cfg.nack_byte));
      if (i2c_cfg.stretch_ns != 0)
        `uvm_info("I2C", $sformatf("slave clock stretching: %0d ns per byte", i2c_cfg.stretch_ns), UVM_LOW)
      uvm_config_db #(adr_i2c_config)::set(this, "i2c", "cfg", i2c_cfg);
      i2c = adr_i2c_agent::type_id::create("i2c", this);

      otp_cfg.vif = cfg.otp_vif;
      uvm_config_db #(adr_otp_config)::set(this, "otp", "cfg", otp_cfg);
      otp = adr_otp_agent::type_id::create("otp", this);

      adc_cfg.vif      = cfg.adc_vif;
      adc_cfg.level[0] = AdcLevelCh0;
      adc_cfg.level[1] = AdcLevelCh1;
      uvm_config_db #(adr_adc_config)::set(this, "adc", "cfg", adc_cfg);
      adc = adr_adc_agent::type_id::create("adc", this);
    endfunction

    // Monitors on GPIO, PWM, Ethernet and USB; GPIO and Ethernet also drive when their loopback is
    // off; USB always has its host driver.
    function void build_other_agents();
      adr_gpio_config gpio_cfg = adr_gpio_config::type_id::create("gpio_cfg");
      adr_pwm_config  pwm_cfg  = adr_pwm_config::type_id::create("pwm_cfg");
      adr_eth_config  eth_cfg  = adr_eth_config::type_id::create("eth_cfg");
      adr_usb_config  usb_cfg  = adr_usb_config::type_id::create("usb_cfg");

      gpio_cfg.vif       = cfg.gpio_vif;
      gpio_cfg.is_active = (cfg.loopback_gpio && cfg.loopback_pwm) ? UVM_PASSIVE : UVM_ACTIVE;
      uvm_config_db #(adr_gpio_config)::set(this, "gpio", "cfg", gpio_cfg);
      gpio = adr_gpio_agent::type_id::create("gpio", this);

      pwm_cfg.vif = cfg.pwm_vif;
      uvm_config_db #(adr_pwm_config)::set(this, "pwm", "cfg", pwm_cfg);
      pwm = adr_pwm_agent::type_id::create("pwm", this);

      eth_cfg.vif       = cfg.eth_vif;
      eth_cfg.is_active = cfg.loopback_eth ? UVM_PASSIVE : UVM_ACTIVE;
      uvm_config_db #(adr_eth_config)::set(this, "eth", "cfg", eth_cfg);
      eth = adr_eth_agent::type_id::create("eth", this);

      usb_cfg.vif       = cfg.usb_vif;
      usb_cfg.is_active = UVM_ACTIVE;
      uvm_config_db #(adr_usb_config)::set(this, "usb", "cfg", usb_cfg);
      usb = adr_usb_agent::type_id::create("usb", this);
    endfunction

    // One AXI monitor per crossbar port and one APB monitor per slot. With cfg.fabric_mon clear,
    // only the system control slot's APB monitor (the C-UVM handshake).
    function void build_fabric_monitors();
      if (!cfg.fabric_mon)
        `uvm_info("FABRIC", "fabric monitors off (+no_fabric_mon); only the system control APB monitor is kept", UVM_LOW)
      if (cfg.fabric_mon) foreach (AxiPortNames[i]) begin
        adr_axi_config axi_cfg = adr_axi_config::type_id::create({"axi_", AxiPortNames[i], "_cfg"});
        axi_cfg.port_name = {"axi_", AxiPortNames[i]};
        if (!uvm_config_db #(virtual adr_axi_if)::get(this, "", {axi_cfg.port_name, "_vif"}, axi_cfg.vif))
          `uvm_fatal("NOVIF", {axi_cfg.port_name, "_vif not set by adr_soc_probes"})
        uvm_config_db #(adr_axi_config)::set(this, axi_cfg.port_name, "cfg", axi_cfg);
        axi[i] = adr_axi_agent::type_id::create(axi_cfg.port_name, this);
      end
      foreach (ApbSlotNames[i]) begin
        adr_apb_config apb_cfg;
        if (!cfg.fabric_mon && i != adr_soc_pkg::SlotSys) continue;
        apb_cfg = adr_apb_config::type_id::create({"apb_", ApbSlotNames[i], "_cfg"});
        apb_cfg.slot_name = {"apb_", ApbSlotNames[i]};
        if (!uvm_config_db #(virtual adr_apb_if)::get(this, "", $sformatf("apb_vif_%0d", i), apb_cfg.vif))
          `uvm_fatal("NOVIF", $sformatf("apb_vif_%0d not set by adr_soc_probes", i))
        uvm_config_db #(adr_apb_config)::set(this, apb_cfg.slot_name, "cfg", apb_cfg);
        apb[i] = adr_apb_agent::type_id::create(apb_cfg.slot_name, this);
      end
    endfunction

    // UART0, UART1, SPI, QSPI and I2C scoreboards, when the APB monitors exist.
    function void build_scoreboards();
      if (!cfg.fabric_mon) begin
        `uvm_info("SB", "scoreboards off (they need the APB monitors, off with +no_fabric_mon)", UVM_LOW)
        return;
      end
      uart0_sb = adr_uart_sb::type_id::create("uart0_sb", this);
      uart0_sb.tag = "UART0_SB";
      uart0_sb.monitor_cycles_per_bit = UartCyclesPerBit;
      uart0_sb.vif = cfg.uart0_vif;
      uart1_sb = adr_uart_sb::type_id::create("uart1_sb", this);
      uart1_sb.tag = "UART1_SB";
      uart1_sb.monitor_cycles_per_bit = UartCyclesPerBit;
      uart1_sb.vif = cfg.uart1_vif;
      spi_sb  = adr_spi_sb::type_id::create("spi_sb", this);
      spi_sb.tag = "SPI_SB";
      qspi_sb = adr_spi_sb::type_id::create("qspi_sb", this);
      qspi_sb.tag = "QSPI_SB";
      i2c_sb  = adr_i2c_sb::type_id::create("i2c_sb", this);
      i2c_sb.vif = cfg.i2c_vif;
    endfunction

    // cg_uart, cg_spi and cg_i2c, unless +no_cov.
    // The agents' configuration objects come from the config_db entries set for the agents above
    // (the agents' own build_phase has not run yet).
    function void build_coverage();
      adr_uart_config uart_cfg;
      adr_i2c_config  i2c_cfg;
      if (!cfg.coverage) begin
        `uvm_info("COV", "functional coverage off (+no_cov)", UVM_LOW)
        return;
      end
      uart0_cov = adr_uart_coverage::type_id::create("uart0_cov", this);
      if (!uvm_config_db #(adr_uart_config)::get(this, "uart0", "cfg", uart_cfg)) `uvm_fatal("NOCFG", "uart0 cfg")
      uart0_cov.cfg = uart_cfg;
      uart1_cov = adr_uart_coverage::type_id::create("uart1_cov", this);
      if (!uvm_config_db #(adr_uart_config)::get(this, "uart1", "cfg", uart_cfg)) `uvm_fatal("NOCFG", "uart1 cfg")
      uart1_cov.cfg = uart_cfg;
      spi_cov  = adr_spi_coverage::type_id::create("spi_cov", this);
      qspi_cov = adr_spi_coverage::type_id::create("qspi_cov", this);
      i2c_cov  = adr_i2c_coverage::type_id::create("i2c_cov", this);
      if (!uvm_config_db #(adr_i2c_config)::get(this, "i2c", "cfg", i2c_cfg)) `uvm_fatal("NOCFG", "i2c cfg")
      i2c_cov.cfg = i2c_cfg;
    endfunction

    function void connect_phase(uvm_phase phase);
      // The bytes into the chip on UART1: its rx monitor, or tx itself when looped back.
      uvm_analysis_port #(adr_uart_item) uart1_in = cfg.loopback_uart1 ? uart1.mon.ap : uart1.rx_mon.ap;
      uart0.mon.ap.connect(eot.analysis_export);
      board.uart1 = uart1;
      board.uart1_sb = uart1_sb;
      board.gpio  = gpio;
      board.eth   = eth;
      uart1.mon.ap.connect(board.uart1_export);
      pwm.mon.ap.connect(board.pwm_export);
      eth.mon.ap.connect(board.eth_export);
      apb[adr_soc_pkg::SlotSys].mon.ap.connect(c_sync.analysis_export);
      if (c_print != null) apb[adr_soc_pkg::SlotUart0].mon.ap.connect(c_print.analysis_export);
      if (uart0_sb != null) begin
        apb[adr_soc_pkg::SlotUart0].mon.ap.connect(uart0_sb.apb_export);
        uart0.mon.ap.connect(uart0_sb.tx_export);
        apb[adr_soc_pkg::SlotUart1].mon.ap.connect(uart1_sb.apb_export);
        uart1.mon.ap.connect(uart1_sb.tx_export);
        uart1_in.connect(uart1_sb.rx_export);
        apb[adr_soc_pkg::SlotSpi].mon.ap.connect(spi_sb.apb_export);
        spi.mon.ap.connect(spi_sb.spi_export);
        apb[adr_soc_pkg::SlotQspi].mon.ap.connect(qspi_sb.apb_export);
        qspi.mon.ap.connect(qspi_sb.spi_export);
        apb[adr_soc_pkg::SlotI2c].mon.ap.connect(i2c_sb.apb_export);
        i2c.mon.ap.connect(i2c_sb.i2c_export);
      end
      if (uart0_cov != null) begin
        uart0.mon.ap.connect(uart0_cov.tx_export);
        uart1.mon.ap.connect(uart1_cov.tx_export);
        uart1_in.connect(uart1_cov.rx_export);
        spi.mon.ap.connect(spi_cov.analysis_export);
        qspi.mon.ap.connect(qspi_cov.analysis_export);
        i2c.mon.ap.connect(i2c_cov.analysis_export);
      end
    endfunction

    // Self-check of the VIP's CRC functions against published values (review G5).
    function void start_of_simulation_phase(uvm_phase phase);
      string msg;
      if (eth_vip_selftest(msg)) `uvm_info("VIP_CHECK", {"Ethernet: ", msg}, UVM_LOW)
      else `uvm_error("VIP_CHECK", {"Ethernet: ", msg})
      if (usb_vip_selftest(msg)) `uvm_info("VIP_CHECK", {"USB: ", msg}, UVM_LOW)
      else `uvm_error("VIP_CHECK", {"USB: ", msg})
      load_qspi_image();
    endfunction

    // Boot pins 1 (test boot_qspi): +qspi_image=<file> (byte-per-line hex, scripts/mk_flash_image.py)
    // preloads the QSPI agent's memory, which the boot ROM copies to SRAM.
    function void load_qspi_image();
      string       image;
      logic [7:0]  bytes[65536];
      int unsigned n = 0;
      if (!$value$plusargs("qspi_image=%s", image)) return;
      foreach (bytes[i]) bytes[i] = 8'hxx;
      $readmemh(image, bytes);
      foreach (bytes[i])
        if (!$isunknown(bytes[i])) begin
          qspi.drv.poke(24'(i), bytes[i]);
          n++;
        end
      if (n == 0) `uvm_error("BOARD", {"QSPI image is empty or missing: ", image})
      else `uvm_info("BOARD", $sformatf("QSPI flash preloaded with %0d bytes from %s", n, image), UVM_LOW)
    endfunction

    // Two lines per crossbar port (transactions, performance), and one for the APB slots that saw
    // traffic.
    function void report_phase(uvm_phase phase);
      string slots = "";
      foreach (axi[i])
        if (axi[i] != null) begin
          `uvm_info("FABRIC", {axi[i].cfg.port_name, ": ", axi[i].mon.summary()}, UVM_LOW)
          `uvm_info("PERF", {axi[i].cfg.port_name, ": ", axi[i].mon.perf_summary()}, UVM_LOW)
        end
      foreach (apb[i])
        if (apb[i] != null && apb[i].mon.reads + apb[i].mon.writes > 0)
          slots = {slots, $sformatf(" %s %0d/%0d", ApbSlotNames[i], apb[i].mon.reads, apb[i].mon.writes)};
      `uvm_info("FABRIC", {"APB reads/writes per slot:", slots}, UVM_LOW)
    endfunction
  endclass

  `undef ADR_GET_VIF

endpackage
