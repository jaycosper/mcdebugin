`timescale 1ns / 1ps
`default_nettype none

// ---------------------------------------------------------------------------
// SIMULATION-ONLY behavioral models of the Soft LVDS IP in ip/softlvds_tx and
// ip/softlvds_rx (external-PLL mode, x10 serialization, DDR on the fast clock).
// Not synthesizable and not bit-exact with the vendor netlist: the pair is
// self-consistent (tx_in[9] is sent first, rx_out[9] is the earliest bit
// received) which is all the link layer depends on.
//
// One bit is moved on every edge of the fast clock (DDR), so at 125 MHz the
// line rate is 250 Mbps and a 10-bit word takes 5 fast clocks = 1 frame clock.
// ---------------------------------------------------------------------------

module softlvds_tx (
    input  wire       tx_inclock,     // fast clock (DDR)
    input  wire       tx_syncclock,   // frame clock (= tx_inclock / 5)
    input  wire       tx_data_reset,
    input  wire [9:0] tx_in,
    output logic      tx_out
);
    logic [9:0] hold = '0;
    logic [9:0] shreg = '0;
    int bit_cnt = 0;

    always @(posedge tx_syncclock) hold <= tx_in;

    always @(posedge tx_inclock or negedge tx_inclock) begin
        if (tx_data_reset) begin
            shreg   <= '0;
            bit_cnt <= 0;
            tx_out  <= 1'b0;
        end else begin
            if (bit_cnt == 0) begin
                tx_out <= hold[9];
                shreg  <= {hold[8:0], 1'b0};
            end else begin
                tx_out <= shreg[9];
                shreg  <= {shreg[8:0], 1'b0};
            end
            bit_cnt <= (bit_cnt == 9) ? 0 : bit_cnt + 1;
        end
    end
endmodule

module softlvds_rx (
    input  wire        rx_inclock,     // fast clock (DDR)
    input  wire  [0:0] rx_in,
    output logic [9:0] rx_out,         // free-running window; sample on frame clock
    input  wire        rx_data_reset,
    input  wire        rx_data_align   // rising edge = slip one bit
);
    logic [19:0] hist = '0;  // hist[0] = most recent bit
    int slip = 0;            // 0..9 bit delay, like the IP's bitslip counter
    logic [1:0] align_sync = '0;
    logic align_d = 1'b0;

    always @(posedge rx_inclock or negedge rx_inclock) begin
        if (rx_data_reset) hist <= '0;
        else hist <= {hist[18:0], rx_in[0]};
    end

    always @(posedge rx_inclock) begin
        align_sync <= {align_sync[0], rx_data_align};
        align_d    <= align_sync[1];
        if (align_sync[1] && !align_d) slip <= (slip == 9) ? 0 : slip + 1;
    end

    assign rx_out = hist[slip+:10];
endmodule

`default_nettype wire
