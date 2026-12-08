`timescale 1ns / 1ps
`default_nettype none

// Target supply monitor (pod/docs/pod-hardware.md decision 7, requirements §5).
//
// Drives the MAX 10 ADC through the Modular ADC "control core only" streams (ip/tgt_adc): the
// command channel is held valid on one channel (ANAIN1 = software channel 0), so the ADC converts
// back to back at its 1 MS/s rate. Every 2**pAVG_L2 samples are summed and converted to the
// target voltage in mV:
//
//     mV = sum * (pVREF_MV * pDIV_X1000 / 1000) / (4096 * 2**pAVG_L2)
//
// pVREF_MV is the ADC reference, pDIV_X1000 the divider ratio x 1000 (20 k / 10 k: 3000, so
// 5.5 V at the pin reads 1.83 V).
//
// Power good, with hysteresis: o_pwr_ok sets once every average has been >= pON_MV for
// pSETTLE_CYCLES (the target's supply and its reset circuit settle first), and clears at the
// first average below pOFF_MV. o_valid sets with the first average.
module tgt_power #(
    parameter int pCLK_HZ        = 125_000_000,
    parameter int pVREF_MV       = 3300,
    parameter int pDIV_X1000     = 3000,
    parameter int pAVG_L2        = 4,
    parameter int pON_MV         = 4500,
    parameter int pOFF_MV        = 4250,
    parameter int pSETTLE_CYCLES = pCLK_HZ / 100,  // 10 ms
    parameter int pCHANNEL       = 0
) (
    input wire i_clk,
    input wire i_rst_n,

    // ADC command stream
    output logic       o_cmd_valid,
    output logic [4:0] o_cmd_channel,
    output logic       o_cmd_sop,
    output logic       o_cmd_eop,
    input  wire        i_cmd_ready,    // not needed: the command is held valid

    // ADC response stream
    input wire        i_rsp_valid,
    input wire [ 4:0] i_rsp_channel,
    input wire [11:0] i_rsp_data,

    output logic        o_valid,   // at least one average measured
    output logic [15:0] o_mv,      // target supply, mV
    output logic        o_pwr_ok,  // target powered (hysteresis + settle time)
    output logic        o_update   // pulse: new o_mv
);

    localparam int lpSUM_W   = 12 + pAVG_L2;
    localparam int lpSCALE   = (pVREF_MV * pDIV_X1000) / 1000;  // mV at the target per full scale
    localparam int lpSCALE_W = $clog2(lpSCALE + 1);
    localparam int lpPROD_W  = lpSUM_W + lpSCALE_W;
    localparam int lpSET_W   = $clog2(pSETTLE_CYCLES + 1);

    // free-running conversions on one channel
    assign o_cmd_valid   = i_rst_n;
    assign o_cmd_channel = 5'(pCHANNEL);
    assign o_cmd_sop     = 1'b1;
    assign o_cmd_eop     = 1'b1;

    // ────────────────────────────────────────────────
    // Averaging
    // ────────────────────────────────────────────────
    logic [ lpSUM_W-1:0] acc;
    logic [ pAVG_L2-1:0] n;
    logic                sum_v;
    logic [ lpSUM_W-1:0] sum;
    logic [lpPROD_W-1:0] prod;
    logic                prod_v;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            acc    <= '0;
            n      <= '0;
            sum_v  <= 1'b0;
            sum    <= '0;
            prod   <= '0;
            prod_v <= 1'b0;
        end else begin
            sum_v  <= 1'b0;
            prod_v <= sum_v;
            if (i_rsp_valid && i_rsp_channel == 5'(pCHANNEL)) begin
                n <= n + 1'b1;
                if (n == '1) begin
                    sum   <= acc + lpSUM_W'(i_rsp_data);
                    sum_v <= 1'b1;
                    acc   <= '0;
                end else begin
                    acc <= acc + lpSUM_W'(i_rsp_data);
                end
            end
            // scale (one register stage for the multiplier)
            prod <= lpPROD_W'(sum) * lpPROD_W'(lpSCALE);
        end
    end

    // ────────────────────────────────────────────────
    // Result, power good
    // ────────────────────────────────────────────────
    logic [       15:0] mv_new;
    logic [lpSET_W-1:0] settle;
    assign mv_new = 16'(prod >> lpSUM_W);

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            o_valid  <= 1'b0;
            o_mv     <= '0;
            o_pwr_ok <= 1'b0;
            o_update <= 1'b0;
            settle   <= '0;
        end else begin
            o_update <= prod_v;
            // settling: every average so far >= pON_MV
            if (!o_pwr_ok && o_valid && o_mv >= 16'(pON_MV)) begin
                if (settle >= lpSET_W'(pSETTLE_CYCLES)) begin
                    o_pwr_ok <= 1'b1;
                end else begin
                    settle <= settle + 1'b1;
                end
            end
            // a new average (assigned last, so it overrides the above)
            if (prod_v) begin
                o_valid <= 1'b1;
                o_mv    <= mv_new;
                if (mv_new < 16'(pOFF_MV)) begin
                    o_pwr_ok <= 1'b0;
                    settle   <= '0;
                end else if (mv_new < 16'(pON_MV) && !o_pwr_ok) begin
                    o_pwr_ok <= 1'b0;  // between the thresholds while off: restart settling
                    settle   <= '0;
                end
            end
        end
    end

endmodule

`default_nettype wire
