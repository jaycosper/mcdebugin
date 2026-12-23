`timescale 1ns / 1ps
`default_nettype none

// Top level of the golden (updater) image for the Trion pod (pod/docs/fw-update.md). It sits at
// flash address 0, loads at every power-up and either boots the application (image 1) or stays to
// rewrite it over the console link. Pins, PLL, LVDS and the reconfiguration block come from
// make_peri.py --design golden: the same sys_clk and link pins as top_efx, the configuration flash
// as user I/O, and the translator controls on the application's balls, held off (OE_n high) so the
// target sees nothing and CDI1 (also /WR behind the bus translator) is free for the flash.
module top_golden
    import version_pkg::*;
(
    input wire i_sys_clk,    // 125 MHz from the Interface Designer PLL
    input wire i_rc_clk,     // 62.5 MHz, same PLL: the reconfiguration block's clock
    input wire i_pll_locked,

    // console cable
    input  wire  i_link_rx,
    output logic o_link_tx,
    output logic o_link_tx2,  // same data, USB-C TX2

    // configuration flash
    output logic o_fl_ss_n,
    output logic o_fl_sck,
    output logic o_fl_mosi,
    input  wire  i_fl_miso,

    // reconfiguration block
    output logic [1:0] o_rc_cbsel,
    output logic       o_rc_ena,
    output logic       o_rc_config,
    input  wire        i_rc_error,

    // board supervisor /MR (FW_BOOT restart): open drain, driven low only while o_mr_n_oe; the
    // OE register powers up 0, so a blank or starting FPGA never pulls it
    input  wire  i_mr_n_in,
    output logic o_mr_n_out,
    output logic o_mr_n_oe,

    // translators off
    output logic o_xlat_dir_d,
    output logic o_xlat_oe_n_d,
    output logic o_xlat_dir_bus,
    output logic o_xlat_oe_n_bus,
    output logic o_xlat_oe_n_ctl,
    output logic o_led_n
);

    // reset released synchronously, two sys_clk after lock
    logic [1:0] rst_sync = '0;
    logic       sys_rst_n;
    always_ff @(posedge i_sys_clk or negedge i_pll_locked) begin
        if (!i_pll_locked) begin
            rst_sync <= '0;
        end else begin
            rst_sync <= {rst_sync[0], 1'b1};
        end
    end
    assign sys_rst_n = rst_sync[1];

    logic [1:0] rc_cbsel;
    logic       rc_ena;
    logic       rc_config;

    // ERROR from the reconfiguration block, into sys_clk for FW_INFO
    logic [1:0] rc_error_sync = '0;
    always_ff @(posedge i_sys_clk) begin
        rc_error_sync <= {rc_error_sync[0], i_rc_error};
    end

    // Reconfiguration block interface: AN 010 limits its CLK to 100 MHz, so it latches CBSEL/ENA
    // on i_rc_clk (62.5 MHz = sys_clk / 2 from the same PLL VCO, phase 0, so the sys_clk ->
    // i_rc_clk path is an ordinary timed 8 ns path). reconfig_ctl holds CBSEL 2048 sys_clk and
    // ENA 16 sys_clk before CONFIG; one i_rc_clk register stage keeps that order.
    logic [3:0] rc_q = '0;  // {config, ena, cbsel}
    always_ff @(posedge i_rc_clk) begin
        rc_q <= {rc_config, rc_ena, rc_cbsel};
    end
    assign {o_rc_config, o_rc_ena, o_rc_cbsel} = rc_q;

    pod_golden u_pod_golden (
        .i_clk       (i_sys_clk),
        .i_rst_n     (sys_rst_n),
        .i_fw_version(lpFW_VERSION),
        .i_git_hash  (lpGIT_ID),
        .i_link_rx   (i_link_rx),
        .o_link_tx   (o_link_tx),
        .o_fl_ss_n   (o_fl_ss_n),
        .o_fl_sck    (o_fl_sck),
        .o_fl_mosi   (o_fl_mosi),
        .i_fl_miso   (i_fl_miso),
        .o_rc_cbsel  (rc_cbsel),
        .o_rc_ena    (rc_ena),
        .o_rc_config (rc_config),
        .i_rc_error  (rc_error_sync[1]),
        .o_mr_pull   (o_mr_n_oe),
        .o_led_n     (o_led_n)
    );

    assign o_mr_n_out = 1'b0;
    logic unused_mr_n;
    assign unused_mr_n = i_mr_n_in;

    assign o_link_tx2      = o_link_tx;
    assign o_xlat_dir_d    = 1'b0;
    assign o_xlat_oe_n_d   = 1'b1;
    assign o_xlat_dir_bus  = 1'b0;
    assign o_xlat_oe_n_bus = 1'b1;
    assign o_xlat_oe_n_ctl = 1'b1;

endmodule

`default_nettype wire
