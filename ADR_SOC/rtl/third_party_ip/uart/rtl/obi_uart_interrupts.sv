// Copyright 2024 ETH Zurich and University of Bologna.
// Solderpad Hardware License, Version 0.51, see LICENSE for details.
// SPDX-License-Identifier: SHL-0.51
//
// Authors:
// - Hannah Pochert  <hpochert@ethz.ch>
// - Philippe Sauter <phsauter@iis.ee.ethz.ch>

`include "common_cells/registers.svh"

/// Calculated interrupts and stores them until reset by hardware or by reading the ISR register
module obi_uart_interrupts import obi_uart_pkg::*; #()
(
  input logic  clk_i,
  input logic  rst_ni,

  input  logic rx_fifo_trigger,
  input  logic rx_timeout,

  output logic irq_o,
  output logic irq_no,

  input  reg_read_t   reg_read_i,
  input  reg_write_t  reg_write_i,
  output isr_bits_t   reg_isr_o
);


  ////////////////////////////////////////////////////////////////////////////////////////////////
  // Instantiations //
  ////////////////////////////////////////////////////////////////////////////////////////////////
  //--Interrupt-Control-Signals-------------------------------------------------------------------
  typedef struct packed {
    logic       rls;       // Receive Line Status Interrupt - Error notification
    logic       rxdr;      // Receiver Data Ready
    logic       timeout;   // Reception Timeout
    logic       thr_empty; // THR Empty Interrupt - Data can't be written
    logic       mstat;     // Modem Status Interrupt - Changes in Modem Line
  } reg_intrpt_t;

  reg_intrpt_t intrpt_reg_d, intrpt_reg_q;

  // ADR fix B25: in the 16550 the THRE interrupt is an event. It is set when THR becomes empty
  // (or when ETBEI is enabled while it is empty) and cleared by a THR write or by an IIR read
  // that reports THRE. Before, it was a level that an IIR read could not clear.
  logic thre_cond, thre_cond_q, thre_rise, thre_iir_clear;
  assign thre_cond      = reg_read_i.ier.thr_empty & reg_write_i.tx.thr_empty;
  assign thre_rise      = thre_cond & ~thre_cond_q;
  assign thre_iir_clear = reg_read_i.obi_read_isr & intrpt_reg_q.thr_empty & ~intrpt_reg_q.rls &
                          ~intrpt_reg_q.rxdr & ~intrpt_reg_q.timeout;
  `FF(thre_cond_q, thre_cond, 1'b0, clk_i, rst_ni)


  ////////////////////////////////////////////////////////////////////////////////////////////////
  // Generare Interrupt Signals //
  ////////////////////////////////////////////////////////////////////////////////////////////////
  always_comb begin
    //--Receive-Line-Status-Interrupt-------------------------------------------------------------
    // ADR fix B19: from the LSR error bits, so the interrupt holds until LSR is read; it was
    // taken from the receiver's one-cycle register writes and lasted one clock.
    intrpt_reg_d.rls = reg_read_i.ier.rlstat & (reg_read_i.lsr.overrun | reg_read_i.lsr.par_err |
                        reg_read_i.lsr.frame_err | reg_read_i.lsr.break_irq);

    //--Receive-Data-Ready-Interrupt--------------------------------------------------------------
    if (reg_read_i.fcr.fifo_en) begin
      intrpt_reg_d.rxdr = reg_read_i.ier.dtr & rx_fifo_trigger; // data ready in FIFO mode
    end else begin
      // ADR fix B19: from LSR data ready (it was the one-cycle write, so it lasted one clock)
      intrpt_reg_d.rxdr = reg_read_i.ier.dtr & reg_read_i.lsr.data_ready; // in THR mode
    end

    //--Character-Timeout-Interrupt---------------------------------------------------------------
    intrpt_reg_d.timeout = reg_read_i.fcr.fifo_en & reg_read_i.ier.dtr & rx_timeout;

    //--THR-Empty-Interrupt-----------------------------------------------------------------------
    intrpt_reg_d.thr_empty = thre_cond & ((intrpt_reg_q.thr_empty & ~thre_iir_clear) | thre_rise);

    //--Modem-Status-Interrupt--------------------------------------------------------------------
    // ADR fix B19 (same cause): from the MSR delta bits, which stay set until MSR is read
    intrpt_reg_d.mstat = reg_read_i.ier.mstat & (reg_read_i.msr.d_cts |
      reg_read_i.msr.d_dsr | reg_read_i.msr.te_ri | reg_read_i.msr.d_cd);

    //////////////////////////////////////////////////////////////////////////////////////////////
    // Interrupt Reset Condition //
    //////////////////////////////////////////////////////////////////////////////////////////////
    if(reg_read_i.obi_read_lsr) begin
      intrpt_reg_d.rls = 1'b0;
    end

    if(reg_read_i.obi_read_rhr) begin
      intrpt_reg_d.timeout = 1'b0;
      if(~reg_read_i.fcr.fifo_en) begin
        intrpt_reg_d.rxdr = 1'b0;
      end
    end

    if(reg_read_i.obi_write_thr) begin
      intrpt_reg_d.thr_empty = 1'b0;
    end

    if (reg_read_i.obi_read_msr) begin
      intrpt_reg_d.mstat = 1'b0;
    end
  end


  ////////////////////////////////////////////////////////////////////////////////////////////////
  // Setting ID & Status Bits //
  ////////////////////////////////////////////////////////////////////////////////////////////////
  always_comb begin
    //--Defaults----------------------------------------------------------------------------------
    reg_isr_o.id       = 3'b000;
    reg_isr_o.fifos_en = 2'b11; // Indicate 16550A FIFO support
    reg_isr_o.unused4  = 1'b0;
    reg_isr_o.unused5  = 1'b0;

    reg_isr_o.status   = ~( |intrpt_reg_q );  // 0: interrupt present; 1: no interrupt

    //--Priority-Encoder--------------------------------------------------------------------------
    // 1. Priority Level
    if (intrpt_reg_q.rls) begin
      reg_isr_o.id     = 3'b011;
    // 2. Priority Level
    end else if (intrpt_reg_q.rxdr) begin
      reg_isr_o.id     = 3'b010;
    // 2. Priority Level
    end else if (intrpt_reg_q.timeout) begin
      reg_isr_o.id     = 3'b110;
    // 3. Priority Level
    end else if (intrpt_reg_q.thr_empty) begin
      reg_isr_o.id     = 3'b001;
    // 4. Priority Level
    end else if (intrpt_reg_q.mstat) begin
      reg_isr_o.id     = 3'b000;
    end

  end

    //////////////////////////////////////////////////////////////////////////////////////////////
    // Direct Output Interrupt - Alert the CPU //
    //////////////////////////////////////////////////////////////////////////////////////////////

    // Once high stays high until interrupt condition is removed
    assign irq_o  = ~reg_isr_o.status;
    assign irq_no = reg_isr_o.status;

    `FF(intrpt_reg_q, intrpt_reg_d, '0, clk_i, rst_ni)

endmodule
