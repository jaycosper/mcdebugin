`timescale 1ns / 1ps
`default_nettype none

// Pin short / stuck test (protocol/pod-commands.md PIN_SHORT_TEST).
//
// The 32 CPU-output lines (A0-A15, D0-D7, /M1 /MREQ /IORQ /RD /WR /RFSH /HALT /BUSACK; bit order
// as in GET_PINS) are tested with the translators: for each pattern the pod drives the lines for
// pDRIVE_CYCLES, turns the four translator groups around (break-before-make, tgt_xlat) and reads
// the target side while the lines float on their own capacitance. A line stuck to a rail or
// pulled by a short to another line reads differently from what was driven.
//
// Patterns (index k, 56 in all; controls stay inactive = 1 except in the last eight):
//   k =  0..23: walking 1 over A0-A15, D0-D7, all others 0
//   k = 24..47: walking 0 over A0-A15, D0-D7, all others 1
//   k = 48..55: A/D = 0, walking 0 over the eight control lines (one active at a time)
//
// Results: o_low = lines read 0 where 1 was driven, o_high = lines read 1 where 0 was driven,
// o_nfail = patterns with any mismatch, o_first_k / o_first_read = the first failing pattern
// and what was read. Losing target power (i_enable) aborts the test.
//
// Timing per pattern: turnaround to drive, pDRIVE_CYCLES, turnaround to read, pSETTLE_CYCLES,
// sample. pSETTLE_CYCLES covers the top level's I/O-cell register on OE_n, the translator delay
// and the 2-flop pin synchronizer in pod_core.
module pin_test #(
    parameter int pDRIVE_CYCLES  = 64,
    parameter int pSETTLE_CYCLES = 6
) (
    input wire i_clk,
    input wire i_rst_n,

    input  wire  i_start,   // pulse; the bus must be idle
    input  wire  i_enable,  // target power good
    output logic o_busy,
    output logic o_done,    // pulse: finished (or aborted)
    output logic o_aborted,

    // translator / pin override (top level)
    output logic        o_active,  // pin test owns the pins
    output logic        o_drive,   // 1 = all four output groups drive, 0 = all four read
    output logic [31:0] o_value,   // {ctrl[7:0], D[7:0], A[15:0]}
    input  wire  [ 3:0] i_ready,   // groups on in the direction of o_drive
    input  wire  [31:0] i_pins,    // synchronized pin levels, same order as o_value

    // results
    output logic [31:0] o_low,
    output logic [31:0] o_high,
    output logic [ 7:0] o_nfail,
    output logic [ 7:0] o_first_k,
    output logic [31:0] o_first_read
);

    localparam int lpNPAT = 56;
    localparam int lpCW   = $clog2(pDRIVE_CYCLES + pSETTLE_CYCLES + 1);

    typedef enum logic [1:0] {
        S_IDLE,
        S_DRIVE,
        S_FLOAT,
        S_CHECK
    } state_t;
    state_t            state;
    logic   [     5:0] k;
    logic   [lpCW-1:0] cnt;
    logic   [    31:0] pat;  // pattern k (combinational)
    logic   [    31:0] pat_q;  // registered: what is driven and compared (timing)
    logic   [    31:0] rd;
    logic              all_ready;
    logic              ready_q;  // &i_ready, registered (timing)
    logic              drive_q;  // o_drive when ready_q was sampled

    always_comb begin
        if (k < 6'd24) begin
            pat = {8'hFF, 24'd1 << k};
        end else if (k < 6'd48) begin
            pat = {8'hFF, ~(24'd1 << (k - 6'd24))};
        end else begin
            pat = {~(8'd1 << (k - 6'd48)), 24'd0};
        end
    end

    // i_ready comes combinationally through the top level's translator logic, so it is registered
    // here; a sample taken before o_drive last changed is stale and ignored
    assign all_ready = ready_q && (drive_q == o_drive);

    always_ff @(posedge i_clk) begin
        ready_q <= &i_ready;
        drive_q <= o_drive;
    end
    assign o_value = pat_q;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state        <= S_IDLE;
            k            <= '0;
            cnt          <= '0;
            rd           <= '0;
            o_busy       <= 1'b0;
            o_done       <= 1'b0;
            o_aborted    <= 1'b0;
            o_active     <= 1'b0;
            o_drive      <= 1'b0;
            o_low        <= '0;
            o_high       <= '0;
            o_nfail      <= '0;
            o_first_k    <= '0;
            o_first_read <= '0;
            pat_q        <= '0;
        end else begin
            o_done <= 1'b0;
            // one clock behind k: settled long before the translators drive (>= 2 clocks)
            pat_q  <= pat;
            case (state)
                S_IDLE: begin
                    if (i_start) begin
                        state        <= S_DRIVE;
                        k            <= '0;
                        cnt          <= '0;
                        o_busy       <= 1'b1;
                        o_aborted    <= 1'b0;
                        o_active     <= 1'b1;
                        o_drive      <= 1'b1;
                        o_low        <= '0;
                        o_high       <= '0;
                        o_nfail      <= '0;
                        o_first_k    <= '0;
                        o_first_read <= '0;
                    end
                end
                S_DRIVE: begin
                    // count only once all groups drive the pattern
                    if (all_ready) begin
                        cnt <= cnt + 1'b1;
                    end
                    if (all_ready && cnt == lpCW'(pDRIVE_CYCLES - 1)) begin
                        state   <= S_FLOAT;
                        cnt     <= '0;
                        o_drive <= 1'b0;
                    end
                end
                S_FLOAT: begin
                    if (all_ready && !o_drive) begin
                        cnt <= cnt + 1'b1;
                    end
                    if (all_ready && cnt == lpCW'(pSETTLE_CYCLES - 1)) begin
                        state <= S_CHECK;
                        rd    <= i_pins;
                    end
                end
                default: begin  // S_CHECK
                    o_low  <= o_low | (pat_q & ~rd);
                    o_high <= o_high | (~pat_q & rd);
                    if (rd != pat_q) begin
                        o_nfail <= o_nfail + 1'b1;
                        if (o_nfail == '0) begin
                            o_first_k    <= 8'(k);
                            o_first_read <= rd;
                        end
                    end
                    cnt <= '0;
                    if (k == 6'(lpNPAT - 1)) begin
                        state    <= S_IDLE;
                        o_busy   <= 1'b0;
                        o_done   <= 1'b1;
                        o_active <= 1'b0;
                    end else begin
                        state   <= S_DRIVE;
                        k       <= k + 1'b1;
                        o_drive <= 1'b1;
                    end
                end
            endcase
            if (state != S_IDLE && !i_enable) begin
                state     <= S_IDLE;
                o_busy    <= 1'b0;
                o_done    <= 1'b1;
                o_aborted <= 1'b1;
                o_active  <= 1'b0;
                o_drive   <= 1'b0;
            end
        end
    end

endmodule

`default_nettype wire
