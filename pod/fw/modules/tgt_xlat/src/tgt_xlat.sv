`timescale 1ns / 1ps
`default_nettype none

// Level-translator control for the pod board (pod/docs/pod-hardware.md decisions 2-4).
//
// Each group is one SN74LVC245A with DIR (1 = A->B: the pod drives the target) and OE_n (1 = both
// sides Hi-Z). The FPGA drives the translator's A side only while o_pad_oe is set. A direction
// change is break-before-make, so neither side of a translator is ever driven from both ends:
//
//   S_ON   --(i_drive != dir)-->  S_TURN: OE_n = 1, pad OE = 0     (translator off, FPGA off)
//   S_TURN --(pGAP clocks)---->   S_SET:  DIR = i_drive, pad OE = i_drive (translator still off)
//   S_SET  --(pGAP clocks)---->   S_ON:   OE_n = 0
//
// pGAP covers the translator's enable/disable times (LVC245A tPZx/tPxZ <= ~8 ns at 3.3 V). With
// pGAP = 1 a turnaround takes 1 + 2 * pGAP = 3 clocks (24 ns at 125 MHz) from the request to the
// translator enabled in the new direction. Dropping i_enable turns a group off on the next clock.
//
// Outputs are registers; the top level registers them once more in the I/O cells together with
// the data and address pins, so the order of edges at the pins is the order produced here.
module tgt_xlat #(
    parameter int pGROUPS = 5,
    parameter int pGAP    = 1   // clocks between turnaround steps, >= 1
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire               i_enable,  // translators may be on (pod out of reset, target powered)
    input wire [pGROUPS-1:0] i_drive,   // requested direction: 1 = pod drives the target

    output logic [pGROUPS-1:0] o_dir,     // translator DIR: 1 = A -> B (FPGA -> target)
    output logic [pGROUPS-1:0] o_oe_n,    // translator OE_n
    output logic [pGROUPS-1:0] o_pad_oe,  // FPGA output enable for the group's A-side pins
    output logic [pGROUPS-1:0] o_ready    // group on in the requested direction
);

    localparam int lpCW = $clog2(pGAP + 1);

    typedef enum logic [1:0] {
        S_OFF,
        S_TURN,
        S_SET,
        S_ON
    } xlat_state_t;

    genvar g;
    generate
        for (g = 0; g < pGROUPS; g++) begin : g_group
            xlat_state_t            state;
            logic        [lpCW-1:0] cnt;

            always_ff @(posedge i_clk) begin
                if (!i_rst_n) begin
                    state       <= S_OFF;
                    cnt         <= '0;
                    o_dir[g]    <= 1'b0;
                    o_oe_n[g]   <= 1'b1;
                    o_pad_oe[g] <= 1'b0;
                end else if (!i_enable) begin
                    state       <= S_OFF;
                    o_oe_n[g]   <= 1'b1;
                    o_pad_oe[g] <= 1'b0;
                end else begin
                    case (state)
                        S_OFF: begin
                            // already off: one gap, then set the direction
                            state <= S_TURN;
                            cnt   <= lpCW'(pGAP - 1);
                        end
                        S_TURN: begin
                            if (cnt != '0) begin
                                cnt <= cnt - 1'b1;
                            end else begin
                                state       <= S_SET;
                                cnt         <= lpCW'(pGAP - 1);
                                o_dir[g]    <= i_drive[g];
                                o_pad_oe[g] <= i_drive[g];
                            end
                        end
                        S_SET: begin
                            if (o_dir[g] != i_drive[g]) begin
                                // request changed while off: redo the turn
                                state       <= S_TURN;
                                cnt         <= lpCW'(pGAP - 1);
                                o_pad_oe[g] <= 1'b0;
                            end else if (cnt != '0) begin
                                cnt <= cnt - 1'b1;
                            end else begin
                                state     <= S_ON;
                                o_oe_n[g] <= 1'b0;
                            end
                        end
                        default: begin  // S_ON
                            if (o_dir[g] != i_drive[g]) begin
                                state       <= S_TURN;
                                cnt         <= lpCW'(pGAP - 1);
                                o_oe_n[g]   <= 1'b1;
                                o_pad_oe[g] <= 1'b0;
                            end
                        end
                    endcase
                end
            end

            assign o_ready[g] = (state == S_ON) && (o_dir[g] == i_drive[g]);
        end
    endgenerate

endmodule

`default_nettype wire
