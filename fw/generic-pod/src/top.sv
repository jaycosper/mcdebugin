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

    // Received command from host
    logic                                cmd_valid;
    header_t                             cmd_hdr;
    logic                                cmd_complete;
    logic      [pPAYLOAD_ADDR_WIDTH-1:0] cmd_rd_addr;
    msg_data_t                           cmd_rd_data;
    // Generated response to host
    logic                                rsp_wr_en;
    logic      [pPAYLOAD_ADDR_WIDTH-1:0] rsp_wr_addr;
    header_t                             rsp_hdr;
    logic                                rsp_ready;
    logic                                rsp_sent;
    // Link status
    logic                                link_active;
    logic      [                    7:0] rx_error_count;
    logic      [                    7:0] cmd_error_count;
    logic      [                    7:0] rsp_error_count;
    logic      [                    3:0] cmd_count;

    // Active low LEDs
    localparam logic LED_ON  = 1'b0;
    localparam logic LED_OFF = 1'b1;
    // switch 2: slow counter pattern; otherwise the number of commands received (low 4 bits)
    assign o_leds[4:1] = (sw_state[2]) ? counter[23:20] : ~cmd_count;
    assign o_leds[5]   = (link_active) ? LED_ON : LED_OFF;  // LED 5: good command recently

    // Testing loopback: echo each command as the response (copy the payload RAM, then send)
    typedef enum logic [1:0] {
        stIDLE,
        stCOPY,
        stRSP,
        stRSPSENT
    } test_sm_t;
    test_sm_t                             cstate;
    logic     [pPAYLOAD_LENGTH_WIDTH-1:0] copy_idx;

    assign cmd_rd_addr = copy_idx[pPAYLOAD_ADDR_WIDTH-1:0];

    always_ff @(posedge sys_clk) begin
        if (!sys_rst_n) begin
            cstate       <= stIDLE;
            copy_idx     <= '0;
            cmd_complete <= 1'b0;
            rsp_wr_en    <= 1'b0;
            rsp_wr_addr  <= '0;
            rsp_ready    <= 1'b0;
            rsp_hdr      <= '0;
            cmd_count    <= '0;
        end else begin
            cmd_complete <= 1'b0;
            rsp_ready    <= 1'b0;
            // payload word copy_idx is read this cycle and written to the response RAM next cycle
            rsp_wr_en    <= (cstate == stCOPY) && (copy_idx < cmd_hdr.payload_length);
            rsp_wr_addr  <= copy_idx[pPAYLOAD_ADDR_WIDTH-1:0];
            case (cstate)
                stIDLE: begin
                    copy_idx <= '0;
                    if (cmd_valid) begin
                        cstate <= stCOPY;
                    end
                end
                stCOPY: begin
                    if (copy_idx == cmd_hdr.payload_length) begin
                        cstate <= stRSP;  // the last write lands this cycle
                    end else begin
                        copy_idx <= copy_idx + 1'b1;
                    end
                end
                stRSP: begin
                    rsp_hdr      <= cmd_hdr;
                    rsp_ready    <= 1'b1;  // Indicate that response is ready to be sent
                    cmd_complete <= 1'b1;  // command copied; release it so o_cmd_valid drops
                    cmd_count    <= cmd_count + 1'b1;
                    cstate       <= stRSPSENT;
                end
                stRSPSENT: begin
                    if (rsp_sent) begin
                        cstate <= stIDLE;
                    end
                end
                default: begin
                    cstate <= stIDLE;
                end
            endcase
        end
    end

    pod_protocol u_pod_protocol (
        .i_clk            (sys_clk),
        .i_rst_n          (sys_rst_n),
        // serial link
        .i_link_rx        (i_lvds_rx),
        .o_link_tx        (o_lvds_tx),
        // command
        .o_cmd_valid      (cmd_valid),
        .o_cmd_hdr        (cmd_hdr),
        .i_cmd_complete   (cmd_complete),
        .i_cmd_rd_addr    (cmd_rd_addr),
        .o_cmd_rd_data    (cmd_rd_data),
        // response
        .i_rsp_wr_en      (rsp_wr_en),
        .i_rsp_wr_addr    (rsp_wr_addr),
        .i_rsp_wr_data    (cmd_rd_data),
        .i_rsp_hdr        (rsp_hdr),
        .i_rsp_ready      (rsp_ready),
        .o_rsp_sent       (rsp_sent),
        // status
        .o_link_active    (link_active),
        .o_rx_error_count (rx_error_count),
        .o_cmd_error_count(cmd_error_count),
        .o_rsp_error_count(rsp_error_count)
    );
endmodule

`default_nettype wire
