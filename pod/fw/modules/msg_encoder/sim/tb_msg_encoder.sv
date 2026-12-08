`timescale 1ns / 1ps
`default_nettype none

// Testbench for msg_encoder: writes response payloads through the RAM write port, requests the
// response, and checks the transmitted byte stream (header with forced marker, payload, CRC; each
// word LSB first) against a reference. The byte sink takes a byte every other clock (the fastest
// the encoder supports: its CRC needs words >= 5 clocks apart; the UART is ~125 clocks per byte),
// or at random / UART-like intervals.
module tb_msg_encoder;
    import protocol_pkg::*;

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 5_000_000;
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    // ────────────────────────────────────────────────
    // DUT
    // ────────────────────────────────────────────────
    logic wr_en = 1'b0;
    logic [pPAYLOAD_ADDR_WIDTH-1:0] wr_addr = '0;
    msg_data_t wr_data = '0;
    header_t rsp_hdr = '0;
    logic rsp_ready = 1'b0, rsp_sent;
    logic [7:0] tx_data;
    logic tx_valid, tx_ready = 1'b0;
    logic [7:0] error_count;

    msg_encoder u_dut (
        .i_clk        (clk),
        .i_rst_n      (rst_n),
        .i_rsp_wr_en  (wr_en),
        .i_rsp_wr_addr(wr_addr),
        .i_rsp_wr_data(wr_data),
        .i_rsp_hdr    (rsp_hdr),
        .i_rsp_ready  (rsp_ready),
        .o_rsp_sent   (rsp_sent),
        .o_tx_data    (tx_data),
        .o_tx_valid   (tx_valid),
        .i_tx_ready   (tx_ready),
        .o_error_count(error_count)
    );

    // ────────────────────────────────────────────────
    // Byte sink: ready pattern selectable per test
    // ────────────────────────────────────────────────
    typedef enum {
        SINK_ALWAYS,
        SINK_RANDOM,
        SINK_UART
    } sink_mode_t;
    sink_mode_t sink_mode = SINK_ALWAYS;
    int uart_cntr = 0;
    logic [7:0] rx_bytes[$];
    int gaps_in_msg = 0;  // cycles with valid low between bytes of one message

    always @(posedge clk) begin
        if (tx_valid && tx_ready) rx_bytes.push_back(tx_data);
    end

    // ready: every other clock, random 50 % (never two clocks in a row), or one byte per 12-13
    // clocks (10 Mbit/s 8N1 at 125 MHz)
    always @(negedge clk) begin
        case (sink_mode)
            SINK_ALWAYS: tx_ready = !tx_ready;
            SINK_RANDOM: tx_ready = !tx_ready && 1'($urandom_range(0, 1));
            default: begin
                uart_cntr = (uart_cntr + 1) % 125;
                tx_ready  = (uart_cntr % 12 == 0) && uart_cntr != 120;
            end
        endcase
    end

    // ────────────────────────────────────────────────
    // Reference model
    // ────────────────────────────────────────────────
    int test_errors = 0;

    function automatic crc_t ref_crc(cmd_rsp_t m);
        logic [31:0] c = 32'hFFFF_FFFF;
        logic [31:0] w;
        for (int i = -1; i < int'(m.hdr.payload_length); i++) begin
            w = (i < 0) ? 32'(m.hdr) : m.payload[i];
            for (int b = 3; b >= 0; b--) begin
                c ^= {w[b*8+:8], 24'h0};
                repeat (8) c = c[31] ? ((c << 1) ^ 32'h04C1_1DB7) : (c << 1);
            end
        end
        return c;
    endfunction

    function automatic cmd_rsp_t make_rsp(int len, logic [7:0] tag);
        cmd_rsp_t m = '0;
        m.hdr.marker = pHEADER_MARKER_VALID;
        m.hdr.payload_length = 8'(len);
        m.hdr.tag = tag;
        m.hdr.cmd_rsp = 8'($urandom());
        for (int i = 0; i < len && i < pMAX_PAYLOAD_DW; i++) m.payload[i] = $urandom();
        m.crc = ref_crc(m);
        return m;
    endfunction

    // Send one response and check the bytes that come out
    task automatic send_and_check(cmd_rsp_t m, logic [7:0] marker_in = 8'h00);
        logic [31:0] w;
        int n = int'(m.hdr.payload_length);
        int t = 0;
        rx_bytes.delete();
        // load the payload RAM
        for (int i = 0; i < n; i++) begin
            @(negedge clk);
            wr_en   = 1'b1;
            wr_addr = pPAYLOAD_ADDR_WIDTH'(i);
            wr_data = m.payload[i];
        end
        @(negedge clk);
        wr_en = 1'b0;
        // request it (header marker is replaced by the encoder)
        rsp_hdr = m.hdr;
        rsp_hdr.marker = marker_in;
        rsp_ready = 1'b1;
        @(negedge clk);
        rsp_ready = 1'b0;
        rsp_hdr   = '0;  // the encoder must have latched it
        while (!rsp_sent && t < 100_000) begin
            @(posedge clk);
            t++;
        end
        if (!rsp_sent) begin
            $display("%0t: ERROR! tag %0d: o_rsp_sent never pulsed", $time, m.hdr.tag);
            test_errors++;
            return;
        end
        @(posedge clk);
        if (rx_bytes.size() != 4 * (n + 2)) begin
            $display("%0t: ERROR! tag %0d: %0d bytes sent, expected %0d", $time, m.hdr.tag,
                     rx_bytes.size(), 4 * (n + 2));
            test_errors++;
            return;
        end
        for (int i = -1; i <= n; i++) begin
            w = {rx_bytes[4*(i+1)+3], rx_bytes[4*(i+1)+2], rx_bytes[4*(i+1)+1], rx_bytes[4*(i+1)]};
            if (i < 0 && w != 32'(m.hdr)) begin
                $display("%0t: ERROR! header: expected %h got %h", $time, m.hdr, w);
                test_errors++;
            end else if (i >= 0 && i < n && w != m.payload[i]) begin
                $display("%0t: ERROR! tag %0d payload[%0d]: expected %h got %h", $time, m.hdr.tag,
                         i, m.payload[i], w);
                test_errors++;
            end else if (i == n && w != m.crc) begin
                $display("%0t: ERROR! tag %0d CRC: expected %h got %h", $time, m.hdr.tag, m.crc, w);
                test_errors++;
            end
        end
    endtask

    // valid must not drop inside a message (the handheld frames messages by line idle)
    logic in_msg = 1'b0;
    always @(posedge clk) begin
        if (rsp_ready) in_msg <= 1'b1;
        if (rsp_sent) in_msg <= 1'b0;
        if (in_msg && !tx_valid && !rsp_sent) gaps_in_msg++;
    end

    function automatic void check(bit cond, string msg);
        if (!cond) begin
            $display("%0t: ERROR! %s", $time, msg);
            test_errors++;
        end
    endfunction

    // ────────────────────────────────────────────────
    // Tests
    // ────────────────────────────────────────────────
    initial begin
        cmd_rsp_t m;
        int e0, g0;

        $dumpfile("tb_msg_encoder.vcd");
        $dumpvars(0, tb_msg_encoder);

        $display("┌──────────────────────────────┐");
        $display("│   Starting self-check test   │");
        $display("└──────────────────────────────┘");

        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        repeat (5) @(posedge clk);

        $display("Test 1: lengths 0, 1, max; sink always ready (1 byte per clock)");
        sink_mode = SINK_ALWAYS;
        send_and_check(make_rsp(0, 8'h01));
        send_and_check(make_rsp(1, 8'h02));
        send_and_check(make_rsp(pMAX_PAYLOAD_DW, 8'h03));

        $display("Test 2: marker field from the system is ignored (forced to %h)",
                 pHEADER_MARKER_VALID);
        send_and_check(make_rsp(2, 8'h10), 8'h00);
        send_and_check(make_rsp(2, 8'h11), 8'h5A);

        $display("Test 3: 20 random lengths, random backpressure");
        sink_mode = SINK_RANDOM;
        for (int i = 0; i < 20; i++) send_and_check(make_rsp($urandom_range(0, pMAX_PAYLOAD_DW), 8'(8'h20 + i)));

        $display("Test 4: 5 random lengths, UART-paced sink; no gaps inside a message");
        sink_mode = SINK_UART;
        g0 = gaps_in_msg;
        for (int i = 0; i < 5; i++) send_and_check(make_rsp($urandom_range(0, pMAX_PAYLOAD_DW), 8'(8'h40 + i)));
        check(gaps_in_msg == g0, $sformatf("tx_valid dropped %0d time(s) inside a message",
                                           gaps_in_msg - g0));

        $display("Test 5: oversize payload_length -> nothing sent, o_rsp_sent, error counted");
        sink_mode = SINK_ALWAYS;
        e0 = int'(error_count);
        rx_bytes.delete();
        m = make_rsp(0, 8'h50);
        @(negedge clk);
        rsp_hdr = m.hdr;
        rsp_hdr.payload_length = 8'(pMAX_PAYLOAD_DW + 1);
        rsp_ready = 1'b1;
        @(negedge clk);
        rsp_ready = 1'b0;
        repeat (3) @(posedge clk);
        check(rx_bytes.size() == 0, $sformatf("%0d bytes sent for an oversize response",
                                              rx_bytes.size()));
        check(int'(error_count) == e0 + 1, "oversize response not counted");
        send_and_check(make_rsp(3, 8'h51));  // and the encoder still works

        // Final report
        $display("");
        $display("Tests completed at %0t", $time);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

endmodule

`default_nettype wire
