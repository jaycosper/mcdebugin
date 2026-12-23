`timescale 1ns / 1ps
`default_nettype none

// End-to-end test of the golden (updater) image: a host UART (stands in for the console) sends
// real link messages, a W25Q16JV model sits on the flash pins, and the reconfiguration outputs are
// watched. Covers the power-up boot policy (blank flash, valid image, FW_ENTER_UPDATER in the
// window, invalidated record), the FW_* commands of protocol/pod-commands.md section 10 with their
// parameter errors, a full image update and a flash timeout.
module tb_pod_golden;
    import protocol_pkg::*;

    localparam int lpCLK_HZ = 125_000_000;
    localparam int lpBAUD = 10_000_000;
    localparam int lpAUTOBOOT = 50_000;  // window after the checks: 400 us here (100 ms real)
    localparam int lpFL_TIMEOUT = 40_000;  // 320 us here (3 s real)
    localparam int lpIMG = 1000;  // image bytes (a T20 image is 678,650)

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 60_000_000;
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    int test_errors = 0;
    function automatic void check(bit cond, string msg);
        if (!cond) begin
            $display("%0t: ERROR! %s", $time, msg);
            test_errors++;
        end
    endfunction

    // ────────────────────────────────────────────────
    // Host UART
    // ────────────────────────────────────────────────
    logic host_tx, dut_tx;
    logic [7:0] host_tx_data = '0, host_rx_data;
    logic host_tx_valid = 1'b0, host_tx_ready, host_rx_valid, host_rx_err, host_rx_idle;
    logic host_rst_n = 1'b0;

    uart_phy #(
        .pCLK_HZ(lpCLK_HZ),
        .pBAUD  (lpBAUD)
    ) u_host (
        .i_clk     (clk),
        .i_rst_n   (host_rst_n),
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
    // DUT
    // ────────────────────────────────────────────────
    logic fl_ss_n, fl_sck, fl_mosi;
    logic fl_miso = 1'b1;
    logic [1:0] rc_cbsel;
    logic rc_ena, rc_config, led_n, mr_pull;

    pod_golden #(
        .pAUTOBOOT  (lpAUTOBOOT),
        .pFL_TIMEOUT(lpFL_TIMEOUT),
        .pRC_DELAY  (256),
        .pMR_PULSE  (100),
        .pMR_WAIT   (500)
    ) u_dut (
        .i_clk       (clk),
        .i_rst_n     (rst_n),
        .i_fw_version(24'h01_02_03),
        .i_git_hash  (32'h1234_5670),
        .i_link_rx   (host_tx),
        .o_link_tx   (dut_tx),
        .o_fl_ss_n   (fl_ss_n),
        .o_fl_sck    (fl_sck),
        .o_fl_mosi   (fl_mosi),
        .i_fl_miso   (fl_miso),
        .o_rc_cbsel  (rc_cbsel),
        .o_rc_ena    (rc_ena),
        .o_rc_config (rc_config),
        .i_rc_error  (1'b1),
        .o_mr_pull   (mr_pull),
        .o_led_n     (led_n)
    );

    // reconfiguration watch: CBSEL and ENA must be set when CONFIG rises
    time t_mr, t_boot;
    int n_boot = 0;
    always @(posedge rc_config) begin
        check(rc_ena && rc_cbsel == 2'd1, $sformatf("reconfig: ena %b cbsel %0d", rc_ena,
                                                     rc_cbsel));
        n_boot++;
        t_boot = $time;
    end
    // /MR watch (FW_BOOT): no supervisor here, so the restart falls back to the reconfiguration
    int n_mr = 0;
    always @(posedge mr_pull) begin
        n_mr++;
        t_mr = $time;
    end

    // ────────────────────────────────────────────────
    // W25Q16JV model (mode 0; 9F 03 06 02 20 D8 05)
    // ────────────────────────────────────────────────
    logic [7:0] fmem[2**21];
    bit wel = 0, wip = 0, stuck = 0;
    int busy_left = 0;
    logic [7:0] sh, obyte, fcmd;
    int bitc, bytec, obit;
    logic [23:0] fa;
    logic [7:0] pbuf[$];
    logic [23:0] pend_addr;
    logic [7:0] pend_op = 8'h00;
    bit out_on;

    task automatic fl_byte(logic [7:0] b);
        if (bytec == 0) begin
            fcmd = b;
            check(!wip || b == 8'h05, $sformatf("flash: command %h while busy", b));
            if (b == 8'h06) wel = 1;
            if (b == 8'h9F) begin
                obyte  = 8'hEF;
                out_on = 1;
            end
            if (b == 8'h05) begin
                obyte  = {6'd0, wel, wip};
                out_on = 1;
            end
        end else if (fcmd == 8'h9F) begin
            obyte = (bytec == 1) ? 8'h40 : (bytec == 2) ? 8'h15 : 8'hFF;
        end else if (fcmd == 8'h05) begin
            obyte = {6'd0, wel, wip};
        end else if (bytec <= 3) begin
            fa = {fa[15:0], b};
            if (bytec == 3 && fcmd == 8'h03) begin
                obyte  = fmem[fa[20:0]];
                fa     = fa + 1;
                out_on = 1;
            end
        end else if (fcmd == 8'h03) begin
            obyte = fmem[fa[20:0]];
            fa    = fa + 1;
        end else if (fcmd == 8'h02) begin
            pbuf.push_back(b);
        end
        bytec++;
    endtask

    always @(negedge fl_ss_n) begin
        bitc   = 0;
        bytec  = 0;
        obit   = 7;
        out_on = 0;
        pbuf.delete();
    end
    always @(posedge fl_sck) begin
        if (!fl_ss_n) begin
            sh = {sh[6:0], fl_mosi};
            bitc++;
            if (bitc == 8) begin
                bitc = 0;
                obit = 7;
                fl_byte(sh);
            end
        end
    end
    always @(negedge fl_sck) begin
        if (!fl_ss_n && out_on) begin
            #1 fl_miso = obyte[obit];
            obit = obit - 1;
        end
    end
    always @(posedge fl_ss_n) begin
        check(bitc == 0, "flash: SS_N rose mid-byte");
        if (bytec > 0 && (fcmd == 8'h02 || fcmd == 8'h20 || fcmd == 8'hD8)) begin
            check(wel, $sformatf("flash: %h without WREN", fcmd));
            check(bytec >= 4, "flash: short address");
            if (wel && !wip) begin
                pend_op   = fcmd;
                pend_addr = fa;
                wip       = 1;
                busy_left = (fcmd == 8'h02) ? 600 : (fcmd == 8'h20) ? 2500 : 6000;
                if (fcmd == 8'h02) begin
                    check(pbuf.size() >= 1 && pbuf.size() <= 256, "flash: program size");
                    foreach (pbuf[i]) begin
                        fmem[{fa[20:8], 8'(fa[7:0] + 8'(i))}] &= pbuf[i];
                    end
                end
            end
            wel = 0;
        end
    end
    always @(posedge clk) begin
        if (wip && !stuck) begin
            busy_left--;
            if (busy_left <= 0) begin
                if (pend_op == 8'h20) for (int i = 0; i < 4096; i++) fmem[{pend_addr[20:12], 12'(i)}] = 8'hFF;
                if (pend_op == 8'hD8) for (int i = 0; i < 65536; i++) fmem[{pend_addr[20:16], 16'(i)}] = 8'hFF;
                wip = 0;
            end
        end
    end

    // ────────────────────────────────────────────────
    // Host message layer
    // ────────────────────────────────────────────────
    typedef logic [31:0] words_t[$];
    typedef logic [7:0] bytes_t[$];

    bytes_t rx_chunk, last_rsp;
    int n_rsp = 0;
    always @(posedge clk) begin
        if (host_rst_n && host_rx_valid) begin
            check(!host_rx_err, "host: framing error");
            rx_chunk.push_back(host_rx_data);
        end
        if (host_rst_n && host_rx_idle && rx_chunk.size() != 0) begin
            last_rsp = rx_chunk;
            rx_chunk.delete();
            n_rsp++;
        end
    end

    logic [7:0] tag = 8'h00;
    logic [7:0] rcode;
    words_t rpl;

    task automatic cmd(logic [7:0] code, words_t pl, int timeout_us = 3000);
        words_t w;
        crc_t c = pCRC_INIT;
        int r0 = n_rsp, t = 0;
        header_t h;
        w.delete();
        tag = tag + 1'b1;
        h.marker         = pHEADER_MARKER_VALID;
        h.payload_length = 8'(pl.size());
        h.tag            = tag;
        h.cmd_rsp        = code;
        w.push_back(32'(h));
        foreach (pl[i]) w.push_back(pl[i]);
        foreach (w[i]) c = crc32_update(c, w[i]);
        w.push_back(c);
        foreach (w[i]) begin
            for (int b = 0; b < 4; b++) begin
                @(negedge clk);
                host_tx_data  = w[i][b*8+:8];
                host_tx_valid = 1'b1;
                @(posedge clk iff host_tx_ready);
                @(negedge clk);
                host_tx_valid = 1'b0;
            end
        end
        while (n_rsp == r0 && t < timeout_us * 1000) begin
            #200;
            t += 200;
        end
        rpl.delete();
        rcode = 8'hFF;
        if (n_rsp == r0) begin
            check(1'b0, $sformatf("no response to command %h", code));
        end else begin
            automatic words_t rw;
            automatic crc_t rc = pCRC_INIT;
            automatic header_t rh;
            rw.delete();
            check(last_rsp.size() % 4 == 0 && last_rsp.size() >= 8, $sformatf(
                  "response of %0d bytes", last_rsp.size()));
            for (int i = 0; i + 3 < last_rsp.size(); i += 4) begin
                rw.push_back(32'(last_rsp[i]) | (32'(last_rsp[i+1]) << 8) |
                             (32'(last_rsp[i+2]) << 16) | (32'(last_rsp[i+3]) << 24));
            end
            rh = header_t'(rw[0]);
            for (int i = 0; i < rw.size() - 1; i++) rc = crc32_update(rc, rw[i]);
            check(rh.marker == pHEADER_MARKER_VALID, "response marker");
            check(rh.tag == tag, $sformatf("response tag %h, expected %h", rh.tag, tag));
            check(int'(rh.payload_length) == rw.size() - 2, "response length field");
            check(rc == rw[rw.size()-1], "response CRC");
            rcode = rh.cmd_rsp;
            for (int i = 1; i < rw.size() - 1; i++) rpl.push_back(rw[i]);
        end
    endtask

    task automatic expect_ok(logic [7:0] code, int n, string what);
        check(rcode == code, $sformatf("%s: response code %h, expected %h (payload %p)", what,
                                       rcode, code, rpl));
        check(rpl.size() == n, $sformatf("%s: %0d payload words, expected %0d", what, rpl.size(),
                                         n));
    endtask

    task automatic expect_err(logic [7:0] code, err_code_t e, int detail, string what);
        check(rcode == (code | pRSP_ERROR_FLAG) && rpl.size() == 1 &&
              rpl[0] == {16'd0, 8'(detail), 8'(e)}, $sformatf(
              "%s: got code %h payload %p, expected error %0d detail %0d", what, rcode, rpl, e,
              detail));
    endtask

    // ────────────────────────────────────────────────
    // Helpers
    // ────────────────────────────────────────────────
    logic [7:0] img[lpIMG];

    function automatic logic [31:0] ref_crc(int a, int n);
        crc_t c = pCRC_INIT;
        for (int i = 0; i < n; i++) c = crc32_update_byte(c, fmem[21'(a+i)]);
        return c;
    endfunction

    function automatic logic [31:0] img_crc();
        crc_t c = pCRC_INIT;
        for (int i = 0; i < lpIMG; i++) c = crc32_update_byte(c, img[i]);
        return c;
    endfunction

    // reset the pod (power-up or reconfiguration) and the host UART
    task automatic power_up();
        rst_n      = 1'b0;
        host_rst_n = 1'b0;
        repeat (20) @(posedge clk);
        n_boot = 0;
        n_mr   = 0;
        rx_chunk.delete();
        rst_n      = 1'b1;
        host_rst_n = 1'b1;
        repeat (20) @(posedge clk);
    endtask

    task automatic write_chunk(int a, int n);
        words_t pl;
        logic [31:0] w;
        pl.delete();
        pl.push_back(32'(a));
        pl.push_back(32'(n));
        for (int i = 0; i < n; i += 4) begin
            w = '0;
            for (int b = 0; b < 4; b++) if (i + b < n) w[b*8+:8] = img[a-32'(pFW_SLOT_BASE)+i+b];
            pl.push_back(w);
        end
        cmd(CMD_FW_WRITE, pl);
        expect_ok(CMD_FW_WRITE, 0, $sformatf("FW_WRITE %h", a));
    endtask

    function automatic logic [31:0] rec_word(int k);
        int a = int'(pFW_REC_ADDR) + 4 * k;
        return {fmem[21'(a+3)], fmem[21'(a+2)], fmem[21'(a+1)], fmem[21'(a)]};
    endfunction

    // ────────────────────────────────────────────────
    // Test sequence
    // ────────────────────────────────────────────────
    localparam logic [31:0] lpB = 32'(pFW_SLOT_BASE);
    logic [31:0] crc;
    words_t none;  // empty payload

    initial begin
        for (int i = 0; i < 2 ** 21; i++) fmem[i] = 8'hFF;
        for (int i = 0; i < lpIMG; i++) img[i] = 8'($urandom);
        for (int i = 0; i < 64; i++) fmem[i] = 8'(i);  // something in the golden area

        // ── 1. blank slot: stays in the updater ──
        $display("%0t: test 1: blank flash", $time);
        power_up();
        #(1_000_000);
        check(n_boot == 0, "blank flash: booted");
        cmd(CMD_GET_STATUS, none);
        expect_ok(CMD_GET_STATUS, 4, "GET_STATUS");
        check(rpl.size() == 4 && rpl[0] == 32'h03_02_01_01 && rpl[1] == 32'h1234_5670 &&
              rpl[2] == {24'd0, pIMAGE_UPDATER, 4'(MODE_UPDATE)}, $sformatf(
              "GET_STATUS %p", rpl));
        cmd(CMD_GET_MODE, none);
        expect_ok(CMD_GET_MODE, 1, "GET_MODE");
        check(rpl.size() == 1 && rpl[0] == 32'(MODE_UPDATE), "GET_MODE value");
        cmd(CMD_FW_INFO, none);
        expect_ok(CMD_FW_INFO, 6, "FW_INFO blank");
        check(rpl.size() == 6 && rpl[0] == 32'hEF4015 && rpl[1] == lpB &&
              rpl[2] == 32'(pFW_REC_ADDR) - lpB && rpl[3] == 32'b1100 && rpl[4] == 0, $sformatf(
              "FW_INFO blank %p", rpl));
        cmd(CMD_ECHO, {32'h1111_2222, 32'h3333_4444, 32'h5555_6666});
        expect_ok(CMD_ECHO, 3, "ECHO");
        check(rpl.size() == 3 && rpl[0] == 32'h1111_2222 && rpl[2] == 32'h5555_6666, "ECHO data");

        // ── 2. parameter errors ──
        $display("%0t: test 2: parameter errors", $time);
        cmd(CMD_GET_STATUS, {32'd0});
        expect_err(CMD_GET_STATUS, ERR_BAD_LENGTH, 0, "GET_STATUS length");
        cmd(CMD_READ, {32'd0, 32'd4});
        expect_err(CMD_READ, ERR_WRONG_MODE, 0, "READ in the updater");
        cmd(CMD_SET_MODE, {32'd0});
        expect_err(CMD_SET_MODE, ERR_WRONG_MODE, 0, "SET_MODE in the updater");
        cmd(CMD_FW_ERASE, {lpB + 32'h800, 32'h1000});
        expect_err(CMD_FW_ERASE, ERR_BAD_PARAM, 0, "ERASE misaligned");
        cmd(CMD_FW_ERASE, {lpB, 32'h2000});
        expect_err(CMD_FW_ERASE, ERR_BAD_PARAM, 1, "ERASE size");
        cmd(CMD_FW_ERASE, {32'h0, 32'h1000});
        expect_err(CMD_FW_ERASE, ERR_BAD_PARAM, 0, "ERASE golden");
        cmd(CMD_FW_ERASE, {32'(pFW_REC_ADDR), 32'h1000});
        expect_err(CMD_FW_ERASE, ERR_BAD_PARAM, 0, "ERASE record");
        cmd(CMD_FW_ERASE, {32'h1F_0000, 32'h1_0000});
        expect_err(CMD_FW_ERASE, ERR_BAD_PARAM, 0, "ERASE 64K over the record");
        cmd(CMD_FW_WRITE, {lpB, 32'd0});
        expect_err(CMD_FW_WRITE, ERR_BAD_PARAM, 1, "WRITE n=0");
        cmd(CMD_FW_WRITE, {lpB, 32'd129});
        expect_err(CMD_FW_WRITE, ERR_BAD_PARAM, 1, "WRITE n=129");
        cmd(CMD_FW_WRITE, {lpB, 32'd8, 32'd0});
        expect_err(CMD_FW_WRITE, ERR_BAD_LENGTH, 0, "WRITE length");
        cmd(CMD_FW_WRITE, {lpB + 32'hF0, 32'd32, 0, 0, 0, 0, 0, 0, 0, 0});
        expect_err(CMD_FW_WRITE, ERR_BAD_PARAM, 0, "WRITE across a page");
        cmd(CMD_FW_WRITE, {32'h1000, 32'd4, 32'd0});
        expect_err(CMD_FW_WRITE, ERR_BAD_PARAM, 0, "WRITE golden");
        cmd(CMD_FW_READ, {32'h1F_FFF0, 32'd32});
        expect_err(CMD_FW_READ, ERR_BAD_PARAM, 0, "READ past the end");
        cmd(CMD_FW_CRC, {32'h10, 32'h20_0000});
        expect_err(CMD_FW_CRC, ERR_BAD_PARAM, 0, "CRC past the end");
        cmd(CMD_FW_CRC, {32'h0, 32'h0});
        expect_err(CMD_FW_CRC, ERR_BAD_PARAM, 1, "CRC length 0");
        cmd(CMD_FW_COMMIT, {32'd0, 32'd0});
        expect_err(CMD_FW_COMMIT, ERR_BAD_PARAM, 0, "COMMIT length 0");
        cmd(CMD_FW_BOOT, {32'd2});
        expect_err(CMD_FW_BOOT, ERR_BAD_PARAM, 0, "BOOT image 2");
        cmd(CMD_FW_BOOT, {32'd1});
        expect_err(CMD_FW_BOOT, ERR_FLASH, int'(pFW_ERR_NO_IMAGE), "BOOT without image");
        check(n_boot == 0, "booted after errors");

        // ── 3. reads of the golden area ──
        cmd(CMD_FW_READ, {32'h3, 32'd6});
        expect_ok(CMD_FW_READ, 2, "READ golden");
        check(rpl.size() == 2 && rpl[0] == 32'h06_05_04_03 && rpl[1] == 32'h0000_0807,
              $sformatf("READ data %p", rpl));
        cmd(CMD_FW_CRC, {32'h0, 32'd64});
        expect_ok(CMD_FW_CRC, 1, "CRC golden");
        check(rpl.size() == 1 && rpl[0] == ref_crc(0, 64), "CRC golden value");

        // ── 4. update: erase, write, verify, commit, boot ──
        $display("%0t: test 4: update", $time);
        cmd(CMD_FW_ERASE, {lpB, 32'h1_0000});
        expect_ok(CMD_FW_ERASE, 0, "ERASE 64K");
        for (int a = 0; a < lpIMG; a += 128) write_chunk(int'(lpB) + a, (lpIMG - a < 128) ?
                                                                         lpIMG - a : 128);
        for (int i = 0; i < lpIMG; i++) begin
            if (fmem[21'(int'(lpB)+i)] != img[i]) begin
                check(1'b0, $sformatf("flash byte %0d: %h, expected %h", i,
                                      fmem[21'(int'(lpB)+i)], img[i]));
                break;
            end
        end
        cmd(CMD_FW_READ, {lpB + 32'd201, 32'd7});
        expect_ok(CMD_FW_READ, 2, "READ back");
        check(rpl.size() == 2 && rpl[0] == {img[204], img[203], img[202], img[201]} &&
              rpl[1] == {8'd0, img[207], img[206], img[205]}, "READ back data");
        crc = img_crc();
        cmd(CMD_FW_CRC, {lpB, 32'(lpIMG)});
        expect_ok(CMD_FW_CRC, 1, "CRC image");
        check(rpl.size() == 1 && rpl[0] == crc, "CRC image value");
        cmd(CMD_FW_COMMIT, {32'(lpIMG), crc ^ 32'h1});
        expect_err(CMD_FW_COMMIT, ERR_FLASH, int'(pFW_ERR_CRC), "COMMIT bad CRC");
        cmd(CMD_FW_COMMIT, {32'(lpIMG), crc});
        expect_ok(CMD_FW_COMMIT, 0, "COMMIT");
        check(rec_word(0) == pFW_REC_MAGIC && rec_word(1) == lpIMG && rec_word(2) == crc &&
              rec_word(3) == ~crc, "commit record");
        cmd(CMD_FW_INFO, none);
        expect_ok(CMD_FW_INFO, 6, "FW_INFO committed");
        check(rpl.size() == 6 && rpl[3] == 32'b0111 && rpl[4] == lpIMG && rpl[5] == crc,
              $sformatf("FW_INFO committed %p", rpl));
        check(n_boot == 0, "booted before FW_BOOT");
        cmd(CMD_FW_BOOT, {32'd1});
        expect_ok(CMD_FW_BOOT, 0, "BOOT");
        #(20_000);
        check(n_boot == 1, "FW_BOOT: no reconfiguration");
        check(n_mr == 1 && t_mr < t_boot,
              $sformatf("FW_BOOT: /MR %0d pulses, at %0t, reconfiguration at %0t", n_mr, t_mr,
                        t_boot));

        // ── 5. power-up with a valid image: automatic boot ──
        $display("%0t: test 5: automatic boot", $time);
        power_up();
        wait (u_dut.ready);  // checks done: the window starts
        #(lpAUTOBOOT * 8 - 50_000);
        check(n_boot == 0, "booted before the window ended");
        #(100_000);
        check(n_boot == 1, "no automatic boot");
        check(n_mr == 0, "automatic boot pulled /MR");

        // ── 6. FW_ENTER_UPDATER in the window: stays ──
        $display("%0t: test 6: stay in the updater", $time);
        power_up();
        cmd(CMD_FW_ENTER_UPDATER, none);
        expect_ok(CMD_FW_ENTER_UPDATER, 0, "ENTER_UPDATER");
        #(1_000_000);
        check(n_boot == 0, "booted after FW_ENTER_UPDATER");
        cmd(CMD_FW_INFO, none);
        check(rpl.size() == 6 && rpl[3] == 32'b0111, "FW_INFO after power-up check");

        // GET_STATUS alone does not stop the automatic boot
        power_up();
        cmd(CMD_GET_STATUS, none);  // sent during the checks, answered after them
        expect_ok(CMD_GET_STATUS, 4, "GET_STATUS in the window");
        check(n_boot == 0, "booted before the window");
        #(lpAUTOBOOT * 8 - 100_000);
        cmd(CMD_GET_STATUS, none);  // late in the window: still the updater
        check(rpl.size() == 4 && rpl[2][7:4] == pIMAGE_UPDATER && n_boot == 0,
              "GET_STATUS late in the window");
        #(150_000);
        check(n_boot == 1, "GET_STATUS stopped the automatic boot");

        // ── 7. a write drops the record: no automatic boot ──
        $display("%0t: test 7: interrupted update", $time);
        power_up();
        cmd(CMD_FW_ENTER_UPDATER, none);
        cmd(CMD_FW_ERASE, {lpB, 32'h1000});
        expect_ok(CMD_FW_ERASE, 0, "ERASE 4K");
        check(rec_word(0) == '1 && rec_word(3) == '1, "record not erased");
        cmd(CMD_FW_INFO, none);
        check(rpl.size() == 6 && rpl[3] == 32'b1100, $sformatf("FW_INFO after erase %p", rpl));
        power_up();
        wait (u_dut.ready);
        #(lpAUTOBOOT * 8 + 100_000);
        check(n_boot == 0, "booted without a record");

        // corrupted image under a valid record: no automatic boot
        cmd(CMD_FW_COMMIT, {32'(lpIMG), crc});
        expect_err(CMD_FW_COMMIT, ERR_FLASH, int'(pFW_ERR_CRC), "COMMIT over a hole");
        for (int i = 0; i < 4; i++) begin  // a record that does not match the slot
            fmem[21'(int'(pFW_REC_ADDR)+i)]      = 8'(pFW_REC_MAGIC >> (8 * i));
            fmem[21'(int'(pFW_REC_ADDR)+4+i)]    = 8'(lpIMG >> (8 * i));
            fmem[21'(int'(pFW_REC_ADDR)+8+i)]    = 8'(crc >> (8 * i));
            fmem[21'(int'(pFW_REC_ADDR)+12+i)]   = 8'(~crc >> (8 * i));
        end
        fmem[21'(int'(lpB)+5)] = ~fmem[21'(int'(lpB)+5)];
        power_up();
        wait (u_dut.ready);
        #(lpAUTOBOOT * 8 + 100_000);
        check(n_boot == 0, "booted a corrupted image");
        cmd(CMD_FW_INFO, none);
        check(rpl.size() == 6 && rpl[3] == 32'b0101, $sformatf("FW_INFO corrupted %p", rpl));

        // ── 8. flash stuck busy: timeout ──
        $display("%0t: test 8: flash timeout", $time);
        stuck = 1;
        cmd(CMD_FW_ERASE, {lpB, 32'h1000});
        expect_err(CMD_FW_ERASE, ERR_FLASH, int'(pFW_ERR_TIMEOUT), "ERASE timeout");
        stuck = 0;
        wait (!wip);
        cmd(CMD_FW_ERASE, {lpB, 32'h1000});
        expect_ok(CMD_FW_ERASE, 0, "ERASE after timeout");

        if (test_errors == 0) begin
            $display("┌──────────────────────────────┐");
            $display("│       PASS ─ pod_golden      │");
            $display("└──────────────────────────────┘");
        end else begin
            $display("│       FAIL ─ %0d errors       │", test_errors);
        end
        $finish;
    end

endmodule

`default_nettype wire
