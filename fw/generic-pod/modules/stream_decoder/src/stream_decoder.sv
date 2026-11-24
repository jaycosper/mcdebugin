`timescale 1ns / 1ps
`default_nettype none

import protocol_pkg::*;

// Turns the received symbol stream into message bytes for the 8->32 in-bound FIFO.
//
// A burst starts with K28.1 and ends at the next K28.5 (idle). Every other symbol inside a burst
// is written as a data byte -- including ones with 8b10b errors, so a corrupted symbol keeps the
// message length intact and only that message fails its CRC.
//
// The FIFO packs every 4 bytes into a word on its own, so a burst that ends mid-word (truncated
// by an error or by loss of lock) would shift every later word. The decoder tracks the FIFO's
// byte position (counting only writes the FIFO accepted) and, when a burst ends mid-word, writes
// zero bytes to complete the word. Bytes of a new burst that arrive while padding are dropped
// (that message is then rejected downstream). Nothing is written while the link is not locked.
module stream_decoder (
    input  logic                                            i_clk,
    input  logic                                            i_rst_n,
    input  logic                                            i_link_locked,
    input  protocol_pkg::rxtx_data_t                        i_data,
    input  logic                                            i_fifo_full,
    output logic                                            o_wren,
    output logic                     [pRXTX_DATA_WIDTH-1:0] o_wr_data,
    output logic                     [pRXTX_DATA_WIDTH-1:0] o_error_count
);

    localparam int lpBYTES_PER_WORD = pMSG_DATA_WIDTH / pRXTX_DATA_WIDTH;
    localparam int lpPHASE_W = $clog2(lpBYTES_PER_WORD);

    logic                 in_burst;
    logic                 pad_pending;
    logic [lpPHASE_W-1:0] byte_phase;  // FIFO byte position (accepted writes mod 4)
    logic [lpPHASE_W-1:0] phase_now;  // byte position once this cycle's write (if any) lands
    logic [          7:0] error_cntr;

    logic sym_ok, is_idle, is_start, is_data, burst_end, pad_mode, pad_now, wr_dropped;

    always_comb begin
        sym_ok     = i_link_locked && i_data.valid && !i_data.code_err && !i_data.disp_err;
        is_idle    = sym_ok && i_data.is_k && i_data.data == pSYNC_STREAM.data;
        is_start   = sym_ok && i_data.is_k && i_data.data == pMESSAGE_START.data;
        is_data    = in_burst && i_link_locked && i_data.valid && !is_idle && !is_start;
        burst_end  = in_burst && (!i_link_locked || is_idle || is_start);
        wr_dropped = o_wren && i_fifo_full;  // overflow: the FIFO ignores this write
        phase_now  = byte_phase + lpPHASE_W'(o_wren && !i_fifo_full);
        pad_mode   = pad_pending || burst_end;
        pad_now    = pad_mode && (phase_now != '0);
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            in_burst    <= 1'b0;
            pad_pending <= 1'b0;
            byte_phase  <= '0;
            error_cntr  <= '0;
            o_wren      <= 1'b0;
            o_wr_data   <= '0;
        end else begin
            byte_phase <= phase_now;

            if (!i_link_locked) begin
                in_burst <= 1'b0;
            end else if (is_start) begin
                in_burst <= 1'b1;
            end else if (is_idle) begin
                in_burst <= 1'b0;
            end

            o_wren <= 1'b0;
            if (pad_now) begin
                // complete the partial word so the next message starts word-aligned
                pad_pending <= 1'b1;
                o_wren      <= 1'b1;
                o_wr_data   <= '0;
            end else begin
                pad_pending <= 1'b0;
                if (is_data) begin
                    o_wren    <= 1'b1;
                    o_wr_data <= i_data.data;
                end
            end

            // truncated burst, byte dropped while padding, or FIFO overflow
            if ((burst_end && phase_now != '0) || (pad_now && is_data) || wr_dropped) begin
                error_cntr <= error_cntr + 1'b1;
            end
        end
    end

    assign o_error_count = error_cntr;

endmodule

`default_nettype wire
