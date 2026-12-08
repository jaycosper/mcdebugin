`timescale 1ns / 1ps
`default_nettype none

// Target input sample history (pod/docs/clocking.md section 8, pod/docs/emulation.md section 2).
//
// Every target input the Z80 samples on a clock edge (D0-D7, /WAIT, /INT, /NMI, /BUSREQ, /RESET)
// is registered every i_clk into a short history. tgt_clock's enables reach the logic a fixed
// number of clocks after the target edge, so the bus masters (z80_bus in TEST, the CPU core in
// RUN) read entry pSAMPLE_TAP: with tgt_clock's latency, tap 3 is the last sample taken before
// the target clock edge (setup side, never after the edge). One history serves both masters, so
// test mode and RUN sample identically.
//
// hist[0] takes the pins directly and is the I/O-cell input register (FAST_INPUT_REGISTER on
// MAX 10, IN_REG on Trion). It therefore has no reset.
module tgt_sample #(
    parameter int pWIDTH      = 13,
    parameter int pHIST_DEPTH = 6,
    parameter int pSAMPLE_TAP = 3
) (
    input  wire               i_clk,
    input  wire  [pWIDTH-1:0] i_pins,  // asynchronous target inputs
    output logic [pWIDTH-1:0] o_tap    // sample from just before the target edge
);

    // Kept in flip-flops: Quartus would otherwise map the history to an M9K shift register, which
    // takes the pins without I/O-cell registers.
    (* altera_attribute = "-name AUTO_SHIFT_REGISTER_RECOGNITION OFF" *)
    logic [pHIST_DEPTH-1:0][pWIDTH-1:0] hist;

    always_ff @(posedge i_clk) begin
        hist <= {hist[pHIST_DEPTH-2:0], i_pins};
    end
    assign o_tap = hist[pSAMPLE_TAP];

endmodule

`default_nettype wire
