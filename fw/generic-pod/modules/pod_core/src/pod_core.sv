`timescale 1ns / 1ps
`default_nettype none

// Pod core: handheld link + command dispatcher + target clock front end + Z80 bus engine.
//
//   link -> pod_protocol -> pod_cmd -> z80_bus -> target bus pins
//                              |          ^
//                              v          | ce_rise / ce_fall
//                          tgt_clock <- target CLK
//
// All in the i_clk (sys_clk) domain. Target pins are as seen by the FPGA core: the top level adds
// the I/O cell registers, tri-state and level translation.
module pod_core
    import protocol_pkg::*;
#(
    parameter int pCLK_HZ             = 125_000_000,
    parameter int pBAUD               = 10_000_000,
    parameter int pACTIVE_HOLD_CYCLES = 2 ** 26
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire [23:0] i_fw_version,  // {major, minor, patch}
    input wire [31:0] i_git_hash,

    // handheld link
    input  wire  i_link_rx,
    output logic o_link_tx,

    // target
    input  wire         i_tgt_clk,
    output logic [15:0] o_addr,
    output logic [ 7:0] o_data,
    output logic        o_data_oe,
    output logic        o_m1_n,
    output logic        o_mreq_n,
    output logic        o_iorq_n,
    output logic        o_rd_n,
    output logic        o_wr_n,
    output logic        o_rfsh_n,
    input  wire  [ 7:0] i_data,
    input  wire         i_wait_n,

    // status
    output logic      o_link_active,
    output logic      o_tgt_present,
    output logic      o_src_internal,
    output pod_mode_t o_mode
);

    // ────────────────────────────────────────────────
    // Link
    // ────────────────────────────────────────────────
    logic cmd_valid, cmd_complete, rsp_wr_en, rsp_ready, rsp_sent;
    header_t cmd_hdr, rsp_hdr;
    logic [pPAYLOAD_ADDR_WIDTH-1:0] cmd_rd_addr, rsp_wr_addr;
    msg_data_t cmd_rd_data, rsp_wr_data;
    logic [7:0] rx_error_count, cmd_error_count, rsp_error_count;

    pod_protocol #(
        .pCLK_HZ            (pCLK_HZ),
        .pBAUD              (pBAUD),
        .pACTIVE_HOLD_CYCLES(pACTIVE_HOLD_CYCLES)
    ) u_pod_protocol (
        .i_clk            (i_clk),
        .i_rst_n          (i_rst_n),
        .i_link_rx        (i_link_rx),
        .o_link_tx        (o_link_tx),
        .o_cmd_valid      (cmd_valid),
        .o_cmd_hdr        (cmd_hdr),
        .i_cmd_complete   (cmd_complete),
        .i_cmd_rd_addr    (cmd_rd_addr),
        .o_cmd_rd_data    (cmd_rd_data),
        .i_rsp_wr_en      (rsp_wr_en),
        .i_rsp_wr_addr    (rsp_wr_addr),
        .i_rsp_wr_data    (rsp_wr_data),
        .i_rsp_hdr        (rsp_hdr),
        .i_rsp_ready      (rsp_ready),
        .o_rsp_sent       (rsp_sent),
        .o_link_active    (o_link_active),
        .o_rx_error_count (rx_error_count),
        .o_cmd_error_count(cmd_error_count),
        .o_rsp_error_count(rsp_error_count)
    );

    // ────────────────────────────────────────────────
    // Target clock
    // ────────────────────────────────────────────────
    clk_src_t        clk_src;
    logic     [31:0] nco_step;
    logic     [23:0] loss_timeout;
    logic clk_clear, ce_rise, ce_fall, tgt_lost, meas_valid, bus_busy;
    logic [15:0] glitch_count;
    logic [ 7:0] loss_count;
    logic [23:0] period_avg, high_avg, low_avg, period_min, period_max;

    tgt_clock #(
        .pCNT_W(24)
    ) u_tgt_clock (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_tgt_clk     (i_tgt_clk),
        .i_src_sel     (clk_src),
        .i_nco_step    (nco_step),
        .i_loss_timeout(loss_timeout),
        .i_bus_idle    (!bus_busy),
        .i_clear_counts(clk_clear),
        .o_ce_rise     (ce_rise),
        .o_ce_fall     (ce_fall),
        .o_src_internal(o_src_internal),
        .o_tgt_level   (),
        .o_tgt_present (o_tgt_present),
        .o_tgt_lost    (tgt_lost),
        .o_glitch      (),
        .o_glitch_count(glitch_count),
        .o_loss_count  (loss_count),
        .o_meas_valid  (meas_valid),
        .o_meas_update (),
        .o_period_avg  (period_avg),
        .o_high_avg    (high_avg),
        .o_low_avg     (low_avg),
        .o_period_min  (period_min),
        .o_period_max  (period_max)
    );

    // ────────────────────────────────────────────────
    // Bus engine
    // ────────────────────────────────────────────────
    logic req_valid, req_ready, done, wait_timeout, clk_lost;
    bus_op_t req_op;
    logic [15:0] req_addr, max_waits, waits;
    logic [7:0] req_wdata, ireg, rdata;

    z80_bus u_z80_bus (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_ce_rise     (ce_rise),
        .i_ce_fall     (ce_fall),
        .i_clk_lost    (tgt_lost),
        .i_req_valid   (req_valid),
        .o_req_ready   (req_ready),
        .i_req_op      (req_op),
        .i_req_addr    (req_addr),
        .i_req_wdata   (req_wdata),
        .i_max_waits   (max_waits),
        .i_ireg        (ireg),
        .o_done        (done),
        .o_rdata       (rdata),
        .o_waits       (waits),
        .o_wait_timeout(wait_timeout),
        .o_clk_lost    (clk_lost),
        .o_busy        (bus_busy),
        .o_tstate      (),
        .o_rreg        (),
        .o_addr        (o_addr),
        .o_data        (o_data),
        .o_data_oe     (o_data_oe),
        .o_m1_n        (o_m1_n),
        .o_mreq_n      (o_mreq_n),
        .o_iorq_n      (o_iorq_n),
        .o_rd_n        (o_rd_n),
        .o_wr_n        (o_wr_n),
        .o_rfsh_n      (o_rfsh_n),
        .i_data        (i_data),
        .i_wait_n      (i_wait_n)
    );

    // ────────────────────────────────────────────────
    // Command dispatcher
    // ────────────────────────────────────────────────
    pod_cmd #(
        .pCLK_HZ(pCLK_HZ)
    ) u_pod_cmd (
        .i_clk             (i_clk),
        .i_rst_n           (i_rst_n),
        .i_fw_version      (i_fw_version),
        .i_git_hash        (i_git_hash),
        .i_cmd_valid       (cmd_valid),
        .i_cmd_hdr         (cmd_hdr),
        .o_cmd_complete    (cmd_complete),
        .o_cmd_rd_addr     (cmd_rd_addr),
        .i_cmd_rd_data     (cmd_rd_data),
        .o_rsp_wr_en       (rsp_wr_en),
        .o_rsp_wr_addr     (rsp_wr_addr),
        .o_rsp_wr_data     (rsp_wr_data),
        .o_rsp_hdr         (rsp_hdr),
        .o_rsp_ready       (rsp_ready),
        .i_rsp_sent        (rsp_sent),
        .i_rx_error_count  (rx_error_count),
        .i_cmd_error_count (cmd_error_count),
        .i_rsp_error_count (rsp_error_count),
        .o_clk_src         (clk_src),
        .o_nco_step        (nco_step),
        .o_loss_timeout    (loss_timeout),
        .o_clk_clear       (clk_clear),
        .i_tgt_present     (o_tgt_present),
        .i_src_internal    (o_src_internal),
        .i_glitch_count    (glitch_count),
        .i_loss_count      (loss_count),
        .i_meas_valid      (meas_valid),
        .i_period_avg      (period_avg),
        .i_high_avg        (high_avg),
        .i_low_avg         (low_avg),
        .i_period_min      (period_min),
        .i_period_max      (period_max),
        .o_max_waits       (max_waits),
        .o_ireg            (ireg),
        .o_bus_req_valid   (req_valid),
        .i_bus_req_ready   (req_ready),
        .o_bus_req_op      (req_op),
        .o_bus_req_addr    (req_addr),
        .o_bus_req_wdata   (req_wdata),
        .i_bus_done        (done),
        .i_bus_rdata       (rdata),
        .i_bus_waits       (waits),
        .i_bus_wait_timeout(wait_timeout),
        .i_bus_clk_lost    (clk_lost),
        .o_mode            (o_mode)
    );

endmodule

`default_nettype wire
