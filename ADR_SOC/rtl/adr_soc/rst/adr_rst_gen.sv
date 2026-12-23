/***************************************************************
 Project name                  : ADR SoC
 File Name                     : adr_rst_gen.sv
 Module/class Name             : adr_rst_gen
 Author                        : Vijay Bogati
 Description                   : Reset generation: every reset in the SoC, in one place
***************************************************************/

// The system reset is asserted by the power-on reset, by the debug module (ndmreset) or by a
// reset request from the watchdog or software (through system control). Each clock domain then
// gets its own copy of the system reset, asserted at once and released in step with that
// domain's clock, so no flip-flop leaves reset at a different time from its neighbours.
//
// Clock domains: the system clock, the USB clock, and the Ethernet transmit and receive clocks.
// A new clock domain gets its synchronizer here.
//
// The power-on reset is passed on unchanged for the debug module and JTAG logic, which must
// stay out of the system reset so a debugger stays attached across it.
//
// Warm resets drain two ports first, each up to DrainTimeout clocks:
// 1. The debugger's system bus access. The debug module stays on the power-on reset while its bus
//    adapter is part of the system, so an access cut by the reset would leave the debug module
//    waiting for its response (sbbusy stuck until power-on, bug B21). sba_drain_o stops new
//    accesses from the moment of the request; the state machine waits for sba_idle_i. An access
//    still open when the reset comes anyway is ended by adr_debug with a bus error (sberror 7).
// 2. The DDR4 port. The DDR4 core is not reset by the system reset, so a transaction open in it
//    must finish before the initiators and the crossbar are reset. ddr_drain_o stops new DDR4
//    transactions; the reset is asserted when ddr_idle_i shows nothing outstanding.
// A port that is already idle costs no clock: an idle debugger port goes straight to step 2, so
// the sequence takes as long as before this fix. A timeout gives a one-clock pulse
// (sba_drain_timeout_o or ddr_drain_timeout_o), recorded in system control's RESET_CAUSE.
// The state machine runs on the power-on reset. The request is held here from its first clock,
// so a one-clock software request still resets the system; the reset stays asserted while the
// request stays high. The power-on reset is not delayed.

module adr_rst_gen #(
  parameter int unsigned DrainTimeout = 1024  // clocks to wait for the DDR4 port before a warm reset
) (
  input  logic clk_i,              // system clock
  input  logic rst_ni,             // power-on reset
  input  logic debug_reset_i,      // ndmreset from the debug module
  input  logic system_reset_req_i, // from system control: watchdog or software
  output logic ddr_drain_o,        // stop new DDR4 transactions
  input  logic ddr_idle_i,         // no DDR4 transaction outstanding
  output logic ddr_drain_timeout_o,// one clock: a warm reset went ahead without the DDR4 port idle
  output logic sba_drain_o,        // stop new debugger system bus accesses (bug B21 fix)
  input  logic sba_idle_i,         // no debugger system bus access outstanding
  output logic sba_drain_timeout_o,// one clock: a warm reset went ahead with an access outstanding
  input  logic usb_clk_i,
  input  logic eth_tx_clk_i,
  input  logic eth_rx_clk_i,
  output logic sys_rst_no,
  output logic usb_rst_no,
  output logic eth_tx_rst_no,
  output logic eth_rx_rst_no
);

  // ---- Warm reset sequence: run, drain the debugger's bus access, drain the DDR4 port, reset ----
  typedef enum logic [1:0] { Run, DrainSba, Drain, Reset } state_e;

  state_e                            state_q;
  localparam int unsigned           WaitBits = $clog2(DrainTimeout);
  localparam logic [WaitBits-1:0]   LastWait = WaitBits'(DrainTimeout - 1);
  logic [WaitBits-1:0]              wait_q;
  logic                              warm_req;

  assign warm_req = debug_reset_i | system_reset_req_i;

  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) begin
      state_q             <= Run;
      wait_q              <= '0;
      ddr_drain_timeout_o <= 1'b0;
      sba_drain_timeout_o <= 1'b0;
    end else begin
      ddr_drain_timeout_o <= 1'b0;
      sba_drain_timeout_o <= 1'b0;
      unique case (state_q)
        Run:   if (warm_req) begin
                 state_q <= sba_idle_i ? Drain : DrainSba;
                 wait_q  <= '0;
               end
        DrainSba: if (sba_idle_i) begin
                 state_q <= Drain;
                 wait_q  <= '0;
               end else if (wait_q == LastWait) begin
                 state_q             <= Drain;
                 wait_q              <= '0;
                 sba_drain_timeout_o <= 1'b1;
               end else wait_q <= wait_q + 1'b1;
        Drain: if (ddr_idle_i) state_q <= Reset;
               else if (wait_q == LastWait) begin
                 state_q             <= Reset;
                 ddr_drain_timeout_o <= 1'b1;
               end else wait_q <= wait_q + 1'b1;
        Reset: if (!warm_req) state_q <= Run;   // asserted for at least one clock
        default: state_q <= Run;
      endcase
    end
  end

  assign ddr_drain_o = (state_q == Drain);
  // From the first clock of the request (warm_req comes from flip-flops), so no new access can
  // start in the clock the state machine decides whether to wait.
  assign sba_drain_o = (state_q != Run) || warm_req;

  rstgen i_sys_rst (
    .clk_i       ( clk_i                       ),
    .rst_ni      ( rst_ni & (state_q != Reset) ),
    .test_mode_i ( 1'b0                        ),
    .rst_no      ( sys_rst_no                  ),
    .init_no     (                             )
  );

  rstgen i_usb_rst (
    .clk_i       ( usb_clk_i  ),
    .rst_ni      ( sys_rst_no ),
    .test_mode_i ( 1'b0       ),
    .rst_no      ( usb_rst_no ),
    .init_no     (            )
  );

  rstgen i_eth_tx_rst (
    .clk_i       ( eth_tx_clk_i  ),
    .rst_ni      ( sys_rst_no    ),
    .test_mode_i ( 1'b0          ),
    .rst_no      ( eth_tx_rst_no ),
    .init_no     (               )
  );

  rstgen i_eth_rx_rst (
    .clk_i       ( eth_rx_clk_i  ),
    .rst_ni      ( sys_rst_no    ),
    .test_mode_i ( 1'b0          ),
    .rst_no      ( eth_rx_rst_no ),
    .init_no     (               )
  );

endmodule
