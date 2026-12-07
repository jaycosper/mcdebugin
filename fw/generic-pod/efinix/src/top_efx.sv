`timescale 1ns / 1ps
`default_nettype none

// Top level for the Efinix Trion pod, T20F169I4 (efinix/README.md): the pod of top_pod.sv, plus a
// T80pa core. Pins, PLL, LVDS and I/O registers are in the Interface Designer file from
// make_peri.py.
//
// What differs from top_pod.sv, because Trion's core has no tri-states and no ADC:
//   - Every target pin is three core ports, <name>_in / _out / _oe. The Interface Designer joins
//     them into one bidirectional GPIO with input, output and OE registers in the I/O cell. The
//     input register adds one sys_clk to every target input alike (CLK included), so sampling is
//     unchanged and the CLK-to-output latency grows by one cycle against top_pod.
//   - The PLL lives in the Interface Designer: sys_clk and its lock come in as core ports.
//   - The LVDS link and probe are Interface Designer LVDS blocks without (de)serializer; the core
//     sees ordinary single-bit signals.
//   - Target power: no on-chip ADC. An I2C ADC (ADS1015) measures the target +5 V through the
//     20k/10k divider; pod_hk reads it every 1 ms and tgt_power averages it, as with the MAX 10
//     ADC. pod_hk also drives the I2C I/O expander (TCA6408A) that carries the slow board
//     signals, to save FPGA pins (docs/pod-hardware.md):
//       P0 U6 OE_n (CPU inputs), P1 CLK translator DIR, P2 /RESET open-drain driver,
//       P3-P6 spare (inputs), P7 T80 sizing observation (until emulation mode exists)
//   - Translators (U5 split for /BUSREQ, docs/emulation.md section 4), five fast pins:
//       data group: DIR + OE_n; bus group (A0-A15, /MREQ /IORQ /RD /WR): OE_n; always-driven
//       control group (/M1 /RFSH /HALT /BUSACK): OE_n; one DIR shared by the bus and control
//       groups (they only ever turn around together, for the pin test). U6 DIR is tied to
//       "read" on the board.
//   - T80pa (MiSTer, VHDL) runs from sys_clk with its own rise/fall enables (every 16 clocks);
//     it is not wired into pod_core yet (emulation mode doesn't exist), so its bus outputs are
//     folded into expander bit 7 only to keep synthesis from removing it.
module top_efx
    import protocol_pkg::*, version_pkg::*;
(
    input wire i_sys_clk,    // 125 MHz from the Interface Designer PLL
    input wire i_pll_locked,

    // Handheld cable
    input  wire  i_link_rx,
    output logic o_link_tx,
    input  wire  i_probe,

    // I2C to the I/O expander and the ADC (open drain: *_out tied low, *_oe pulls the line)
    input  wire  i_i2c_scl_in,
    output logic o_i2c_scl_out,
    output logic o_i2c_scl_oe,
    input  wire  i_i2c_sda_in,
    output logic o_i2c_sda_out,
    output logic o_i2c_sda_oe,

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

    output logic o_xlat_dir_d,     // data translator DIR
    output logic o_xlat_oe_n_d,    // data translator OE_n
    output logic o_xlat_dir_bus,   // DIR shared by the bus and control groups
    output logic o_xlat_oe_n_bus,  // A0-A15, /MREQ /IORQ /RD /WR
    output logic o_xlat_oe_n_ctl,  // /M1 /RFSH /HALT /BUSACK
    output logic o_led_n
);

    localparam int lpG_DATA = 0;  // D0-D7
    localparam int lpG_BUS = 1;  // A0-A15, /MREQ /IORQ /RD /WR (float on a bus grant)
    localparam int lpG_CTL = 2;  // /M1 /RFSH /HALT /BUSACK (always driven)
    localparam int lpG_CIN = 3;  // CPU inputs (U6, OE_n on the expander)
    // tgt_c bits {/BUSACK, /HALT, /RFSH, /WR, /RD, /IORQ, /MREQ, /M1} in the bus group
    localparam logic [7:0] lpC_BUS = 8'b0001_1110;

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
    // Housekeeping I2C: I/O expander and target supply ADC
    // ────────────────────────────────────────────────
    logic [ 7:0] exp_out;
    logic        adc_valid;
    logic [11:0] adc_data;
    logic        tgt_pwr_ok;
    logic [15:0] tgt_mv;

    pod_hk #(
        .pEXP_OUT_MASK(8'h87)
    ) u_pod_hk (
        .i_clk      (sys_clk),
        .i_rst_n    (sys_rst_n),
        .i_exp_out  (exp_out),
        .o_scl_oe   (o_i2c_scl_oe),
        .o_sda_oe   (o_i2c_sda_oe),
        .i_sda      (i_i2c_sda_in),
        .o_adc_valid(adc_valid),
        .o_adc_data (adc_data),
        .o_exp_ok   (),
        .o_adc_ok   (),
        .o_exp_err  (),
        .o_adc_err  ()
    );
    assign o_i2c_scl_out = 1'b0;
    assign o_i2c_sda_out = 1'b0;

    // ADS1015 at +/-2.048 V: 1 mV per code, so 4096 codes = 4.096 V full scale; divider x3
    tgt_power #(
        .pVREF_MV  (4096),
        .pDIV_X1000(3000)
    ) u_tgt_power (
        .i_clk        (sys_clk),
        .i_rst_n      (sys_rst_n),
        .o_cmd_valid  (),
        .o_cmd_channel(),
        .o_cmd_sop    (),
        .o_cmd_eop    (),
        .i_cmd_ready  (1'b1),
        .i_rsp_valid  (adc_valid),
        .i_rsp_channel(5'd0),
        .i_rsp_data   (adc_data),
        .o_valid      (),
        .o_mv         (tgt_mv),
        .o_pwr_ok     (tgt_pwr_ok),
        .o_update     ()
    );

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
    logic [ 3:0] xlat_ready;

    pod_core u_pod_core (
        .i_clk         (sys_clk),
        .i_rst_n       (sys_rst_n),
        .i_fw_version  (lpFW_VERSION),
        .i_git_hash    (lpGIT_ID),
        .i_tgt_pwr_ok  (tgt_pwr_ok),
        .i_tgt_mv      (tgt_mv),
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
        .i_xlat_ready  ({xlat_ready[lpG_CTL], {2{xlat_ready[lpG_BUS]}}, xlat_ready[lpG_DATA]}),
        .o_link_active (link_active),
        .o_tgt_present (),
        .o_src_internal(),
        .o_mode        ()
    );

    // ────────────────────────────────────────────────
    // Translator sequencing (as top_pod.sv)
    // ────────────────────────────────────────────────
    // The bus and control groups always get the same request, so their sequencers step in lockstep
    // and their DIR outputs are equal: the board shares one DIR line between them.
    logic [3:0] xlat_drive, xlat_dir, xlat_oe_n, xlat_pad_oe;

    always_comb begin
        xlat_drive           = '0;
        xlat_drive[lpG_DATA] = pt_active ? pt_drive : core_data_oe;
        xlat_drive[lpG_BUS]  = pt_active ? pt_drive : 1'b1;
        xlat_drive[lpG_CTL]  = pt_active ? pt_drive : 1'b1;
        xlat_drive[lpG_CIN]  = 1'b0;
    end

    tgt_xlat #(
        .pGROUPS(4),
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
    logic [3:0] xdir_q = '0, xoe_n_q = '1;

    logic [7:0] core_ctrl;
    assign core_ctrl = {
        1'b1, 1'b1, core_rfsh_n, core_wr_n, core_rd_n, core_iorq_n, core_mreq_n, core_m1_n
    };

    always_ff @(posedge sys_clk) begin
        xdir_q  <= xlat_dir;
        xoe_n_q <= xlat_oe_n;
    end

    assign o_tgt_a_out = pt_active ? pt_value[15:0] : core_addr;
    assign o_tgt_a_oe  = {16{xlat_pad_oe[lpG_BUS]}};
    assign o_tgt_d_out = pt_active ? pt_value[23:16] : core_data;
    assign o_tgt_d_oe  = {8{xlat_pad_oe[lpG_DATA]}};
    assign o_tgt_c_out = pt_active ? pt_value[31:24] : core_ctrl;
    logic [7:0] c_oe_bus, c_oe_ctl;
    assign c_oe_bus        = lpC_BUS & {8{xlat_pad_oe[lpG_BUS]}};
    assign c_oe_ctl        = ~lpC_BUS & {8{xlat_pad_oe[lpG_CTL]}};
    assign o_tgt_c_oe      = c_oe_bus | c_oe_ctl;
    assign o_xlat_dir_d    = xdir_q[lpG_DATA];
    assign o_xlat_oe_n_d   = xoe_n_q[lpG_DATA];
    assign o_xlat_dir_bus  = xdir_q[lpG_BUS];
    assign o_xlat_oe_n_bus = xoe_n_q[lpG_BUS];
    assign o_xlat_oe_n_ctl = xoe_n_q[lpG_CTL];
    assign o_led_n         = !link_active;

    // Expander: P0 U6 OE_n, P1 CLK DIR (read), P2 /RESET driver (off), P7 T80 observation
    logic t80_obs;
    assign exp_out = {t80_obs, 4'b0000, 1'b0, 1'b0, xlat_oe_n[lpG_CIN]};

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
        t80_obs <= ^{t80_a, t80_do, t80_m1_n, t80_mreq_n, t80_iorq_n, t80_rd_n, t80_wr_n,
                     t80_rfsh_n, t80_halt_n, t80_busak_n};
    end

endmodule

`default_nettype wire
