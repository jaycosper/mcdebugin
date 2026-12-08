`timescale 1ns / 1ps
`default_nettype none

// Testbench for uart_phy.
//
// Two instances share a 125 MHz clock: u_a runs at the nominal 10 Mbit/s, u_b at a different
// baud rate set per build (lpB_BAUD) to check mismatch tolerance in both directions. The A->B line
// can be overridden to inject a break (framing error) and a short glitch.
module tb_uart_phy;

    localparam int lpCLK_HZ = 125_000_000;
    localparam int lpBAUD = 10_000_000;
    localparam int lpB_BAUD = 10_250_000;  // +2.5 %
    localparam int lpIDLE_BITS = 40;
    localparam real lpBIT_NS = 1.0e9 / lpBAUD;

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
    // DUTs and lines
    // ────────────────────────────────────────────────
    logic a_tx, b_tx, a2b_line;
    logic line_force_en = 1'b0, line_force_val = 1'b1;
    assign a2b_line = line_force_en ? line_force_val : a_tx;

    logic [7:0] a_tx_data = '0, b_tx_data = '0;
    logic a_tx_valid = 1'b0, b_tx_valid = 1'b0;
    logic a_tx_ready, b_tx_ready;
    logic [7:0] a_rx_data, b_rx_data;
    logic a_rx_valid, b_rx_valid, a_rx_err, b_rx_err, a_rx_idle, b_rx_idle;

    uart_phy #(
        .pCLK_HZ   (lpCLK_HZ),
        .pBAUD     (lpBAUD),
        .pIDLE_BITS(lpIDLE_BITS)
    ) u_a (
        .i_clk     (clk),
        .i_rst_n   (rst_n),
        .i_rx      (b_tx),
        .o_tx      (a_tx),
        .o_rx_data (a_rx_data),
        .o_rx_valid(a_rx_valid),
        .o_rx_err  (a_rx_err),
        .o_rx_idle (a_rx_idle),
        .i_tx_data (a_tx_data),
        .i_tx_valid(a_tx_valid),
        .o_tx_ready(a_tx_ready)
    );

    uart_phy #(
        .pCLK_HZ   (lpCLK_HZ),
        .pBAUD     (lpB_BAUD),
        .pIDLE_BITS(lpIDLE_BITS)
    ) u_b (
        .i_clk     (clk),
        .i_rst_n   (rst_n),
        .i_rx      (a2b_line),
        .o_tx      (b_tx),
        .o_rx_data (b_rx_data),
        .o_rx_valid(b_rx_valid),
        .o_rx_err  (b_rx_err),
        .o_rx_idle (b_rx_idle),
        .i_tx_data (b_tx_data),
        .i_tx_valid(b_tx_valid),
        .o_tx_ready(b_tx_ready)
    );

    // ────────────────────────────────────────────────
    // Monitors
    // ────────────────────────────────────────────────
    int test_errors = 0;
    logic [7:0] exp_at_b[$], exp_at_a[$];
    int b_frame_errs = 0, b_idles = 0, a_idles = 0, b_bytes = 0, a_bytes = 0;
    bit expect_b_err = 1'b0;

    always @(posedge clk) begin
        if (rst_n && b_rx_valid) begin
            if (b_rx_err) begin
                b_frame_errs++;
                if (!expect_b_err) begin
                    $display("%0t: ERROR! B: unexpected framing error (data %h)", $time, b_rx_data);
                    test_errors++;
                end
            end else if (exp_at_b.size() == 0) begin
                $display("%0t: ERROR! B: unexpected byte %h", $time, b_rx_data);
                test_errors++;
            end else begin
                automatic logic [7:0] e = exp_at_b.pop_front();
                b_bytes++;
                if (b_rx_data != e) begin
                    $display("%0t: ERROR! B: expected %h got %h", $time, e, b_rx_data);
                    test_errors++;
                end
            end
        end
        if (rst_n && a_rx_valid) begin
            if (a_rx_err || exp_at_a.size() == 0) begin
                $display("%0t: ERROR! A: unexpected byte %h (err %b)", $time, a_rx_data, a_rx_err);
                test_errors++;
            end else begin
                automatic logic [7:0] e = exp_at_a.pop_front();
                a_bytes++;
                if (a_rx_data != e) begin
                    $display("%0t: ERROR! A: expected %h got %h", $time, e, a_rx_data);
                    test_errors++;
                end
            end
        end
        if (rst_n && b_rx_idle) b_idles++;
        if (rst_n && a_rx_idle) a_idles++;
    end

    // ────────────────────────────────────────────────
    // Helpers
    // ────────────────────────────────────────────────
    task automatic a_send(logic [7:0] d);
        @(negedge clk);
        a_tx_data  = d;
        a_tx_valid = 1'b1;
        @(posedge clk iff a_tx_ready);
        @(negedge clk);
        a_tx_valid = 1'b0;
        exp_at_b.push_back(d);
    endtask

    task automatic b_send(logic [7:0] d);
        @(negedge clk);
        b_tx_data  = d;
        b_tx_valid = 1'b1;
        @(posedge clk iff b_tx_ready);
        @(negedge clk);
        b_tx_valid = 1'b0;
        exp_at_a.push_back(d);
    endtask

    task automatic wait_drain();
        int t = 0;
        while ((exp_at_b.size() != 0 || exp_at_a.size() != 0) && t < 200_000) begin
            #100;
            t += 100;
        end
        if (exp_at_b.size() != 0 || exp_at_a.size() != 0) begin
            $display("%0t: ERROR! %0d byte(s) never reached B, %0d never reached A", $time,
                     exp_at_b.size(), exp_at_a.size());
            test_errors += exp_at_b.size() + exp_at_a.size();
            exp_at_b.delete();
            exp_at_a.delete();
        end
    endtask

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
        int n0, t0;
        realtime start;

        $dumpfile("tb_uart_phy.vcd");
        $dumpvars(0, tb_uart_phy);

        $display("┌──────────────────────────────┐");
        $display("│   Starting self-check test   │");
        $display("└──────────────────────────────┘");

        repeat (10) @(posedge clk);
        rst_n = 1'b1;

        $display("Test 1: idle pulse after reset (line high %0d bit times)", lpIDLE_BITS);
        #(lpBIT_NS * (lpIDLE_BITS + 5));
        check(b_idles == 1 && a_idles == 1, $sformatf("idle pulses after reset: A=%0d B=%0d (expected 1)",
                                                      a_idles, b_idles));

        $display("Test 2: single bytes A->B (B is +2.5%% baud)");
        a_send(8'h00);
        a_send(8'hFF);
        a_send(8'h55);
        a_send(8'hAA);
        a_send(8'h01);
        a_send(8'h80);
        wait_drain();

        $display("Test 3: 512 back-to-back random bytes A->B, line rate");
        start = $realtime;
        for (int i = 0; i < 512; i++) a_send(8'($urandom()));
        wait_drain();
        $display("    512 bytes in %0.1f us (%0.2f Mbit/s of 8N1 frames)", ($realtime - start) / 1000.0,
                 512.0 * 10.0 * 1000.0 / ($realtime - start));

        $display("Test 4: 512 back-to-back random bytes B->A (A is -2.4%% relative)");
        for (int i = 0; i < 512; i++) b_send(8'($urandom()));
        wait_drain();

        $display("Test 5: full duplex, 256 bytes each way");
        fork
            for (int i = 0; i < 256; i++) a_send(8'($urandom()));
            for (int i = 0; i < 256; i++) b_send(8'($urandom()));
        join
        wait_drain();

        $display("Test 6: no idle pulse inside a back-to-back burst, one after it");
        n0 = b_idles;
        for (int i = 0; i < 64; i++) a_send(8'($urandom()));
        wait_drain();
        check(b_idles == n0, "idle pulse during a back-to-back burst");
        #(lpBIT_NS * (lpIDLE_BITS + 5));
        check(b_idles == n0 + 1, $sformatf("expected 1 idle pulse after the burst, got %0d",
                                           b_idles - n0));

        $display("Test 7: break (line low 2 frames) -> one framing error, then recovers");
        n0 = b_frame_errs;
        expect_b_err = 1'b1;
        @(negedge clk);
        line_force_val = 1'b0;
        line_force_en  = 1'b1;
        #(lpBIT_NS * 20);
        line_force_en = 1'b0;
        #(lpBIT_NS * 5);
        expect_b_err = 1'b0;
        check(b_frame_errs == n0 + 1, $sformatf("break gave %0d framing errors (expected 1)",
                                                b_frame_errs - n0));
        a_send(8'h3C);
        a_send(8'hC3);
        wait_drain();

        $display("Test 8: 30 ns low glitch on an idle line is ignored");
        t0 = b_bytes;
        @(negedge clk);
        line_force_val = 1'b0;
        line_force_en  = 1'b1;
        #30;
        line_force_en = 1'b0;
        #(lpBIT_NS * 15);
        check(b_bytes == t0, "glitch produced a byte");
        a_send(8'h5A);
        wait_drain();

        // Final report
        $display("");
        $display("Tests completed at %0t: B got %0d bytes, A got %0d bytes", $time, b_bytes, a_bytes);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

endmodule

`default_nettype wire
