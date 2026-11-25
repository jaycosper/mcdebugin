`timescale 1ns / 1ps
`default_nettype none

// End-to-end testbench for pod_protocol.
//
//   TB host -> u_host (uart_phy, +2 % baud) --line--> u_dut (pod_protocol) -> echo loopback
//   TB host <- u_host (uart_phy)            <--line-- u_dut (pod_protocol) <- echo loopback
//
// The host side frames responses the way the STM32 will: bytes are collected until the line goes
// idle (o_rx_idle), and that chunk is one message. The echo loopback mirrors src/top.sv: it copies
// the command payload RAM to the response payload RAM and sends the command back as the response.
// The host->pod line can flip a bit (CRC) and the host can stop mid-message (truncation).
module tb_pod_protocol;
    import protocol_pkg::*;

    localparam int lpCLK_HZ = 125_000_000;
    localparam int lpBAUD = 10_000_000;
    localparam int lpHOST_BAUD = 10_200_000;  // host clock 2 % fast
    localparam int lpACTIVE_HOLD = 20_000;  // o_link_active hold, shortened for sim (160 us)
    localparam real lpBIT_NS = 1.0e9 / lpBAUD;

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 30_000_000;
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    // ────────────────────────────────────────────────
    // Lines
    // ────────────────────────────────────────────────
    logic host_tx, dut_tx, h2d_line;
    logic flip_h2d = 1'b0;
    assign h2d_line = host_tx ^ flip_h2d;

    // ────────────────────────────────────────────────
    // Host side (stands in for the handheld's USART)
    // ────────────────────────────────────────────────
    logic [7:0] host_tx_data = '0, host_rx_data;
    logic host_tx_valid = 1'b0, host_tx_ready;
    logic host_rx_valid, host_rx_err, host_rx_idle;

    uart_phy #(
        .pCLK_HZ(lpCLK_HZ),
        .pBAUD  (lpHOST_BAUD)
    ) u_host (
        .i_clk     (clk),
        .i_rst_n   (rst_n),
        .i_rx      (dut_tx),
        .o_tx      (host_tx),
        .o_rx_data (host_rx_data),
        .o_rx_valid(host_rx_valid),
        .o_rx_err  (host_rx_err),
        .o_rx_idle (host_rx_idle),
        .i_tx_data (host_tx_data),
        .i_tx_valid(host_tx_valid),
        .o_tx_ready(host_tx_ready)
    );

    // ────────────────────────────────────────────────
    // DUT with echo loopback (mirrors src/top.sv)
    // ────────────────────────────────────────────────
    logic cmd_valid, cmd_complete, rsp_wr_en, rsp_ready, rsp_sent, link_active;
    header_t cmd_hdr, rsp_hdr;
    logic [pPAYLOAD_ADDR_WIDTH-1:0] cmd_rd_addr, rsp_wr_addr;
    msg_data_t cmd_rd_data;
    logic [7:0] rx_error_count, cmd_error_count, rsp_error_count;

    pod_protocol #(
        .pCLK_HZ            (lpCLK_HZ),
        .pBAUD              (lpBAUD),
        .pACTIVE_HOLD_CYCLES(lpACTIVE_HOLD)
    ) u_dut (
        .i_clk            (clk),
        .i_rst_n          (rst_n),
        .i_link_rx        (h2d_line),
        .o_link_tx        (dut_tx),
        .o_cmd_valid      (cmd_valid),
        .o_cmd_hdr        (cmd_hdr),
        .i_cmd_complete   (cmd_complete),
        .i_cmd_rd_addr    (cmd_rd_addr),
        .o_cmd_rd_data    (cmd_rd_data),
        .i_rsp_wr_en      (rsp_wr_en),
        .i_rsp_wr_addr    (rsp_wr_addr),
        .i_rsp_wr_data    (cmd_rd_data),
        .i_rsp_hdr        (rsp_hdr),
        .i_rsp_ready      (rsp_ready),
        .o_rsp_sent       (rsp_sent),
        .o_link_active    (link_active),
        .o_rx_error_count (rx_error_count),
        .o_cmd_error_count(cmd_error_count),
        .o_rsp_error_count(rsp_error_count)
    );

    typedef enum logic [1:0] {
        stIDLE,
        stCOPY,
        stRSP,
        stRSPSENT
    } echo_sm_t;
    echo_sm_t echo_state;
    logic [pPAYLOAD_LENGTH_WIDTH-1:0] copy_idx;
    assign cmd_rd_addr = copy_idx[pPAYLOAD_ADDR_WIDTH-1:0];

    always_ff @(posedge clk) begin
        if (!rst_n) begin
            echo_state   <= stIDLE;
            copy_idx     <= '0;
            cmd_complete <= 1'b0;
            rsp_wr_en    <= 1'b0;
            rsp_wr_addr  <= '0;
            rsp_ready    <= 1'b0;
            rsp_hdr      <= '0;
        end else begin
            cmd_complete <= 1'b0;
            rsp_ready    <= 1'b0;
            rsp_wr_en    <= (echo_state == stCOPY) && (copy_idx < cmd_hdr.payload_length);
            rsp_wr_addr  <= copy_idx[pPAYLOAD_ADDR_WIDTH-1:0];
            case (echo_state)
                stIDLE: begin
                    copy_idx <= '0;
                    if (cmd_valid) echo_state <= stCOPY;
                end
                stCOPY: begin
                    if (copy_idx == cmd_hdr.payload_length) echo_state <= stRSP;
                    else copy_idx <= copy_idx + 1'b1;
                end
                stRSP: begin
                    rsp_hdr      <= cmd_hdr;
                    rsp_ready    <= 1'b1;
                    cmd_complete <= 1'b1;
                    echo_state   <= stRSPSENT;
                end
                default: begin
                    if (rsp_sent) echo_state <= stIDLE;
                end
            endcase
        end
    end

    // ────────────────────────────────────────────────
    // Reference model
    // ────────────────────────────────────────────────
    int test_errors = 0;
    int responses = 0;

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

    typedef logic [7:0] bytes_t[$];
    function automatic bytes_t to_bytes(cmd_rsp_t m);
        bytes_t q;
        logic [31:0] w;
        int n = int'(m.hdr.payload_length);
        q.delete();  // the simulator keeps this local's contents between calls otherwise
        for (int i = -1; i <= n; i++) begin
            if (i < 0) w = 32'(m.hdr);
            else if (i == n) w = m.crc;
            else w = m.payload[i];
            for (int b = 0; b < 4; b++) q.push_back(w[b*8+:8]);
        end
        return q;
    endfunction

    // Host receiver: bytes up to a line idle are one response
    bytes_t rx_chunk;
    cmd_rsp_t expected[$];
    realtime last_rsp_time;

    always @(posedge clk) begin
        if (rst_n && host_rx_valid) begin
            if (host_rx_err) begin
                $display("%0t: ERROR! host: framing error", $time);
                test_errors++;
            end
            rx_chunk.push_back(host_rx_data);
        end
        if (rst_n && host_rx_idle && rx_chunk.size() != 0) begin
            responses++;
            last_rsp_time = $realtime;
            if (expected.size() == 0) begin
                $display("%0t: ERROR! host: unexpected response (%0d bytes)", $time,
                         rx_chunk.size());
                test_errors++;
            end else begin
                automatic cmd_rsp_t e = expected.pop_front();
                automatic bytes_t eb = to_bytes(e);
                if (rx_chunk != eb) begin
                    $display("%0t: ERROR! host: response tag %0d: %0d bytes, expected %0d (or data differs)",
                             $time, e.hdr.tag, rx_chunk.size(), eb.size());
                    test_errors++;
                end
            end
            rx_chunk.delete();
        end
    end

    // ────────────────────────────────────────────────
    // Stimulus helpers
    // ────────────────────────────────────────────────
    task automatic host_send_bytes(bytes_t q);
        foreach (q[i]) begin
            @(negedge clk);
            host_tx_data  = q[i];
            host_tx_valid = 1'b1;
            @(posedge clk iff host_tx_ready);
            @(negedge clk);
            host_tx_valid = 1'b0;
        end
    endtask

    // Send a command and wait for its echo (or a time-out)
    task automatic transact(cmd_rsp_t m, bit expect_rsp = 1, int timeout_us = 400);
        int r0 = responses;
        int t = 0;
        if (expect_rsp) expected.push_back(m);
        host_send_bytes(to_bytes(m));
        while (responses == r0 && t < timeout_us * 1000) begin
            #100;
            t += 100;
        end
        if (expect_rsp && responses == r0) begin
            $display("%0t: ERROR! no response to tag %0d", $time, m.hdr.tag);
            test_errors++;
            expected.delete();
        end
        if (!expect_rsp && responses != r0) begin
            $display("%0t: ERROR! response to a command that should have been dropped (tag %0d)",
                     $time, m.hdr.tag);
            test_errors++;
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
        int e0;
        realtime t0;
        cmd_rsp_t m;
        bytes_t q;

        $dumpfile("tb_pod_protocol.vcd");
        $dumpvars(0, tb_pod_protocol);

        $display("┌──────────────────────────────┐");
        $display("│   Starting self-check test   │");
        $display("└──────────────────────────────┘");

        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        #(lpBIT_NS * 50);  // both receivers see the idle line first
        check(!link_active, "link active before any command");

        $display("Test 1: commands with 0, 4 and %0d payload words", pMAX_PAYLOAD_DW);
        transact(make_cmd(0, 8'h01));
        check(link_active, "link not active after a good command");
        transact(make_cmd(4, 8'h02));
        transact(make_cmd(pMAX_PAYLOAD_DW, 8'h03));

        $display("Test 2: round-trip time");
        t0 = $realtime;
        transact(make_cmd(1, 8'h10));
        $display("    1-word command: %0.1f us until the host saw the whole response (incl. %0.1f us idle detect)",
                 (last_rsp_time - t0) / 1000.0, 40 * 1.0e6 / lpHOST_BAUD);
        t0 = $realtime;
        transact(make_cmd(pMAX_PAYLOAD_DW, 8'h11));
        $display("    %0d-word command: %0.1f us", pMAX_PAYLOAD_DW, (last_rsp_time - t0) / 1000.0);

        $display("Test 3: 20 random commands");
        for (int i = 0; i < 20; i++) transact(make_cmd($urandom_range(0, pMAX_PAYLOAD_DW), 8'(8'h20 + i)));

        $display("Test 4: bit error on the line -> no response, error counted, link recovers");
        e0 = int'(cmd_error_count);
        m  = make_cmd(8, 8'h40);
        fork
            transact(m, 0, 100);
            begin
                #(lpBIT_NS * 10 * 20 + 30);  // inside payload byte 20 (host is 2 % fast)
                flip_h2d = 1'b1;
                #(lpBIT_NS * 0.9);
                flip_h2d = 1'b0;
            end
        join
        check(int'(cmd_error_count) > e0, "pod did not count the corrupted command");
        transact(make_cmd(3, 8'h41));

        $display("Test 5: host stops mid-command -> dropped on line idle, link recovers");
        for (int k = 0; k < 3; k++) begin
            // cut after: 2 header bytes, 1.25 payload words, 2 CRC bytes (8-word payload)
            automatic int cut[3] = '{2, 9, 30};
            e0 = int'(cmd_error_count);
            q  = to_bytes(make_cmd(8, 8'(8'h50 + k)));
            q  = q[0:cut[k]-1];
            host_send_bytes(q);
            #(lpBIT_NS * 60);  // line idle
            check(int'(cmd_error_count) == e0 + 1, $sformatf("truncation after %0d bytes not counted",
                                                         cut[k]));
            transact(make_cmd(2, 8'(8'h58 + k)));
        end

        $display("Test 6: garbage bytes, then idle -> link recovers");
        q.delete();
        for (int i = 0; i < 37; i++) q.push_back(8'($urandom()));
        host_send_bytes(q);
        #(lpBIT_NS * 60);
        transact(make_cmd(5, 8'h60));

        $display("Test 7: link active drops after the hold time with no traffic");
        #(lpACTIVE_HOLD * 8 + 1000);
        check(!link_active, "link still active after the hold time");
        transact(make_cmd(0, 8'h70));
        check(link_active, "link not active again after a good command");

        check(rx_error_count == 0, $sformatf("pod counted %0d UART framing errors", rx_error_count));
        check(rsp_error_count == 0, $sformatf("pod counted %0d response errors", rsp_error_count));

        // Final report
        $display("");
        $display("Tests completed at %0t: %0d responses, pod counted %0d command errors", $time,
                 responses, cmd_error_count);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

endmodule

`default_nettype wire
