// Top level for the pod board: MAX 10 10M16SAU169C8G plugged into the target's Z80 socket.
// Board: pod/docs/pod-hardware.md; balls: pod/docs/pod-pinout.md, prj/pins_pod_u169.tcl; timing:
// prj/top_pod.sdc. The dev-kit top level is top.sv; BOARD=pod in make selects this one.
//
// Target pins go through five SN74LVC245A translators (groups below) and a 74LVC1T45 for CLK.
// I/O-cell registers (assignments in pins_pod_u169.tcl):
//   - inputs: the first register of tgt_clock (CLK) and of z80_bus's sample history (D, /WAIT)
//     take the pin directly, so they are the I/O-cell input registers;
//   - outputs: every target-bound value, pin output enable and translator DIR/OE_n is registered
//     once here, in its I/O cell, so all pins switch on the same sys_clk edge.
`default_nettype none

module top_pod
    import protocol_pkg::*, version_pkg::*;
(
    input wire i_osc_clk,  // 50 MHz board oscillator

    // handheld cable (bank 3, LVDS)
    input  wire  i_link_rx,  // link receive (UART)
    output logic o_link_tx,  // link transmit (UART)
    input  wire  i_probe,    // probe level from the handheld (signature analysis)

    // target Z80 socket, through the translators
    inout wire [15:0] io_tgt_a,
    inout wire [ 7:0] io_tgt_d,
    inout wire        io_tgt_clk,
    inout wire        io_tgt_m1_n,
    inout wire        io_tgt_mreq_n,
    inout wire        io_tgt_iorq_n,
    inout wire        io_tgt_rd_n,
    inout wire        io_tgt_wr_n,
    inout wire        io_tgt_rfsh_n,
    inout wire        io_tgt_halt_n,
    inout wire        io_tgt_busack_n,
    inout wire        io_tgt_wait_n,
    inout wire        io_tgt_int_n,
    inout wire        io_tgt_nmi_n,
    inout wire        io_tgt_busreq_n,
    inout wire        io_tgt_reset_n,

    // translator control
    output logic [4:0] o_xlat_dir,   // 1 = A -> B (pod drives the target)
    output logic [4:0] o_xlat_oe_n,  // 1 = both sides Hi-Z
    output logic       o_clk_dir,    // CLK 74LVC1T45: 1 = pod drives the target CLK

    output logic o_led_n  // status LED, active low
);

    // Translator groups (index into o_xlat_*)
    localparam int lpG_DATA = 0;  // U2: D0-D7
    localparam int lpG_ALO  = 1;  // U3: A0-A7
    localparam int lpG_AHI  = 2;  // U4: A8-A15
    localparam int lpG_COUT = 3;  // U5: CPU outputs /M1 /MREQ /IORQ /RD /WR /RFSH /HALT /BUSACK
    localparam int lpG_CIN  = 4;  // U6: CPU inputs /WAIT /INT /NMI /BUSREQ /RESET

    // ────────────────────────────────────────────────
    // Clock and reset
    // ────────────────────────────────────────────────
    logic sys_clk, adc_clk, pll_locked;
    main_pll u_clk (
        .areset(1'b0),
        .inclk0(i_osc_clk),
        .c0    (adc_clk),    // 10 MHz: the ADC clock must be PLL counter C0
        .c1    (sys_clk),    // 125 MHz
        .locked(pll_locked)
    );

    // reset released synchronously, two sys_clk after lock
    logic [1:0] rst_sync = '0;
    logic       sys_rst_n;
    always_ff @(posedge sys_clk or negedge pll_locked) begin
        if (!pll_locked) begin
            rst_sync <= '0;
        end else begin
            rst_sync <= {rst_sync[0], 1'b1};
        end
    end
    assign sys_rst_n = rst_sync[1];

    // ────────────────────────────────────────────────
    // Target supply: ADC on ANAIN1 (target +5 V through a 20 k / 10 k divider)
    // ────────────────────────────────────────────────
    // The translators are powered from the target's +5 V, so with the target off they are Hi-Z
    // whatever the FPGA does (pod-hardware.md decision 4); power good additionally keeps them
    // disabled until the target supply has settled.
    logic adc_cmd_valid, adc_cmd_sop, adc_cmd_eop, adc_cmd_ready, adc_rsp_valid;
    logic [4:0] adc_cmd_channel, adc_rsp_channel;
    logic [11:0] adc_rsp_data;
    logic        tgt_pwr_ok;
    logic [15:0] tgt_mv;

    tgt_adc u_tgt_adc (
        .clock_clk             (sys_clk),
        .reset_sink_reset_n    (sys_rst_n),
        .adc_pll_clock_clk     (adc_clk),
        .adc_pll_locked_export (pll_locked),
        .command_valid         (adc_cmd_valid),
        .command_channel       (adc_cmd_channel),
        .command_startofpacket (adc_cmd_sop),
        .command_endofpacket   (adc_cmd_eop),
        .command_ready         (adc_cmd_ready),
        .response_valid        (adc_rsp_valid),
        .response_channel      (adc_rsp_channel),
        .response_data         (adc_rsp_data),
        .response_startofpacket(),
        .response_endofpacket  ()
    );

    tgt_power #(
        .pCLK_HZ   (125_000_000),
        .pVREF_MV  (3300),
        .pDIV_X1000(3000)
    ) u_tgt_power (
        .i_clk        (sys_clk),
        .i_rst_n      (sys_rst_n),
        .o_cmd_valid  (adc_cmd_valid),
        .o_cmd_channel(adc_cmd_channel),
        .o_cmd_sop    (adc_cmd_sop),
        .o_cmd_eop    (adc_cmd_eop),
        .i_cmd_ready  (adc_cmd_ready),
        .i_rsp_valid  (adc_rsp_valid),
        .i_rsp_channel(adc_rsp_channel),
        .i_rsp_data   (adc_rsp_data),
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
    logic core_halt_n, core_busak_n, core_bus_float;
    logic link_active;
    logic pt_active, pt_drive;
    logic [31:0] pt_value;
    logic [ 4:0] xlat_ready;

    pod_core u_pod_core (
        .i_clk(sys_clk),
        .i_rst_n(sys_rst_n),
        .i_fw_version(lpFW_VERSION),
        .i_git_hash(lpGIT_ID),
        .i_tgt_pwr_ok(tgt_pwr_ok),
        .i_tgt_mv(tgt_mv),
        .i_link_rx(i_link_rx),
        .o_link_tx(o_link_tx),
        .i_tgt_clk(io_tgt_clk),
        .o_addr(core_addr),
        .o_data(core_data),
        .o_data_oe(core_data_oe),
        .o_m1_n(core_m1_n),
        .o_mreq_n(core_mreq_n),
        .o_iorq_n(core_iorq_n),
        .o_rd_n(core_rd_n),
        .o_wr_n(core_wr_n),
        .o_rfsh_n(core_rfsh_n),
        .o_halt_n(core_halt_n),
        .o_busak_n(core_busak_n),
        .o_bus_float(core_bus_float),
        .o_tgt_reset(),  // no /RESET driver on this board
        .i_data(io_tgt_d),
        .i_wait_n(io_tgt_wait_n),
        .i_pad_addr(io_tgt_a),
        .i_pad_ctrl({
            io_tgt_busack_n,
            io_tgt_halt_n,
            io_tgt_rfsh_n,
            io_tgt_wr_n,
            io_tgt_rd_n,
            io_tgt_iorq_n,
            io_tgt_mreq_n,
            io_tgt_m1_n
        }),
        .i_int_n(io_tgt_int_n),
        .i_nmi_n(io_tgt_nmi_n),
        .i_reset_n(io_tgt_reset_n),
        .i_busreq_n(io_tgt_busreq_n),
        .i_probe(i_probe),
        .o_pt_active(pt_active),
        .o_pt_drive(pt_drive),
        .o_pt_value(pt_value),
        .i_xlat_ready(xlat_ready[3:0]),
        .o_link_active(link_active),
        .o_tgt_present(),
        .o_src_internal(),
        .o_mode(),
        .o_enter_updater()  // no field update on MAX 10 (FW_ENTER_UPDATER: NOT_IMPL)
    );

    // ────────────────────────────────────────────────
    // Translator sequencing
    // ────────────────────────────────────────────────
    // Test mode: address and CPU outputs driven, CPU inputs read, data driven only for writes.
    // The pin test turns the four output groups (data, address, CPU outputs) together.
    // RUN, bus granted: U5 carries all CPU outputs under one OE_n on this board, so the address
    // and CPU output groups all turn to "read" and /BUSACK is not seen by the target (pull-up):
    // /BUSREQ needs the split control group of the Trion pod (pod/docs/emulation.md section 4).
    logic [4:0] xlat_drive, xlat_dir, xlat_oe_n, xlat_pad_oe;

    always_comb begin
        xlat_drive           = '0;
        xlat_drive[lpG_DATA] = pt_active ? pt_drive : core_data_oe;
        xlat_drive[lpG_ALO]  = pt_active ? pt_drive : !core_bus_float;
        xlat_drive[lpG_AHI]  = pt_active ? pt_drive : !core_bus_float;
        xlat_drive[lpG_COUT] = pt_active ? pt_drive : !core_bus_float;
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
    // I/O-cell output registers
    // ────────────────────────────────────────────────
    // Power-up values keep everything off until the reset sequence has run (the OE_n lines also
    // have board pull-ups for the time before configuration).
    logic [15:0] a_q = '0, a_oe_q = '0;
    logic [7:0] d_q = '0, d_oe_q = '0;
    logic [7:0] c_q = '1, c_oe_q = '0;  // {/BUSACK, /HALT, /RFSH, /WR, /RD, /IORQ, /MREQ, /M1}
    logic [4:0] xdir_q = '0, xoe_n_q = '1;

    // /HALT and /BUSACK: inactive in test mode, from the CPU core in RUN
    logic [7:0] core_ctrl;
    assign core_ctrl = {
        core_busak_n,
        core_halt_n,
        core_rfsh_n,
        core_wr_n,
        core_rd_n,
        core_iorq_n,
        core_mreq_n,
        core_m1_n
    };

    always_ff @(posedge sys_clk) begin
        a_q     <= pt_active ? pt_value[15:0] : core_addr;
        a_oe_q  <= {{8{xlat_pad_oe[lpG_AHI]}}, {8{xlat_pad_oe[lpG_ALO]}}};
        d_q     <= pt_active ? pt_value[23:16] : core_data;
        d_oe_q  <= {8{xlat_pad_oe[lpG_DATA]}};
        c_q     <= pt_active ? pt_value[31:24] : core_ctrl;
        c_oe_q  <= {8{xlat_pad_oe[lpG_COUT]}};
        xdir_q  <= xlat_dir;
        xoe_n_q <= xlat_oe_n;
    end

    genvar i;
    generate
        for (i = 0; i < 16; i++) begin : g_addr_pins
            assign io_tgt_a[i] = a_oe_q[i] ? a_q[i] : 1'bz;
        end
        for (i = 0; i < 8; i++) begin : g_data_pins
            assign io_tgt_d[i] = d_oe_q[i] ? d_q[i] : 1'bz;
        end
    endgenerate
    assign io_tgt_m1_n     = c_oe_q[0] ? c_q[0] : 1'bz;
    assign io_tgt_mreq_n   = c_oe_q[1] ? c_q[1] : 1'bz;
    assign io_tgt_iorq_n   = c_oe_q[2] ? c_q[2] : 1'bz;
    assign io_tgt_rd_n     = c_oe_q[3] ? c_q[3] : 1'bz;
    assign io_tgt_wr_n     = c_oe_q[4] ? c_q[4] : 1'bz;
    assign io_tgt_rfsh_n   = c_oe_q[5] ? c_q[5] : 1'bz;
    assign io_tgt_halt_n   = c_oe_q[6] ? c_q[6] : 1'bz;
    assign io_tgt_busack_n = c_oe_q[7] ? c_q[7] : 1'bz;

    // CPU inputs and CLK are read only for now (driving the target CLK: requirements §9 item 12)
    assign io_tgt_wait_n   = 1'bz;
    assign io_tgt_int_n    = 1'bz;
    assign io_tgt_nmi_n    = 1'bz;
    assign io_tgt_busreq_n = 1'bz;
    assign io_tgt_reset_n  = 1'bz;
    assign io_tgt_clk      = 1'bz;
    assign o_clk_dir       = 1'b0;

    assign o_xlat_dir      = xdir_q;
    assign o_xlat_oe_n     = xoe_n_q;

    // LED on while commands arrive (pod_protocol's link-active hold)
    assign o_led_n         = !link_active;

endmodule

`default_nettype wire
