// Top-level Verilog module for MAX10 EK-10M08E144 Development Kit
`default_nettype none

import protocol_pkg::*;
import version_pkg::*;

module top (
    input logic i_clk,    // Clock input
    input logic i_resetn, // reset input

    input  logic i_lvds_rx,  // link receive (3.3 V UART on the kit, Arduino D0)
    output logic o_lvds_tx,  // link transmit (3.3 V UART on the kit, Arduino D1)

    input  logic [5:1] i_switch,  // switch output
    output logic [5:1] o_leds     // LED output
);

    logic sys_clk, pll_locked;
    main_pll u_clk (
        .areset(!i_resetn),
        .inclk0(i_clk),
        .c0    (),           // 10 MHz, ADC clock (unused on the dev kit)
        .c1    (sys_clk),    // 125 MHz
        .locked(pll_locked)
    );

    // reset released synchronously, two sys_clk after lock (as in top_pod). PLL lock is
    // asynchronous to sys_clk; used directly as the synchronous reset, registers could leave reset
    // on different clocks.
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

    logic      link_active;
    logic      tgt_present;
    logic      src_internal;
    pod_mode_t mode;

    pod_core u_pod_core (
        .i_clk          (sys_clk),
        .i_rst_n        (sys_rst_n),
        .i_fw_version   (lpFW_VERSION),
        .i_git_hash     (lpGIT_ID),
        .i_tgt_pwr_ok   (1'b0),          // no target power sense on the dev kit
        .i_tgt_mv       (16'd0),
        .i_link_rx      (i_lvds_rx),
        .o_link_tx      (o_lvds_tx),
        .i_tgt_clk      (1'b0),
        .o_addr         (),
        .o_data         (),
        .o_data_oe      (),
        .o_m1_n         (),
        .o_mreq_n       (),
        .o_iorq_n       (),
        .o_rd_n         (),
        .o_wr_n         (),
        .o_rfsh_n       (),
        .o_halt_n       (),
        .o_busak_n      (),
        .o_bus_float    (),
        .o_tgt_reset    (),
        .i_data         (8'hFF),
        .i_wait_n       (1'b1),
        .i_pad_addr     (16'hFFFF),      // no target socket on the dev kit
        .i_pad_ctrl     (8'hFF),
        .i_int_n        (1'b1),
        .i_nmi_n        (1'b1),
        .i_reset_n      (1'b1),
        .i_busreq_n     (1'b1),
        .i_probe        (1'b0),
        .o_pt_active    (),
        .o_pt_drive     (),
        .o_pt_value     (),
        .i_xlat_ready   (4'hF),
        .o_link_active  (link_active),
        .o_tgt_present  (tgt_present),
        .o_src_internal (src_internal),
        .o_mode         (mode),
        .o_enter_updater()               // no field update on MAX 10 (FW_ENTER_UPDATER: NOT_IMPL)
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
