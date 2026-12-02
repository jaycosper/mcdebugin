`timescale 1ns / 1ps
`default_nettype none

// Testbench for msg_decoder: drives the byte stream directly (no UART), with byte spacing from
// one byte per two clocks (worst case for the byte-serial CRC) to UART-like gaps, and checks every
// accepted command's header and payload (read back through the RAM read port).
module tb_msg_decoder;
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
    logic [7:0] rx_data = '0;
    logic rx_valid = 1'b0, rx_idle = 1'b0;
    header_t cmd_hdr;
    logic cmd_valid, cmd_complete = 1'b0;
    logic [pPAYLOAD_ADDR_WIDTH-1:0] rd_addr = '0;
    msg_data_t rd_data;
    logic [7:0] error_count;

    msg_decoder u_dut (
        .i_clk         (clk),
        .i_rst_n       (rst_n),
        .i_rx_data     (rx_data),
        .i_rx_valid    (rx_valid),
        .i_rx_idle     (rx_idle),
        .o_cmd_hdr     (cmd_hdr),
        .o_cmd_valid   (cmd_valid),
        .i_cmd_complete(cmd_complete),
        .i_cmd_rd_addr (rd_addr),
        .o_cmd_rd_data (rd_data),
        .o_error_count (error_count)
    );

    // ────────────────────────────────────────────────
    // Reference model
    // ────────────────────────────────────────────────
    int test_errors = 0;
    int accepted = 0;

    // Independent CRC-32/MPEG-2 over header + payload words, each word MSB byte first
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

    function automatic cmd_rsp_t make_cmd(int len, logic [7:0] tag);
        cmd_rsp_t m = '0;
        m.hdr.marker = pHEADER_MARKER_VALID;
        m.hdr.payload_length = 8'(len);
        m.hdr.tag = tag;
        m.hdr.cmd_rsp = 8'($urandom());
        for (int i = 0; i < len && i < pMAX_PAYLOAD_DW; i++) m.payload[i] = $urandom();
        m.crc = ref_crc(m);
        return m;
    endfunction

    // Wire bytes: header, payload (payload_length words, capped at the buffer size), CRC; LSB first
    typedef logic [7:0] bytes_t[$];
    function automatic bytes_t to_bytes(cmd_rsp_t m, int nwords = -1);
        bytes_t q;
        int n = (nwords >= 0) ? nwords : int'(m.hdr.payload_length);
        logic [31:0] w;
        q.delete();  // the simulator keeps this local's contents between calls otherwise
        for (int i = -1; i <= n; i++) begin
            if (i < 0) w = 32'(m.hdr);
            else if (i == n) w = m.crc;
            else w = (i < pMAX_PAYLOAD_DW) ? m.payload[i] : 32'h0;
            for (int b = 0; b < 4; b++) q.push_back(w[b*8+:8]);
        end
        return q;
    endfunction

    cmd_rsp_t expected[$];
    bit hold_complete = 1'b0;  // keep the command (busy) instead of completing it

    // Check each accepted command: header, then read back every payload word
    initial begin
        forever begin
            @(posedge clk iff (rst_n && cmd_valid));
            accepted++;
            if (expected.size() == 0) begin
                $display("%0t: ERROR! unexpected command, tag %0d", $time, cmd_hdr.tag);
                test_errors++;
            end else begin
                automatic cmd_rsp_t e = expected.pop_front();
                if (cmd_hdr != e.hdr) begin
                    $display("%0t: ERROR! header: expected %h got %h", $time, e.hdr, cmd_hdr);
                    test_errors++;
                end else begin
                    for (int i = 0; i < int'(e.hdr.payload_length); i++) begin
                        @(negedge clk);
                        rd_addr = pPAYLOAD_ADDR_WIDTH'(i);
                        @(posedge clk);
                        #1;
                        if (rd_data != e.payload[i]) begin
                            $display("%0t: ERROR! tag %0d payload[%0d]: expected %h got %h", $time,
                                     e.hdr.tag, i, e.payload[i], rd_data);
                            test_errors++;
                        end
                    end
                end
            end
            while (hold_complete) @(posedge clk);
            repeat ($urandom_range(0, 8)) @(posedge clk);
            @(negedge clk);
            cmd_complete = 1'b1;
            @(negedge clk);
            cmd_complete = 1'b0;
        end
    end

    // ────────────────────────────────────────────────
    // Stimulus helpers
    // ────────────────────────────────────────────────
    int gap_min = 0, gap_max = 0;  // idle clocks between bytes

    task automatic send_bytes(bytes_t q);
        foreach (q[i]) begin
            @(negedge clk);
            rx_data  = q[i];
            rx_valid = 1'b1;
            @(negedge clk);
            rx_valid = 1'b0;
            repeat ($urandom_range(gap_min, gap_max)) @(negedge clk);
        end
    endtask

    task automatic send(cmd_rsp_t m, bit expect_ok = 1);
        if (expect_ok) expected.push_back(m);
        send_bytes(to_bytes(m));
    endtask

    task automatic idle();
        @(negedge clk);
        rx_idle = 1'b1;
        @(negedge clk);
        rx_idle = 1'b0;
    endtask

    task automatic wait_drain();
        int t = 0;
        while ((expected.size() != 0 || cmd_valid) && t < 100_000) begin
            #100;
            t += 100;
        end
        if (expected.size() != 0) begin
            $display("%0t: ERROR! %0d command(s) never accepted", $time, expected.size());
            test_errors += expected.size();
            expected.delete();
        end
        repeat (20) @(posedge clk);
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
        int e0, a0;
        cmd_rsp_t m;
        bytes_t q;

        $dumpfile("tb_msg_decoder.vcd");
        $dumpvars(0, tb_msg_decoder);

        $display("┌──────────────────────────────┐");
        $display("│   Starting self-check test   │");
        $display("└──────────────────────────────┘");

        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        idle();  // as uart_phy does after reset

        $display("Test 1: lengths 0, 1, max; bytes back to back (1 per clock)");
        send(make_cmd(0, 8'h01));
        send(make_cmd(1, 8'h02));
        send(make_cmd(pMAX_PAYLOAD_DW, 8'h03));
        wait_drain();
        check(error_count == 0, $sformatf("error count %0d after good commands", error_count));

        $display("Test 2: 20 random commands, UART-like byte spacing (10-14 clocks)");
        gap_min = 10;
        gap_max = 14;
        for (int i = 0; i < 20; i++) begin
            send(make_cmd($urandom_range(0, pMAX_PAYLOAD_DW), 8'(8'h10 + i)));
            wait_drain();
        end

        $display("Test 3: 8 commands back to back with no idle between, random spacing 0-3");
        gap_min = 0;
        gap_max = 3;
        for (int i = 0; i < 8; i++) begin
            send(make_cmd($urandom_range(0, 6), 8'(8'h30 + i)));
            @(posedge clk iff !cmd_valid);  // one command at a time, as the handheld does
        end
        wait_drain();
        check(error_count == 0, $sformatf("error count %0d after good commands", error_count));

        $display("Test 4: CRC error -> rejected and counted; next command OK");
        e0 = int'(error_count);
        a0 = accepted;
        m = make_cmd(5, 8'h40);
        m.payload[2] ^= 32'h0000_0100;  // corrupt after the CRC was computed
        send(m, 0);
        repeat (20) @(posedge clk);
        check(accepted == a0, "corrupted command was accepted");
        check(int'(error_count) == e0 + 1, "CRC error not counted");
        send(make_cmd(2, 8'h41));
        wait_drain();

        $display("Test 5: bad marker -> discarded until idle (following bytes ignored)");
        e0 = int'(error_count);
        a0 = accepted;
        m = make_cmd(3, 8'h50);
        m.hdr.marker = 8'h5A;
        m.crc = ref_crc(m);
        send(m, 0);
        send(make_cmd(1, 8'h51), 0);  // no idle in between: lost with the bad message
        repeat (20) @(posedge clk);
        check(accepted == a0, "command after a bad marker (no idle) was accepted");
        idle();
        send(make_cmd(1, 8'h52));
        wait_drain();
        check(int'(error_count) == e0 + 1, "bad marker not counted exactly once");

        $display("Test 6: oversize payload_length -> discarded until idle");
        e0 = int'(error_count);
        m = make_cmd(0, 8'h60);
        m.hdr.payload_length = 8'(pMAX_PAYLOAD_DW + 1);
        send_bytes(to_bytes(m, 4));
        idle();
        send(make_cmd(4, 8'h61));
        wait_drain();
        check(int'(error_count) == e0 + 1, "oversize length not counted exactly once");

        $display("Test 7: truncated messages (cut in header, payload, CRC) + idle -> dropped");
        for (int k = 0; k < 3; k++) begin
            // cut after: 2 header bytes, 1.5 payload words, 3 CRC bytes (6-word payload)
            automatic int cut[3] = '{2, 4 + 6, 4 + 4 * 6 + 3};
            e0 = int'(error_count);
            a0 = accepted;
            q  = to_bytes(make_cmd(6, 8'(8'h70 + k)));
            q  = q[0:cut[k]-1];
            send_bytes(q);
            idle();
            check(accepted == a0, $sformatf("truncated command (%0d bytes) was accepted", cut[k]));
            check(int'(error_count) == e0 + 1, $sformatf("truncation at byte %0d not counted",
                                                         cut[k]));
            send(make_cmd(3, 8'(8'h78 + k)));
            wait_drain();
        end

        $display("Test 8: idle between messages is not an error");
        e0 = int'(error_count);
        idle();
        idle();
        check(int'(error_count) == e0, "idle at a message boundary counted as an error");

        $display("Test 9: command while busy -> skipped by length, held command intact");
        hold_complete = 1'b1;
        m = make_cmd(8, 8'h90);
        send(m);
        @(posedge clk iff cmd_valid);
        e0 = int'(error_count);
        a0 = accepted;
        send(make_cmd(8, 8'h91), 0);  // skipped: same length, different payload
        repeat (20) @(posedge clk);
        check(int'(error_count) == e0 + 1, "busy skip not counted");
        // the held command must be unchanged
        expected.push_front(m);
        check(cmd_hdr == m.hdr, "held command header changed while busy");
        for (int i = 0; i < 8; i++) begin
            @(negedge clk);
            rd_addr = pPAYLOAD_ADDR_WIDTH'(i);
            @(posedge clk);
            #1;
            check(rd_data == m.payload[i], $sformatf("held payload[%0d] changed while busy", i));
        end
        void'(expected.pop_front());
        hold_complete = 1'b0;
        repeat (20) @(posedge clk);
        send(make_cmd(2, 8'h92));  // stream stayed aligned through the skip
        wait_drain();
        check(accepted == a0 + 1, "command after the busy skip was not accepted");

        // Final report
        $display("");
        $display("Tests completed at %0t: %0d commands accepted, %0d errors counted by DUT", $time,
                 accepted, error_count);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

endmodule

`default_nettype wire
