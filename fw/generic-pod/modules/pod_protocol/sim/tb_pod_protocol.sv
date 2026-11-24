`timescale 1ns / 1ps
`default_nettype none

// End-to-end testbench for pod_protocol.
//
//   TB host  --i_rsp-->  u_host (pod_protocol) --LVDS-->  u_dut (pod_protocol) --o_cmd--> echo
//   TB host  <--o_cmd--  u_host (pod_protocol) <--LVDS--  u_dut (pod_protocol) <--i_rsp-- echo
//
// The "host" is a second pod_protocol instance standing in for the main unit: its
// out-bound path carries commands, its in-bound path carries the pod's responses.
// The DUT runs the same echo loopback as src/top.sv. The serial link has a programmable bit delay (exercises the
// lvds_rxtx bit-slip alignment search) and can flip a single bit (exercises CRC). Link recovery is
// exercised by truncating a message burst (forcing an idle symbol mid-message) and by changing the
// line delay at run time (loss of lock and re-alignment).
//
// Vendor IP is replaced by the behavioral models in sim/models/.

module tb_pod_protocol;
    import protocol_pkg::*;

    // ────────────────────────────────────────────────
    // Clocks / reset: 125 MHz sys_clk, 25 MHz frame clock, rising edges aligned
    // ────────────────────────────────────────────────
    localparam int lpSYS_HALF_NS = 4;
    localparam int lpFRAME_HALF_NS = 20;

    logic sys_clk = 0;
    logic frame_clk = 0;
    logic rst_n = 0;
    always #(lpSYS_HALF_NS) sys_clk = ~sys_clk;
    always #(lpFRAME_HALF_NS) frame_clk = ~frame_clk;

    // Test timeout so a stalled sim terminates
    localparam longint lpTB_TEST_TIMEOUT_NS = 2_000_000;  // 2 ms
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    // ────────────────────────────────────────────────
    // Serial link model: programmable delay (in bits) + single-bit error injection
    // One bit per sys_clk edge (DDR) = 250 Mbps.
    // ────────────────────────────────────────────────
    logic host_tx, host_rx, dut_tx, dut_rx;
    logic [31:0] h2d_line = '0, d2h_line = '0;
    int link_delay_bits = 0;  // 0..31
    logic flip_h2d = 1'b0;  // XOR one bit into the host->pod line

    always @(posedge sys_clk or negedge sys_clk) begin
        h2d_line <= {h2d_line[30:0], host_tx};
        d2h_line <= {d2h_line[30:0], dut_tx};
    end
    assign dut_rx  = h2d_line[link_delay_bits] ^ flip_h2d;
    assign host_rx = d2h_line[link_delay_bits];

    // ────────────────────────────────────────────────
    // Host-side pod_protocol (stands in for the main unit)
    // ────────────────────────────────────────────────
    cmd_rsp_t host_tx_msg = '0;  // command to send
    logic host_tx_ready = 1'b0;
    logic host_tx_sent;
    cmd_rsp_t host_rx_msg;  // response received
    logic host_rx_valid;
    logic host_rx_complete = 1'b0;
    logic host_locked;
    logic host_lvds_clk;

    pod_protocol u_host (
        .i_clk         (sys_clk),
        .i_frame_clk   (frame_clk),
        .i_rst_n       (rst_n),
        .o_lvds_clk    (host_lvds_clk),
        .i_lvds_rx     (host_rx),
        .o_lvds_tx     (host_tx),
        .o_cmd_valid   (host_rx_valid),
        .o_cmd         (host_rx_msg),
        .i_cmd_complete(host_rx_complete),
        .i_rsp_ready   (host_tx_ready),
        .i_rsp         (host_tx_msg),
        .o_rsp_sent    (host_tx_sent),
        .o_link_locked (host_locked)
    );

    // ────────────────────────────────────────────────
    // DUT pod_protocol with echo loopback (mirrors src/top.sv)
    // ────────────────────────────────────────────────
    cmd_rsp_t dut_cmd, dut_rsp;
    logic dut_cmd_valid, dut_cmd_complete, dut_rsp_ready, dut_rsp_sent, dut_locked;
    logic dut_lvds_clk;

    pod_protocol u_dut (
        .i_clk         (sys_clk),
        .i_frame_clk   (frame_clk),
        .i_rst_n       (rst_n),
        .o_lvds_clk    (dut_lvds_clk),
        .i_lvds_rx     (dut_rx),
        .o_lvds_tx     (dut_tx),
        .o_cmd_valid   (dut_cmd_valid),
        .o_cmd         (dut_cmd),
        .i_cmd_complete(dut_cmd_complete),
        .i_rsp_ready   (dut_rsp_ready),
        .i_rsp         (dut_rsp),
        .o_rsp_sent    (dut_rsp_sent),
        .o_link_locked (dut_locked)
    );

    // Count pod loss-of-lock events (lock dropping after reset)
    int dut_lock_drops = 0;
    always @(negedge dut_locked) begin
        if (rst_n) dut_lock_drops++;
    end

    typedef enum logic [1:0] {
        stIDLE,
        stCMD,
        stRSP,
        stRSPSENT
    } echo_sm_t;
    echo_sm_t echo_state;

    always_ff @(posedge sys_clk) begin
        if (!rst_n) begin
            echo_state <= stIDLE;
            dut_cmd_complete <= 1'b0;
            dut_rsp_ready <= 1'b0;
            dut_rsp <= '0;
        end else begin
            dut_cmd_complete <= 1'b0;
            dut_rsp_ready <= 1'b0;
            case (echo_state)
                stIDLE: if (dut_cmd_valid) echo_state <= stCMD;
                stCMD: begin
                    dut_rsp <= dut_cmd;  // echo the command as the response
                    dut_cmd_complete <= 1'b1;  // command copied; release it (o_cmd_valid drops next cycle)
                    echo_state <= stRSP;
                end
                stRSP: begin
                    dut_rsp_ready <= 1'b1;
                    echo_state <= stRSPSENT;
                end
                stRSPSENT: begin
                    if (dut_rsp_sent) echo_state <= stIDLE;
                end
            endcase
        end
    end

    // ────────────────────────────────────────────────
    // Reference model + scoreboard
    // ────────────────────────────────────────────────
    int test_errors = 0;
    int test_num = 0;
    // Recovery phases: commands/responses with no scoreboard entry are counted, not errors
    bit loose = 1'b0;
    int stray_cmds = 0;
    int stray_rsps = 0;

    // Independent byte-wise CRC-32: poly 0x04C11DB7, init 0xFFFFFFFF, MSB-first, no final XOR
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

    function automatic int compare_msg(string where, cmd_rsp_t exp, cmd_rsp_t got);
        int errs = 0;
        if (got.hdr != exp.hdr) begin
            $display("%0t: ERROR! [%s] header: expected %h got %h", $time, where, exp.hdr, got.hdr);
            errs++;
        end else begin
            for (int i = 0; i < int'(exp.hdr.payload_length); i++) begin
                if (got.payload[i] != exp.payload[i]) begin
                    $display("%0t: ERROR! [%s] tag %0d payload[%0d]: expected %h got %h", $time,
                             where, exp.hdr.tag, i, exp.payload[i], got.payload[i]);
                    errs++;
                end
            end
        end
        if (got.crc != ref_crc(exp)) begin
            $display("%0t: ERROR! [%s] tag %0d CRC: expected %h got %h", $time, where,
                     exp.hdr.tag, ref_crc(exp), got.crc);
            errs++;
        end
        return errs;
    endfunction

    cmd_rsp_t exp_at_dut[$];  // commands the DUT should decode, in order
    cmd_rsp_t exp_at_host[$];  // responses the host should receive, in order
    int dut_cmd_count = 0;
    int host_rsp_count = 0;

    // DUT side: check every decoded command when it is presented
    logic dut_cmd_valid_d = 1'b0;
    always @(posedge sys_clk) begin
        dut_cmd_valid_d <= dut_cmd_valid;
        if (rst_n && dut_cmd_valid && !dut_cmd_valid_d) begin
            dut_cmd_count++;
            if (exp_at_dut.size() == 0) begin
                if (loose) begin
                    stray_cmds++;
                end else begin
                    $display("%0t: ERROR! [pod] unexpected command, tag %0d", $time, dut_cmd.hdr.tag);
                    test_errors++;
                end
            end else begin
                test_errors += compare_msg("pod", exp_at_dut.pop_front(), dut_cmd);
            end
        end
    end

    // Host side: accept every response, check it, and release it after a random delay
    initial begin
        forever begin
            @(posedge sys_clk);
            if (rst_n && host_rx_valid) begin
                host_rsp_count++;
                if (exp_at_host.size() == 0) begin
                    if (loose) begin
                        stray_rsps++;
                    end else begin
                        $display("%0t: ERROR! [host] unexpected response, tag %0d", $time,
                                 host_rx_msg.hdr.tag);
                        test_errors++;
                    end
                end else begin
                    test_errors += compare_msg("host", exp_at_host.pop_front(), host_rx_msg);
                end
                repeat ($urandom_range(0, 20)) @(posedge sys_clk);
                @(negedge sys_clk);
                host_rx_complete = 1'b1;
                @(negedge sys_clk);
                host_rx_complete = 1'b0;
                @(posedge sys_clk);
            end
        end
    end

    // ────────────────────────────────────────────────
    // Stimulus helpers
    // ────────────────────────────────────────────────
    function automatic cmd_rsp_t make_cmd(int len, logic [7:0] tag, logic [7:0] code);
        cmd_rsp_t m = '0;
        m.hdr.marker = pHEADER_MARKER_VALID;
        m.hdr.payload_length = 8'(len);
        m.hdr.tag = tag;
        m.hdr.cmd_rsp = code;
        for (int i = 0; i < len && i < pMAX_PAYLOAD_DW; i++) m.payload[i] = $urandom();
        m.crc = '0;  // computed by the encoder
        return m;
    endfunction

    // Hand one message to the host's encoder (same one-cycle i_rsp_ready pulse as top.sv)
    task automatic host_send(cmd_rsp_t m, bit expect_echo = 1);
        @(negedge sys_clk);
        host_tx_msg   = m;
        host_tx_ready = 1'b1;
        @(negedge sys_clk);
        host_tx_ready = 1'b0;
        if (expect_echo) begin
            exp_at_dut.push_back(m);
            exp_at_host.push_back(m);
        end
        for (int t = 0; t <= 2000; t++) begin
            @(posedge sys_clk);
            if (host_tx_sent) break;
            if (t == 2000) begin
                $display("%0t: ERROR! host encoder never reported o_rsp_sent (tag %0d)", $time,
                         m.hdr.tag);
                test_errors++;
            end
        end
    endtask

    // Wait until both scoreboards drain (or give up)
    task automatic wait_idle(int max_ns = 100_000);
        int t = 0;
        while ((exp_at_dut.size() != 0 || exp_at_host.size() != 0 || host_rx_valid) && t < max_ns) begin
            #100;
            t += 100;
        end
        if (exp_at_dut.size() != 0 || exp_at_host.size() != 0) begin
            $display("%0t: ERROR! %0d command(s) never reached the pod, %0d response(s) never reached the host",
                     $time, exp_at_dut.size(), exp_at_host.size());
            test_errors += exp_at_dut.size() + exp_at_host.size();
            exp_at_dut.delete();
            exp_at_host.delete();
        end
        #1000;  // let the link go idle
    endtask

    localparam int lpDELAYS[3] = '{2, 13, 8};  // run-time line delay changes for Test 11

    task automatic reset_and_lock(int delay_bits);
        int t = 0;
        rst_n = 1'b0;
        link_delay_bits = delay_bits;
        repeat (10) @(posedge frame_clk);
        rst_n = 1'b1;
        while (!(host_locked && dut_locked) && t < 50_000) begin
            @(posedge frame_clk);
            t += 2 * lpFRAME_HALF_NS;
        end
        if (!(host_locked && dut_locked)) begin
            $display("%0t: ERROR! link did not lock (delay %0d bits): host=%0b pod=%0d", $time,
                     delay_bits, host_locked, dut_locked);
            test_errors++;
        end else begin
            $display("    link delay %2d bits: locked after %0d ns", delay_bits, t);
        end
        repeat (20) @(posedge frame_clk);
    endtask

    // Flip one line bit host->pod, `after_ns` after the host starts a message
    task automatic flip_bit_during_next_msg(int after_ns);
        @(posedge sys_clk iff (u_host.u_stream_encoder.o_data.is_k &&
                               u_host.u_stream_encoder.o_data.data == pMESSAGE_START.data));
        #(after_ns);
        @(posedge sys_clk);
        flip_h2d = 1'b1;
        @(negedge sys_clk);
        flip_h2d = 1'b0;
    endtask

    // Replace the host's outgoing symbol with an idle (K28.5) `after_syms` symbols after the host
    // starts a message: the pod sees the burst end early (a truncated message), and the rest of the
    // message arrives outside any burst
    task automatic truncate_next_msg(int after_syms);
        @(posedge frame_clk iff (u_host.datain.is_k && u_host.datain.data == pMESSAGE_START.data));
        repeat (after_syms) @(posedge frame_clk);
        #1;
        force u_host.datain = pSYNC_STREAM;
        @(posedge frame_clk);
        #1;
        release u_host.datain;
    endtask

    // Wait for both ends to report lock (or give up)
    task automatic wait_locked(string why, int max_ns = 50_000);
        int t = 0;
        while (!(host_locked && dut_locked) && t < max_ns) begin
            @(posedge frame_clk);
            t += 2 * lpFRAME_HALF_NS;
        end
        if (!(host_locked && dut_locked)) begin
            $display("%0t: ERROR! link did not re-lock (%s): host=%0b pod=%0b", $time, why,
                     host_locked, dut_locked);
            test_errors++;
        end else begin
            $display("    %s: locked after %0d ns", why, t);
        end
        repeat (20) @(posedge frame_clk);
    endtask

    function automatic int dut_msg_errors();
        return int'(u_dut.u_msg_decoder.error_cntr);
    endfunction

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
        int err0;
        int start_cmds;
        int drops0;
        cmd_rsp_t m;

        $dumpfile("tb_pod_protocol.vcd");
        $dumpvars(0, tb_pod_protocol);

        $display("┌──────────────────────────────┐");
        $display("│   Starting self-check test   │");
        $display("└──────────────────────────────┘");

        test_num = 1;
        $display("Test %0d: link lock across line delays (bit-slip alignment)", test_num);
        for (int d = 0; d < 11; d += 3) begin
            reset_and_lock(d);
            host_send(make_cmd(2, 8'(d), 8'h10));
            wait_idle();
        end
        reset_and_lock(7);  // leave the link at an awkward alignment for the rest

        test_num = 2;
        $display("");
        $display("Test %0d: command with no payload", test_num);
        host_send(make_cmd(0, 8'h20, 8'h01));
        wait_idle();

        test_num = 3;
        $display("");
        $display("Test %0d: command with nominal payload (4 DW)", test_num);
        host_send(make_cmd(4, 8'h30, 8'h02));
        wait_idle();

        test_num = 4;
        $display("");
        $display("Test %0d: command with max payload (%0d DW)", test_num, pMAX_PAYLOAD_DW);
        host_send(make_cmd(pMAX_PAYLOAD_DW, 8'h40, 8'h03));
        wait_idle();

        test_num = 5;
        $display("");
        $display("Test %0d: 16 back-to-back commands, random lengths", test_num);
        for (int i = 0; i < 16; i++) begin
            host_send(make_cmd($urandom_range(0, pMAX_PAYLOAD_DW), 8'(8'h50 + i), 8'(i)));
        end
        wait_idle(400_000);

        test_num = 6;
        $display("");
        $display("Test %0d: bit error on the line -> CRC reject, link recovers", test_num);
        err0 = dut_msg_errors();
        start_cmds = dut_cmd_count;
        drops0 = dut_lock_drops;
        m = make_cmd(8, 8'h60, 8'h04);
        fork
            host_send(m, 0);  // not expected to arrive
            flip_bit_during_next_msg(400);  // lands inside the payload
        join
        #20_000;
        check(dut_cmd_count == start_cmds, "corrupted command was accepted by the pod");
        check(dut_msg_errors() > err0, "pod msg_decoder did not count an error for the corrupted command");
        check(dut_lock_drops == drops0, "a single bit error dropped link lock");
        host_send(make_cmd(3, 8'h61, 8'h05));
        wait_idle();

        test_num = 7;
        $display("");
        $display("Test %0d: bad header marker is dropped, link recovers", test_num);
        err0 = dut_msg_errors();
        start_cmds = dut_cmd_count;
        m = make_cmd(0, 8'h70, 8'h06);
        m.hdr.marker = 8'h5A;
        host_send(m, 0);
        #20_000;
        check(dut_cmd_count == start_cmds, "command with bad marker was accepted by the pod");
        check(dut_msg_errors() > err0, "pod msg_decoder did not count an error for the bad marker");
        host_send(make_cmd(1, 8'h71, 8'h07));
        wait_idle();

        test_num = 8;
        $display("");
        $display("Test %0d: oversize payload_length is dropped, link recovers", test_num);
        start_cmds = dut_cmd_count;
        m = make_cmd(0, 8'h80, 8'h08);
        m.hdr.payload_length = 8'(pMAX_PAYLOAD_DW + 1);
        host_send(m, 0);
        #20_000;
        check(dut_cmd_count == start_cmds, "command with oversize length was accepted by the pod");
        host_send(make_cmd(2, 8'h81, 8'h09));
        wait_idle();

        test_num = 9;
        $display("");
        $display("Test %0d: truncated message burst -> dropped, FIFO words re-aligned", test_num);
        // truncation points 5..8 symbols in leave the in-bound FIFO at each byte position
        for (int k = 0; k < 4; k++) begin
            err0 = dut_msg_errors();
            start_cmds = dut_cmd_count;
            m = make_cmd(8, 8'(8'h90 + k), 8'h0A);
            fork
                host_send(m, 0);  // not expected to arrive
                truncate_next_msg(5 + k);
            join
            #10_000;  // idle: lets the pod's msg_decoder time out of the truncated message
            check(dut_cmd_count == start_cmds, "truncated command was accepted by the pod");
            check(dut_msg_errors() > err0, "pod msg_decoder did not count an error for the truncated command");
            host_send(make_cmd(3, 8'(8'h98 + k), 8'h0B));
            host_send(make_cmd(0, 8'(8'h9C + k), 8'h0C));
            wait_idle();
        end

        test_num = 10;
        $display("");
        $display("Test %0d: truncated burst followed by back-to-back traffic recovers", test_num);
        // no idle gap after the truncated message, so following commands may be lost while the
        // pod resyncs (CRC / header-marker search); the link must still come back
        loose = 1'b1;
        start_cmds = dut_cmd_count;
        fork
            host_send(make_cmd(pMAX_PAYLOAD_DW, 8'hA0, 8'h0D), 0);
            truncate_next_msg(6);
        join
        for (int i = 0; i < 8; i++) host_send(make_cmd($urandom_range(0, 4), 8'(8'hA1 + i), 8'h0E), 0);
        #60_000;
        $display("    %0d of 8 back-to-back commands survived the resync", dut_cmd_count - start_cmds);
        loose = 1'b0;
        host_send(make_cmd(5, 8'hAA, 8'h0F));
        host_send(make_cmd(0, 8'hAB, 8'h10));
        wait_idle();

        test_num = 11;
        $display("");
        $display("Test %0d: line phase change -> loss of lock, re-alignment, link recovers", test_num);
        foreach (lpDELAYS[i]) begin
            drops0 = dut_lock_drops;
            link_delay_bits = lpDELAYS[i];
            for (int t = 0; t < 20_000 && dut_lock_drops == drops0; t += 40) @(posedge frame_clk);
            check(dut_lock_drops > drops0, $sformatf("pod did not drop lock after line delay -> %0d", lpDELAYS[i]));
            wait_locked($sformatf("line delay -> %2d bits", lpDELAYS[i]));
            host_send(make_cmd(4, 8'(8'hB0 + i), 8'h11));
            host_send(make_cmd(0, 8'(8'hB8 + i), 8'h12));
            wait_idle();
        end

        // Final report
        $display("");
        $display("%0d test(s) completed at %0t: %0d commands decoded by pod, %0d responses at host",
                 test_num, $time, dut_cmd_count, host_rsp_count);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

endmodule

`default_nettype wire
