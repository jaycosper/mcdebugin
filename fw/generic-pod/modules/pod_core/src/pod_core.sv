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

    // target supply (tgt_power at the top level; tie to 0 when not measured)
    input wire        i_tgt_pwr_ok,
    input wire [15:0] i_tgt_mv,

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
    // per-master requests
    logic c_req_valid, t_req_valid;
    bus_op_t c_req_op, t_req_op;
    logic [15:0] c_req_addr, t_req_addr;
    logic [7:0] c_req_wdata, t_req_wdata;
    // test control and status
    logic t_start, t_fixed, t_stop_on_err, t_walt, t_stop, test_busy;
    test_kind_t t_kind, ts_kind;
    logic [15:0] t_base, t_passes;
    logic [16:0] t_count;
    logic [ 1:0] t_space;
    logic [ 2:0] t_ram_tests;
    logic [31:0] t_seed;
    logic [ 7:0] t_wvalue;
    logic ts_done, ts_err_stopped, ts_crc_changed;
    logic [31:0] ts_passes, ts_err_count, ts_first_err, ts_last_err, ts_crc_last, ts_crc_first;
    logic [31:0] ts_bs, ts_log_rd_data;
    logic [5:0] ts_log_count;
    logic [4:0] ts_log_rd_addr;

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
        .i_tgt_pwr_ok      (i_tgt_pwr_ok),
        .i_tgt_mv          (i_tgt_mv),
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
        .o_bus_req_valid   (c_req_valid),
        .i_bus_req_ready   (req_ready),
        .o_bus_req_op      (c_req_op),
        .o_bus_req_addr    (c_req_addr),
        .o_bus_req_wdata   (c_req_wdata),
        .i_bus_done        (done),
        .i_bus_rdata       (rdata),
        .i_bus_waits       (waits),
        .i_bus_wait_timeout(wait_timeout),
        .i_bus_clk_lost    (clk_lost),
        .o_test_start      (t_start),
        .o_test_kind       (t_kind),
        .o_test_base       (t_base),
        .o_test_count      (t_count),
        .o_test_space      (t_space),
        .o_test_fixed      (t_fixed),
        .o_test_passes     (t_passes),
        .o_test_ram_tests  (t_ram_tests),
        .o_test_stop_on_err(t_stop_on_err),
        .o_test_seed       (t_seed),
        .o_test_wvalue     (t_wvalue),
        .o_test_walt       (t_walt),
        .o_test_stop       (t_stop),
        .i_test_busy       (test_busy),
        .i_test_kind       (ts_kind),
        .i_test_done       (ts_done),
        .i_test_err_stopped(ts_err_stopped),
        .i_test_crc_changed(ts_crc_changed),
        .i_test_passes     (ts_passes),
        .i_test_err_count  (ts_err_count),
        .i_test_first_err  (ts_first_err),
        .i_test_last_err   (ts_last_err),
        .i_test_crc_last   (ts_crc_last),
        .i_test_crc_first  (ts_crc_first),
        .i_test_bs         (ts_bs),
        .i_test_log_count  (ts_log_count),
        .o_test_log_rd_addr(ts_log_rd_addr),
        .i_test_log_rd_data(ts_log_rd_data),
        .o_mode            (o_mode)
    );

    // ────────────────────────────────────────────────
    // Background test engine; owns the bus while busy
    // ────────────────────────────────────────────────
    pod_test u_pod_test (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_start       (t_start),
        .i_kind        (t_kind),
        .i_base        (t_base),
        .i_count       (t_count),
        .i_space       (t_space),
        .i_fixed       (t_fixed),
        .i_passes      (t_passes),
        .i_ram_tests   (t_ram_tests),
        .i_stop_on_err (t_stop_on_err),
        .i_seed        (t_seed),
        .i_wvalue      (t_wvalue),
        .i_walt        (t_walt),
        .i_stop        (t_stop),
        .i_src_internal(o_src_internal),
        .o_busy        (test_busy),
        .o_kind        (ts_kind),
        .o_done        (ts_done),
        .o_err_stopped (ts_err_stopped),
        .o_crc_changed (ts_crc_changed),
        .o_passes      (ts_passes),
        .o_err_count   (ts_err_count),
        .o_first_err   (ts_first_err),
        .o_last_err    (ts_last_err),
        .o_crc_last    (ts_crc_last),
        .o_crc_first   (ts_crc_first),
        .o_bs          (ts_bs),
        .o_log_count   (ts_log_count),
        .i_log_rd_addr (ts_log_rd_addr),
        .o_log_rd_data (ts_log_rd_data),
        .o_req_valid   (t_req_valid),
        .i_req_ready   (req_ready),
        .o_req_op      (t_req_op),
        .o_req_addr    (t_req_addr),
        .o_req_wdata   (t_req_wdata),
        .i_done        (done),
        .i_rdata       (rdata),
        .i_waits       (waits),
        .i_wait_timeout(wait_timeout),
        .i_clk_lost    (clk_lost)
    );

    // pod_cmd rejects bus commands (ERR_BUSY) while a test runs, so ownership is simply test_busy
    assign req_valid = test_busy ? t_req_valid : c_req_valid;
    assign req_op    = test_busy ? t_req_op : c_req_op;
    assign req_addr  = test_busy ? t_req_addr : c_req_addr;
    assign req_wdata = test_busy ? t_req_wdata : c_req_wdata;

endmodule

`default_nettype wire
