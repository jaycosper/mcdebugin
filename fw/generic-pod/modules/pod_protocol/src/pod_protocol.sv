`timescale 1ns / 1ps
`default_nettype none

import protocol_pkg::*;

// Pod side of the handheld link: UART (over LVDS I/O) + message layer, all in the i_clk domain.
//
//   i_link_rx -> uart_phy -> msg_decoder -> command header + payload RAM (read port) -> system
//   system -> response payload RAM (write port) + header -> msg_encoder -> uart_phy -> o_link_tx
//
// Command handshake: o_cmd_valid rises when a command passes its CRC; o_cmd_hdr and the payload
// (i_cmd_rd_addr -> o_cmd_rd_data, one cycle latency) are stable until the system pulses
// i_cmd_complete.
// Response handshake: write the payload through i_rsp_wr_*, then pulse i_rsp_ready with i_rsp_hdr
// valid in that cycle; don't write the payload again until o_rsp_sent pulses.
module pod_protocol #(
    parameter int pCLK_HZ             = 125_000_000,
    parameter int pBAUD               = 10_000_000,
    parameter int pIDLE_BITS          = 40,
    // o_link_active stays high this long after the last good command (~0.5 s at 125 MHz)
    parameter int pACTIVE_HOLD_CYCLES = 2 ** 26
) (
    input wire i_clk,
    input wire i_rst_n,

    // serial link
    input  wire  i_link_rx,
    output logic o_link_tx,

    // command to the system
    output logic                                o_cmd_valid,
    output header_t                             o_cmd_hdr,
    input  wire                                 i_cmd_complete,
    input  wire       [pPAYLOAD_ADDR_WIDTH-1:0] i_cmd_rd_addr,
    output msg_data_t                           o_cmd_rd_data,

    // response from the system
    input     wire                                 i_rsp_wr_en,
    input     wire       [pPAYLOAD_ADDR_WIDTH-1:0] i_rsp_wr_addr,
    input var msg_data_t                           i_rsp_wr_data,
    input var header_t                             i_rsp_hdr,
    input     wire                                 i_rsp_ready,
    output    logic                                o_rsp_sent,

    // status
    output logic       o_link_active,      // a good command arrived recently
    output logic [7:0] o_rx_error_count,   // UART framing errors
    output logic [7:0] o_cmd_error_count,  // dropped commands (CRC, header, truncated, busy)
    output logic [7:0] o_rsp_error_count   // responses not sent (oversize)
);

    logic [7:0] rx_data, tx_data;
    logic rx_valid, rx_err, rx_idle;
    logic tx_valid, tx_ready;

    uart_phy #(
        .pCLK_HZ   (pCLK_HZ),
        .pBAUD     (pBAUD),
        .pIDLE_BITS(pIDLE_BITS)
    ) u_uart_phy (
        .i_clk     (i_clk),
        .i_rst_n   (i_rst_n),
        .i_rx      (i_link_rx),
        .o_tx      (o_link_tx),
        .o_rx_data (rx_data),
        .o_rx_valid(rx_valid),
        .o_rx_err  (rx_err),
        .o_rx_idle (rx_idle),
        .i_tx_data (tx_data),
        .i_tx_valid(tx_valid),
        .o_tx_ready(tx_ready)
    );

    msg_decoder u_msg_decoder (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_rx_data     (rx_data),
        .i_rx_valid    (rx_valid),
        .i_rx_idle     (rx_idle),
        .o_cmd_hdr     (o_cmd_hdr),
        .o_cmd_valid   (o_cmd_valid),
        .i_cmd_complete(i_cmd_complete),
        .i_cmd_rd_addr (i_cmd_rd_addr),
        .o_cmd_rd_data (o_cmd_rd_data),
        .o_error_count (o_cmd_error_count)
    );

    msg_encoder u_msg_encoder (
        .i_clk        (i_clk),
        .i_rst_n      (i_rst_n),
        .i_rsp_wr_en  (i_rsp_wr_en),
        .i_rsp_wr_addr(i_rsp_wr_addr),
        .i_rsp_wr_data(i_rsp_wr_data),
        .i_rsp_hdr    (i_rsp_hdr),
        .i_rsp_ready  (i_rsp_ready),
        .o_rsp_sent   (o_rsp_sent),
        .o_tx_data    (tx_data),
        .o_tx_valid   (tx_valid),
        .i_tx_ready   (tx_ready),
        .o_error_count(o_rsp_error_count)
    );

    // UART framing errors
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            o_rx_error_count <= '0;
        end else if (rx_valid && rx_err) begin
            o_rx_error_count <= o_rx_error_count + 8'd1;
        end
    end

    // Link activity: hold after each new good command
    localparam int lpHOLD_W = $clog2(pACTIVE_HOLD_CYCLES + 1);
    logic [lpHOLD_W-1:0] active_cntr;
    logic                cmd_valid_d;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            active_cntr <= '0;
            cmd_valid_d <= 1'b0;
        end else begin
            cmd_valid_d <= o_cmd_valid;
            if (o_cmd_valid && !cmd_valid_d) begin
                active_cntr <= lpHOLD_W'(pACTIVE_HOLD_CYCLES);
            end else if (active_cntr != '0) begin
                active_cntr <= active_cntr - 1'b1;
            end
        end
    end
    assign o_link_active = (active_cntr != '0);

endmodule

`default_nettype wire
