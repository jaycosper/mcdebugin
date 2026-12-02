// Top-level Verilog module for MAX10 EK-10M08E144 Development Kit
`default_nettype none

import protocol_pkg::*;

module top (
    input logic i_clk,    // Clock input
    input logic i_resetn, // reset input

    input  logic i_lvds_rx,  // link receive (UART over LVDS)
    output logic o_lvds_tx,  // link transmit (UART over LVDS)

    input  logic [5:1] i_switch,  // switch output
    output logic [5:1] o_leds     // LED output
);

    logic sys_clk, sys_rst_n;
    main_pll u_clk (
        .areset(!i_resetn),
        .inclk0(i_clk),
        .c0    (sys_clk),    // 125MHz
        .c1    (),           // 25MHz, unused since the UART link
        .locked(sys_rst_n)
    );

    logic [ 5:1] sw_state = 'h0;
    logic [23:0] counter = 0;  // 24-bit counter;

    // Instantiate the debounce module
    generate
        genvar g_index;
        for (g_index = 1; g_index <= 5; g_index++) begin : g_debounce_regs
            debounce #(
                .SYNC_STAGES  (3),
                .CLK_CYCLES_L2(8)
            ) u_sw_debounce (
                .i_clk   (sys_clk),
                .i_rst   (1'b0),
                .i_rst_n (sys_rst_n),
                .i_din   (i_switch[g_index]),
                .o_dout  (sw_state[g_index]),
                .o_onlow (),
                .o_onhigh()
            );
        end
    endgenerate

    always_ff @(posedge sys_clk) begin
        if (sw_state[1]) begin
            // increment counter on each clock cycle
            counter <= counter + 1'b1;
        end else begin
            // decrement counter on each clock cycle
            counter <= counter - 1'b1;
        end
    end

    // Pod core: link, command dispatcher, target clock front end, Z80 bus engine.
    // The dev kit has no target connector yet: the target CLK is tied low (the pod runs on its
    // internal clock), reads return 0xFF, /WAIT is inactive and the bus outputs are unused.
    localparam logic [23:0] lpFW_VERSION = 24'h00_01_00;  // 0.1.0
    localparam logic [31:0] lpGIT_HASH = 32'h0;  // TODO: from the generated version package

    logic      link_active;
    logic      tgt_present;
    logic      src_internal;
    pod_mode_t mode;

    pod_core u_pod_core (
        .i_clk         (sys_clk),
        .i_rst_n       (sys_rst_n),
        .i_fw_version  (lpFW_VERSION),
        .i_git_hash    (lpGIT_HASH),
        .i_link_rx     (i_lvds_rx),
        .o_link_tx     (o_lvds_tx),
        .i_tgt_clk     (1'b0),
        .o_addr        (),
        .o_data        (),
        .o_data_oe     (),
        .o_m1_n        (),
        .o_mreq_n      (),
        .o_iorq_n      (),
        .o_rd_n        (),
        .o_wr_n        (),
        .o_rfsh_n      (),
        .i_data        (8'hFF),
        .i_wait_n      (1'b1),
        .o_link_active (link_active),
        .o_tgt_present (tgt_present),
        .o_src_internal(src_internal),
        .o_mode        (mode)
    );

    // Active low LEDs
    localparam logic LED_ON  = 1'b0;
    localparam logic LED_OFF = 1'b1;
    // switch 2: slow counter pattern; otherwise LED1 internal clock, LED2 target clock present,
    // LEDs 3-4 pod mode
    assign o_leds[4:1] = (sw_state[2]) ? counter[23:20] : ~{mode[1:0], tgt_present, src_internal};
    assign o_leds[5]   = (link_active) ? LED_ON : LED_OFF;  // LED 5: good command recently
endmodule

`default_nettype wire
