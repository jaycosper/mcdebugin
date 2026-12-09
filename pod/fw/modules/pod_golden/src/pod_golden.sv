`timescale 1ns / 1ps
`default_nettype none

// Core of the golden (updater) image (pod/docs/fw-update.md): the console link (pod_protocol),
// the updater (fw_updater), the configuration flash master (spi_flash) and the reconfiguration
// trigger (reconfig_ctl). No target logic: the translators stay off in top_golden.
//
// LED: on during the power-up checks, then a slow blink while an automatic boot is still
// possible and a fast blink once an FW_* command has kept the pod in the updater.
module pod_golden
    import protocol_pkg::*;
#(
    parameter int pAUTOBOOT   = 12_500_000,   // boot window after the checks, 100 ms
    parameter int pFL_TIMEOUT = 375_000_000,  // 3 s
    parameter int pRC_DELAY   = 2048          // response drain before reconfiguration
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire [23:0] i_fw_version,
    input wire [31:0] i_git_hash,

    input  wire  i_link_rx,
    output logic o_link_tx,

    // configuration flash (SS_N, CCK, CDI0, CDI1 as user I/O)
    output logic o_fl_ss_n,
    output logic o_fl_sck,
    output logic o_fl_mosi,
    input  wire  i_fl_miso,

    // reconfiguration block (Interface Designer "RU")
    output logic [1:0] o_rc_cbsel,
    output logic       o_rc_ena,
    output logic       o_rc_config,
    input  wire        i_rc_error,

    output logic o_led_n
);

    localparam int lpAW = pPAYLOAD_ADDR_WIDTH;

    logic                 cmd_valid;
    header_t              cmd_hdr;
    logic                 cmd_complete;
    logic      [lpAW-1:0] cmd_rd_addr;
    msg_data_t            cmd_rd_data;
    logic                 rsp_wr_en;
    logic      [lpAW-1:0] rsp_wr_addr;
    msg_data_t            rsp_wr_data;
    header_t              rsp_hdr;
    logic                 rsp_ready;
    logic                 rsp_sent;
    logic [7:0] rx_err_cnt, cmd_err_cnt, rsp_err_cnt;

    pod_protocol #(
        .pCLK_HZ(125_000_000)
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
        .o_link_active    (),
        .o_rx_error_count (rx_err_cnt),
        .o_cmd_error_count(cmd_err_cnt),
        .o_rsp_error_count(rsp_err_cnt)
    );

    logic fl_start, fl_done, fl_timeout, fl_rd_valid, fl_wr_next;
    logic [ 2:0] fl_op;
    logic [23:0] fl_addr;
    logic [21:0] fl_len;
    logic [7:0] fl_rd_data, fl_wr_data;
    logic boot, ready, stay;

    fw_updater #(
        .pAUTOBOOT(pAUTOBOOT)
    ) u_fw_updater (
        .i_clk            (i_clk),
        .i_rst_n          (i_rst_n),
        .i_fw_version     (i_fw_version),
        .i_git_hash       (i_git_hash),
        .i_cmd_valid      (cmd_valid),
        .i_cmd_hdr        (cmd_hdr),
        .o_cmd_complete   (cmd_complete),
        .o_cmd_rd_addr    (cmd_rd_addr),
        .i_cmd_rd_data    (cmd_rd_data),
        .o_rsp_wr_en      (rsp_wr_en),
        .o_rsp_wr_addr    (rsp_wr_addr),
        .o_rsp_wr_data    (rsp_wr_data),
        .o_rsp_hdr        (rsp_hdr),
        .o_rsp_ready      (rsp_ready),
        .i_rsp_sent       (rsp_sent),
        .i_rx_error_count (rx_err_cnt),
        .i_cmd_error_count(cmd_err_cnt),
        .i_rsp_error_count(rsp_err_cnt),
        .o_fl_start       (fl_start),
        .o_fl_op          (fl_op),
        .o_fl_addr        (fl_addr),
        .o_fl_len         (fl_len),
        .i_fl_done        (fl_done),
        .i_fl_timeout     (fl_timeout),
        .i_fl_rd_valid    (fl_rd_valid),
        .i_fl_rd_data     (fl_rd_data),
        .i_fl_wr_next     (fl_wr_next),
        .o_fl_wr_data     (fl_wr_data),
        .i_reconfig_error (i_rc_error),
        .o_boot           (boot),
        .o_ready          (ready),
        .o_stay           (stay)
    );

    spi_flash #(
        .pDIV    (4),
        .pTIMEOUT(pFL_TIMEOUT)
    ) u_spi_flash (
        .i_clk     (i_clk),
        .i_rst_n   (i_rst_n),
        .i_start   (fl_start),
        .i_op      (fl_op),
        .i_addr    (fl_addr),
        .i_len     (fl_len),
        .o_busy    (),
        .o_done    (fl_done),
        .o_timeout (fl_timeout),
        .o_rd_valid(fl_rd_valid),
        .o_rd_data (fl_rd_data),
        .o_wr_next (fl_wr_next),
        .i_wr_data (fl_wr_data),
        .o_ss_n    (o_fl_ss_n),
        .o_sck     (o_fl_sck),
        .o_mosi    (o_fl_mosi),
        .i_miso    (i_fl_miso)
    );

    reconfig_ctl #(
        .pDELAY(pRC_DELAY)
    ) u_reconfig_ctl (
        .i_clk    (i_clk),
        .i_rst_n  (i_rst_n),
        .i_trigger(boot),
        .i_image  (2'd1),
        .o_cbsel  (o_rc_cbsel),
        .o_ena    (o_rc_ena),
        .o_config (o_rc_config),
        .o_busy   ()
    );

    logic [25:0] blink;
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            blink   <= '0;
            o_led_n <= 1'b1;
        end else begin
            blink   <= blink + 1'b1;
            o_led_n <= ready && (stay ? blink[23] : blink[25]);
        end
    end

endmodule

`default_nettype wire
