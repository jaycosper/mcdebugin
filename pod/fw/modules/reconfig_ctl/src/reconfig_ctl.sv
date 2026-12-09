`timescale 1ns / 1ps
`default_nettype none

// Trion internal reconfiguration trigger (Efinix AN 010; pod/docs/fw-update.md). On i_trigger:
// wait pDELAY clocks (the last response byte leaves the UART, and dual-purpose configuration
// pins driven by the design settle: AN 010 asks for 800 ns), present CBSEL with ENA high for
// pSETUP clocks, then raise CONFIG and hold everything. The FPGA reloads from the flash image
// CBSEL selects (0 = golden updater at address 0, 1 = application) and this logic is gone.
module reconfig_ctl #(
    parameter int pDELAY = 2048,  // 16 us at 125 MHz
    parameter int pSETUP = 16
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire       i_trigger,  // pulse
    input wire [1:0] i_image,    // image to load

    output logic [1:0] o_cbsel,
    output logic       o_ena,
    output logic       o_config,
    output logic       o_busy     // triggered: the pod is about to reconfigure
);

    localparam int lpW = $clog2(pDELAY + pSETUP + 1);
    logic [lpW-1:0] cnt;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            cnt      <= '0;
            o_cbsel  <= '0;
            o_ena    <= 1'b0;
            o_config <= 1'b0;
            o_busy   <= 1'b0;
        end else if (!o_busy) begin
            if (i_trigger) begin
                o_busy  <= 1'b1;
                o_cbsel <= i_image;
                cnt     <= '0;
            end
        end else begin
            if (cnt != lpW'(pDELAY + pSETUP)) begin
                cnt <= cnt + 1'b1;
            end
            if (cnt == lpW'(pDELAY)) begin
                o_ena <= 1'b1;
            end
            if (cnt == lpW'(pDELAY + pSETUP)) begin
                o_config <= 1'b1;
            end
        end
    end

endmodule

`default_nettype wire
