`timescale 1ns / 1ps
`default_nettype none

// Top level for an Efinix Trion T13F169I4 (efinix/README.md): the pod of top_pod.sv, plus a T80pa
// core. Pins, PLL, LVDS and I/O registers are in the Interface Designer file from make_peri.py.
//
// What differs from top_pod.sv, because Trion's core has no tri-states and no ADC:
//   - Every target pin is three core ports, <name>_in / _out / _oe. The Interface Designer joins
//     them into one bidirectional GPIO with input, output and OE registers in the I/O cell. The
//     input register adds one sys_clk to every target input alike (CLK included), so sampling is
//     unchanged and the CLK-to-output latency grows by one cycle against top_pod.
//   - The PLL lives in the Interface Designer: sys_clk and its lock come in as core ports.
//   - The LVDS link and probe are Interface Designer LVDS blocks without (de)serializer; the core
//     sees ordinary single-bit signals.
//   - Target power: no on-chip ADC. i_tgt_pwr_comp comes from an external comparator (target
//     +5 V above ~4.5 V); power good needs it high for 10 ms, as tgt_power does. GET_STATUS
//     reports 0 mV.
//   - T80pa (MiSTer, VHDL) runs from sys_clk with its own rise/fall enables (every 16 clocks);
//     it is not wired into pod_core yet (emulation mode doesn't exist), so its bus outputs are
//     folded into o_t80_obs only to keep synthesis from removing it.
module top_efx
    import protocol_pkg::*, version_pkg::*;
(
    input wire i_sys_clk,    // 125 MHz from the Interface Designer PLL
    input wire i_pll_locked,

    // Handheld cable
    input  wire  i_link_rx,
    output logic o_link_tx,
    input  wire  i_probe,

    // Target power good from an external comparator
    input wire i_tgt_pwr_comp,

    // Target Z80 pins, split for the Interface Designer's bidirectional GPIO
    input  wire  [15:0] i_tgt_a_in,
    output logic [15:0] o_tgt_a_out,
    output logic [15:0] o_tgt_a_oe,
    input  wire  [ 7:0] i_tgt_d_in,
    output logic [ 7:0] o_tgt_d_out,
    output logic [ 7:0] o_tgt_d_oe,
    // {/BUSACK, /HALT, /RFSH, /WR, /RD, /IORQ, /MREQ, /M1}
    input  wire  [ 7:0] i_tgt_c_in,
    output logic [ 7:0] o_tgt_c_out,
    output logic [ 7:0] o_tgt_c_oe,
    input  wire         i_tgt_clk_in,
    input  wire         i_tgt_wait_n_in,
    input  wire         i_tgt_int_n_in,
    input  wire         i_tgt_nmi_n_in,
    input  wire         i_tgt_busreq_n_in,
    input  wire         i_tgt_reset_n_in,

    output logic [4:0] o_xlat_dir,
    output logic [4:0] o_xlat_oe_n,
    output logic       o_clk_dir,
    output logic       o_led_n,
    output logic       o_t80_obs
);

    localparam int lpG_DATA = 0;
    localparam int lpG_ALO  = 1;
    localparam int lpG_AHI  = 2;
    localparam int lpG_COUT = 3;
    localparam int lpG_CIN  = 4;
    localparam int lpSETTLE = 1_250_000;  // 10 ms at 125 MHz

    logic sys_clk;
    assign sys_clk = i_sys_clk;

    // reset released synchronously, two sys_clk after lock
    logic [1:0] rst_sync = '0;
    logic       sys_rst_n;
    always_ff @(posedge sys_clk or negedge i_pll_locked) begin
        if (!i_pll_locked) begin
            rst_sync <= '0;
        end else begin
            rst_sync <= {rst_sync[0], 1'b1};
        end
    end
    assign sys_rst_n = rst_sync[1];

    // ────────────────────────────────────────────────
    // Target power good: comparator, synchronised, high for 10 ms
    // ────────────────────────────────────────────────
    logic [ 1:0] comp_sync;
    logic [20:0] settle;
    logic        tgt_pwr_ok;
    always_ff @(posedge sys_clk) begin
        if (!sys_rst_n) begin
            comp_sync  <= '0;
            settle     <= '0;
            tgt_pwr_ok <= 1'b0;
        end else begin
            comp_sync <= {comp_sync[0], i_tgt_pwr_comp};
            if (!comp_sync[1]) begin
                settle     <= '0;
                tgt_pwr_ok <= 1'b0;
            end else if (settle == 21'(lpSETTLE)) begin
                tgt_pwr_ok <= 1'b1;
            end else begin
                settle <= settle + 1'b1;
            end
        end
    end

    // ────────────────────────────────────────────────
    // Pod core
    // ────────────────────────────────────────────────
    logic [15:0] core_addr;
    logic [ 7:0] core_data;
    logic        core_data_oe;
    logic core_m1_n, core_mreq_n, core_iorq_n, core_rd_n, core_wr_n, core_rfsh_n;
    logic link_active;
    logic pt_active, pt_drive;
    logic [31:0] pt_value;
    logic [ 4:0] xlat_ready;

    pod_core u_pod_core (
        .i_clk         (sys_clk),
        .i_rst_n       (sys_rst_n),
        .i_fw_version  (lpFW_VERSION),
        .i_git_hash    (lpGIT_ID),
        .i_tgt_pwr_ok  (tgt_pwr_ok),
        .i_tgt_mv      (16'd0),
        .i_link_rx     (i_link_rx),
        .o_link_tx     (o_link_tx),
        .i_tgt_clk     (i_tgt_clk_in),
        .o_addr        (core_addr),
        .o_data        (core_data),
        .o_data_oe     (core_data_oe),
        .o_m1_n        (core_m1_n),
        .o_mreq_n      (core_mreq_n),
        .o_iorq_n      (core_iorq_n),
        .o_rd_n        (core_rd_n),
        .o_wr_n        (core_wr_n),
        .o_rfsh_n      (core_rfsh_n),
        .i_data        (i_tgt_d_in),
        .i_wait_n      (i_tgt_wait_n_in),
        .i_pad_addr    (i_tgt_a_in),
        .i_pad_ctrl    (i_tgt_c_in),
        .i_int_n       (i_tgt_int_n_in),
        .i_nmi_n       (i_tgt_nmi_n_in),
        .i_reset_n     (i_tgt_reset_n_in),
        .i_busreq_n    (i_tgt_busreq_n_in),
        .i_probe       (i_probe),
        .o_pt_active   (pt_active),
        .o_pt_drive    (pt_drive),
        .o_pt_value    (pt_value),
        .i_xlat_ready  (xlat_ready[3:0]),
        .o_link_active (link_active),
        .o_tgt_present (),
        .o_src_internal(),
        .o_mode        ()
    );

    // ────────────────────────────────────────────────
    // Translator sequencing (as top_pod.sv)
    // ────────────────────────────────────────────────
    logic [4:0] xlat_drive, xlat_dir, xlat_oe_n, xlat_pad_oe;

    always_comb begin
        xlat_drive           = '0;
        xlat_drive[lpG_DATA] = pt_active ? pt_drive : core_data_oe;
        xlat_drive[lpG_ALO]  = pt_active ? pt_drive : 1'b1;
        xlat_drive[lpG_AHI]  = pt_active ? pt_drive : 1'b1;
        xlat_drive[lpG_COUT] = pt_active ? pt_drive : 1'b1;
        xlat_drive[lpG_CIN]  = 1'b0;
    end

    tgt_xlat #(
        .pGROUPS(5),
        .pGAP   (1)
    ) u_tgt_xlat (
        .i_clk   (sys_clk),
        .i_rst_n (sys_rst_n),
        .i_enable(tgt_pwr_ok),
        .i_drive (xlat_drive),
        .o_dir   (xlat_dir),
        .o_oe_n  (xlat_oe_n),
        .o_pad_oe(xlat_pad_oe),
        .o_ready (xlat_ready)
    );

    // ────────────────────────────────────────────────
    // Target pin outputs: the I/O-cell output and OE registers (make_peri.py) are the register
    // stage, as FAST_OUTPUT_REGISTER is in top_pod. Translator DIR/OE_n stay in fabric registers
    // because those must power up "off" (the I/O-cell registers power up at 0).
    // ────────────────────────────────────────────────
    logic [4:0] xdir_q = '0, xoe_n_q = '1;

    logic [7:0] core_ctrl;
    assign core_ctrl = {
        1'b1, 1'b1, core_rfsh_n, core_wr_n, core_rd_n, core_iorq_n, core_mreq_n, core_m1_n
    };

    always_ff @(posedge sys_clk) begin
        xdir_q  <= xlat_dir;
        xoe_n_q <= xlat_oe_n;
    end

    assign o_tgt_a_out = pt_active ? pt_value[15:0] : core_addr;
    assign o_tgt_a_oe  = {{8{xlat_pad_oe[lpG_AHI]}}, {8{xlat_pad_oe[lpG_ALO]}}};
    assign o_tgt_d_out = pt_active ? pt_value[23:16] : core_data;
    assign o_tgt_d_oe  = {8{xlat_pad_oe[lpG_DATA]}};
    assign o_tgt_c_out = pt_active ? pt_value[31:24] : core_ctrl;
    assign o_tgt_c_oe  = {8{xlat_pad_oe[lpG_COUT]}};
    assign o_clk_dir   = 1'b0;
    assign o_xlat_dir  = xdir_q;
    assign o_xlat_oe_n = xoe_n_q;
    assign o_led_n     = !link_active;

    // ────────────────────────────────────────────────
    // T80pa, for sizing only
    // ────────────────────────────────────────────────
    logic [3:0] ce_div;
    logic ce_p, ce_n;
    always_ff @(posedge sys_clk) begin
        if (!sys_rst_n) begin
            ce_div <= '0;
            ce_p   <= 1'b0;
            ce_n   <= 1'b0;
        end else begin
            ce_div <= ce_div + 1'b1;
            ce_p   <= ce_div == 4'd0;
            ce_n   <= ce_div == 4'd8;
        end
    end

    logic [15:0] t80_a;
    logic [ 7:0] t80_do;
    logic t80_m1_n, t80_mreq_n, t80_iorq_n, t80_rd_n, t80_wr_n, t80_rfsh_n, t80_halt_n;
    logic t80_busak_n;

    T80pa #(
        .Mode(0)
    ) u_t80 (
        .RESET_n (sys_rst_n & i_tgt_reset_n_in),
        .CLK     (sys_clk),
        .CEN_p   (ce_p),
        .CEN_n   (ce_n),
        .WAIT_n  (i_tgt_wait_n_in),
        .INT_n   (i_tgt_int_n_in),
        .NMI_n   (i_tgt_nmi_n_in),
        .BUSRQ_n (i_tgt_busreq_n_in),
        .M1_n    (t80_m1_n),
        .MREQ_n  (t80_mreq_n),
        .IORQ_n  (t80_iorq_n),
        .RD_n    (t80_rd_n),
        .WR_n    (t80_wr_n),
        .RFSH_n  (t80_rfsh_n),
        .HALT_n  (t80_halt_n),
        .BUSAK_n (t80_busak_n),
        .OUT0    (1'b0),
        .A       (t80_a),
        .DI      (i_tgt_d_in),
        .DO      (t80_do),
        .REG     (),
        .DIRSet  (1'b0),
        .DIR     ('0),
        .SS_WZ_o (),
        .SS_NMI_o(),
        .SS_WZ_i (16'd0),
        .SS_NMI_i(1'b0),
        .SS_MC_o (),
        .SS_TS_o ()
    );

    always_ff @(posedge sys_clk) begin
        o_t80_obs <= ^{t80_a, t80_do, t80_m1_n, t80_mreq_n, t80_iorq_n, t80_rd_n, t80_wr_n,
                       t80_rfsh_n, t80_halt_n, t80_busak_n};
    end

endmodule

`default_nettype wire
