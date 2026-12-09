`timescale 1ns / 1ps
`default_nettype none

// End-to-end test of pod_core: a host UART (stands in for the handheld) sends real link messages,
// a target board model (clock, memory, I/O, /WAIT generator) sits on the bus. Every response is
// checked for marker, tag, length and CRC, then its payload against protocol/pod-commands.md and
// the board model.
module tb_pod_core;
    import protocol_pkg::*;

    localparam int lpCLK_HZ = 125_000_000;
    localparam int lpPIN_ACT_CYCLES = 25_000;  // GET_PINS activity window: 200 us here (1 s real)
    localparam int lpBAUD = 10_000_000;

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 100_000_000;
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

    uart_phy #(
        .pCLK_HZ(lpCLK_HZ),
        .pBAUD  (lpBAUD)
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
    // Target board model
    // ────────────────────────────────────────────────
    logic tgt_clk = 1'b0;
    bit tgt_run = 1'b0;
    real hi_ns = 125.0, lo_ns = 125.0;
    initial begin
        #3.1;
        forever begin
            if (!tgt_run) wait (tgt_run);
            tgt_clk = 1'b1;
            #(hi_ns);
            tgt_clk = 1'b0;
            #(lo_ns);
        end
    end

    logic [15:0] addr;
    logic [7:0] dout, din;
    logic data_oe, m1_n, mreq_n, iorq_n, rd_n, wr_n, rfsh_n, wait_n, halt_n, busak_n;
    logic bus_float, tgt_reset;
    logic [7:0] mem[65536];
    logic [7:0] io[256];
    int wait_cfg = 2, wcnt = 0;
    bit hold_wait = 1'b0;
    logic active, slow;

    // memory at 0xF000-0xFFFF is "slow": wait_cfg wait states from a CLK-clocked counter
    assign active = (!mreq_n && rfsh_n) || !iorq_n;
    assign slow = !mreq_n && rfsh_n && (addr[15:12] == 4'hF);
    always @(posedge slow) wcnt = wait_cfg;
    always @(posedge tgt_clk) begin
        if (slow && wcnt > 0) begin
            fork
                begin
                    #15.0;
                    if (wcnt > 0) wcnt--;
                end
            join_none
        end
    end
    assign wait_n = !(hold_wait && active) && !(slow && wcnt > 0);
    // 0x6000-0x60FF: data bit 3 stuck high (RAM test fault)
    logic stuck;
    assign stuck = addr[15:8] == 8'h60;
    assign din = data_oe ? dout : (!rd_n && !mreq_n) ? (mem[addr] | (stuck ? 8'h08 : 8'h00)) :
        (!rd_n && !iorq_n) ? io[addr[7:0]] : 8'hFF;
    // I/O read cycles seen by the board
    logic io_rd;
    int n_io_rd = 0;
    assign io_rd = !iorq_n && !rd_n;
    always @(posedge io_rd) n_io_rd++;
    always @(negedge clk) begin
        if (!wr_n && !mreq_n) mem[addr] = din;
        if (!wr_n && !iorq_n) io[addr[7:0]] = din;
    end

    // watchdog kicks (memory writes to 0x4000) and M1 cycles seen by the board
    logic kick_wr;
    int n_kick = 0, n_m1 = 0;
    assign kick_wr = !wr_n && !mreq_n && (addr == 16'h4000);
    always @(posedge kick_wr) n_kick++;
    always @(negedge m1_n) n_m1++;

    // CPU inputs and the probe (probe_mode 0: A3, the stimulus address bit; 1: unrelated noise)
    logic int_n = 1'b1, nmi_n = 1'b1, reset_n = 1'b1, busreq_n = 1'b1;
    logic noise = 1'b0, probe;
    bit probe_mode = 1'b0;
    always #137.3 noise = ~noise;
    assign probe = probe_mode ? noise : addr[3];

    // ────────────────────────────────────────────────
    // Translators and target-side lines for the pin test
    // ────────────────────────────────────────────────
    // tgt_xlat as on the board; a line holds its level while nobody drives it (bus capacitance).
    // Faults: stuck-at masks, and one short (wired AND) between lines sh_a and sh_b.
    logic pwr_ok = 1'b1;
    logic pt_active, pt_drive;
    logic [31:0] pt_value;
    logic [4:0] tx_drive, tx_dir, tx_oe_n, tx_ready;
    logic [31:0] line = '0, stuck0 = '0, stuck1 = '0;
    bit sh_en = 1'b0;
    int sh_a = 0, sh_b = 0;

    // CPU outputs: always driven (the Trion pod's control group); A lo / A hi: the bus group
    assign tx_drive = {1'b0, pt_active ? {4{pt_drive}} : {1'b1, {2{!bus_float}}, data_oe}};
    tgt_xlat #(
        .pGROUPS(5),
        .pGAP   (1)
    ) u_xlat (
        .i_clk   (clk),
        .i_rst_n (rst_n),
        .i_enable(pwr_ok),
        .i_drive (tx_drive),
        .o_dir   (tx_dir),
        .o_oe_n  (tx_oe_n),
        .o_pad_oe(),
        .o_ready (tx_ready)
    );

    function automatic int grp(int b);
        if (b < 8) return 1;  // A lo
        if (b < 16) return 2;  // A hi
        if (b < 24) return 0;  // data
        return 3;  // CPU outputs
    endfunction

    always @(posedge clk) begin
        automatic logic [31:0] l = line;
        for (int b = 0; b < 32; b++) begin
            if (!tx_oe_n[grp(b)] && tx_dir[grp(b)]) l[b] = pt_value[b];
        end
        l = (l & ~stuck0) | stuck1;
        if (sh_en) begin
            l[sh_a] = l[sh_a] & l[sh_b];
            l[sh_b] = l[sh_a];
        end
        line <= l;
    end

    // ────────────────────────────────────────────────
    // DUT
    // ────────────────────────────────────────────────
    logic link_active, tgt_present, src_internal;
    pod_mode_t mode;
    logic enter_updater;
    int n_enter = 0;
    always @(posedge clk) if (enter_updater) n_enter++;

    pod_core #(
        .pCLK_HZ            (lpCLK_HZ),
        .pBAUD              (lpBAUD),
        .pACTIVE_HOLD_CYCLES(1000),
        .pPIN_ACT_CYCLES    (lpPIN_ACT_CYCLES),
        .pRUN_RESET_MS      (1),
        .pHAS_UPDATER       (1'b1)
    ) dut (
        .i_clk         (clk),
        .i_rst_n       (rst_n),
        .i_fw_version  (24'h01_02_03),
        .i_git_hash    (32'hABCD_EF10),
        .i_tgt_pwr_ok  (pwr_ok),
        .i_tgt_mv      (16'd4987),
        .i_link_rx     (host_tx),
        .o_link_tx     (dut_tx),
        .i_tgt_clk     (tgt_clk),
        .o_addr        (addr),
        .o_data        (dout),
        .o_data_oe     (data_oe),
        .o_m1_n        (m1_n),
        .o_mreq_n      (mreq_n),
        .o_iorq_n      (iorq_n),
        .o_rd_n        (rd_n),
        .o_wr_n        (wr_n),
        .o_rfsh_n      (rfsh_n),
        .o_halt_n      (halt_n),
        .o_busak_n     (busak_n),
        .o_bus_float   (bus_float),
        .o_tgt_reset   (tgt_reset),
        .i_data        (pt_active ? line[23:16] : din),
        .i_wait_n      (wait_n),
        .i_pad_addr    (pt_active ? line[15:0] : addr),
        .i_pad_ctrl    (pt_active ? line[31:24] :
                        {busak_n, halt_n, rfsh_n, wr_n, rd_n, iorq_n, mreq_n, m1_n}),
        .i_int_n       (int_n),
        .i_nmi_n       (nmi_n),
        .i_reset_n     (reset_n && !tgt_reset),
        .i_busreq_n    (busreq_n),
        .i_probe       (probe),
        .o_pt_active   (pt_active),
        .o_pt_drive    (pt_drive),
        .o_pt_value    (pt_value),
        .i_xlat_ready  (tx_ready[3:0]),
        .o_link_active (link_active),
        .o_tgt_present (tgt_present),
        .o_src_internal(src_internal),
        .o_mode        (mode),
        .o_enter_updater(enter_updater)
    );

    // ────────────────────────────────────────────────
    // Host message layer
    // ────────────────────────────────────────────────
    typedef logic [31:0] words_t[$];
    typedef logic [7:0] bytes_t[$];

    bytes_t rx_chunk, last_rsp;
    int n_rsp = 0;
    always @(posedge clk) begin
        if (rst_n && host_rx_valid) begin
            check(!host_rx_err, "host: framing error");
            rx_chunk.push_back(host_rx_data);
        end
        if (rst_n && host_rx_idle && rx_chunk.size() != 0) begin
            last_rsp = rx_chunk;
            rx_chunk.delete();
            n_rsp++;
        end
    end

    logic [7:0] tag = 8'h00;
    logic [7:0] rcode;
    words_t rpl;  // last response payload

    // Send a command, wait for its response, check framing; result in rcode / rpl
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
                rw.push_back(32'(last_rsp[i]) | (32'(last_rsp[i+1]) << 8) | (32'(last_rsp[i+2]) << 16) |
                             (32'(last_rsp[i+3]) << 24));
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

    // Expect success with n payload words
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

    function automatic logic [31:0] ba(logic [15:0] a, bus_space_t s, bit fixed = 0);
        return {11'd0, fixed, 2'd0, 2'(s), a};
    endfunction

    // READ n bytes and compare with the board model (memory, I/O or M1)
    task automatic read_check(logic [15:0] a, bus_space_t s, int n, bit fixed = 0);
        words_t pl;
        pl.delete();
        pl.push_back(ba(a, s, fixed));
        pl.push_back(32'(n));
        cmd(CMD_READ, pl);
        expect_ok(CMD_READ, 1 + (n + 3) / 4, $sformatf("READ %h x%0d", a, n));
        if (rpl.size() == 1 + (n + 3) / 4) begin
            for (int i = 0; i < n; i++) begin
                automatic logic [15:0] ai = fixed ? a : a + 16'(i);
                automatic logic [7:0] e = (s == SPACE_IO) ? io[ai[7:0]] : mem[ai];
                automatic logic [7:0] g = rpl[1+i/4][(i%4)*8+:8];
                check(g == e, $sformatf("READ %s %h: byte %0d = %h, expected %h", s.name(), a, i,
                                        g, e));
            end
            for (int i = n; i < 4 * ((n + 3) / 4); i++) begin
                check(rpl[1+i/4][(i%4)*8+:8] == 8'h00, "READ: padding not zero");
            end
        end
    endtask

    task automatic write_check(logic [15:0] a, bus_space_t s, int n);
        words_t pl;
        bytes_t d;
        pl.delete();
        d.delete();
        for (int i = 0; i < n; i++) d.push_back(8'($urandom));
        pl.push_back(ba(a, s));
        pl.push_back(32'(n));
        foreach (d[i]) begin
            if (i % 4 == 0) pl.push_back(32'd0);
            pl[pl.size()-1][(i%4)*8+:8] = d[i];
        end
        cmd(CMD_WRITE, pl);
        expect_ok(CMD_WRITE, 1, $sformatf("WRITE %h x%0d", a, n));
        for (int i = 0; i < n; i++) begin
            automatic logic [15:0] ai = a + 16'(i);
            automatic logic [7:0] g = (s == SPACE_IO) ? io[ai[7:0]] : mem[ai];
            check(g == d[i], $sformatf("WRITE %s %h: byte %0d = %h, expected %h", s.name(), a, i, g,
                                       d[i]));
        end
    endtask

    // pl = up to 5 words (queue literals avoided: Verilator 5.032)
    words_t pl;
    words_t pl0;  // empty payload
    task automatic set_pl(int n, logic [31:0] a = 0, logic [31:0] b = 0, logic [31:0] c = 0,
                          logic [31:0] d = 0, logic [31:0] e = 0);
        pl.delete();
        if (n > 0) pl.push_back(a);
        if (n > 1) pl.push_back(b);
        if (n > 2) pl.push_back(c);
        if (n > 3) pl.push_back(d);
        if (n > 4) pl.push_back(e);
    endtask

    // Poll GET_TEST_STATUS until the test is no longer running; status left in rpl
    task automatic wait_test(int max_us = 20_000);
        int t = 0;
        words_t none;
        none.delete();
        do begin
            #20_000;
            t += 20;
            cmd(CMD_GET_TEST_STATUS, none);
        end while (rpl.size() == 8 && rpl[0][4] && t < max_us);
        check(rpl.size() == 8 && !rpl[0][4], "test still running at the time-out");
    endtask

    // Poll until at least n passes are complete
    task automatic wait_passes(int n, int max_us = 20_000);
        int t = 0;
        words_t none;
        none.delete();
        do begin
            #20_000;
            t += 20;
            cmd(CMD_GET_TEST_STATUS, none);
        end while (rpl.size() == 8 && int'(rpl[1]) < n && t < max_us);
        check(rpl.size() == 8 && int'(rpl[1]) >= n, $sformatf("fewer than %0d passes", n));
    endtask

    function automatic logic [31:0] ref_crc(logic [15:0] a0, int n, bit io_fixed = 0);
        crc_t c = pCRC_INIT;
        for (int i = 0; i < n; i++) begin
            c = crc32_update_byte(c, io_fixed ? io[a0[7:0]] : mem[16'(a0 + 16'(i))]);
        end
        return c;
    endfunction

    // HP 5004A signature of the probe = A3 over n cycles at a0, a0+1, ...
    function automatic logic [15:0] ref_sig(logic [15:0] a0, int n);
        logic [15:0] q = '0;
        for (int i = 0; i < n; i++) begin
            automatic logic [15:0] a = a0 + 16'(i);
            q = {q[14:0], a[3] ^ q[6] ^ q[8] ^ q[11] ^ q[15]};
        end
        return q;
    endfunction

    // expected GET_TEST_STATUS word 0
    function automatic logic [31:0] st0(test_kind_t k, bit running, bit done, bit err_stop,
                                        bit crc_chg);
        return {24'd0, crc_chg, err_stop, done, running, 4'(k)};
    endfunction

    // ────────────────────────────────────────────────
    // RUN mode helpers and monitors
    // ────────────────────────────────────────────────
    // write hex bytes ("31 00 80 ...") into the board memory
    function automatic void poke(int a, string h);
        int n = 0;
        logic [7:0] v = '0;
        for (int i = 0; i < h.len(); i++) begin
            automatic byte c = h.getc(i);
            automatic int ci = int'(c);
            automatic int d = (ci >= 48 && ci <= 57) ? ci - 48 : (ci >= 65 && ci <= 70) ? ci - 55 : -1;
            if (d < 0) continue;
            v = {v[3:0], 4'(d)};
            n++;
            if (n % 2 == 0) begin
                mem[16'(a)] = v;
                a++;
            end
        end
    endfunction

    // Bus timing: in RUN every change of the CPU output strobes follows a target CLK edge by the
    // pod's fixed latency; with the bus granted the pod drives neither the bus group nor data
    bit run_chk = 1'b0;
    realtime t_edge = 0;
    real lat_min = 1.0e9, lat_max = 0.0;
    int n_tgt_rst = 0, n_busak = 0;
    always @(posedge tgt_clk or negedge tgt_clk) t_edge = $realtime;
    always @(m1_n or mreq_n or iorq_n or rd_n or wr_n or rfsh_n or halt_n or busak_n) begin
        if (run_chk) begin
            automatic real d = $realtime - t_edge;
            if (d < lat_min) lat_min = d;
            if (d > lat_max) lat_max = d;
            check(d >= 10.0 && d <= 100.0, $sformatf("RUN: strobe change %0.1f ns after CLK", d));
        end
    end
    always @(posedge clk) begin
        if (rst_n && !busak_n) begin
            check(!data_oe && !tx_dir[1] && !tx_dir[2], "bus granted while the pod drives the bus");
        end
    end
    always @(posedge tgt_reset) n_tgt_rst++;
    always @(negedge busak_n) n_busak++;

    task automatic run_status();
        words_t none;
        none.delete();
        cmd(CMD_GET_RUN_STATUS, none);
        expect_ok(CMD_GET_RUN_STATUS, 8, "GET_RUN_STATUS");
    endtask

    task automatic cpu_regs();
        words_t none;
        none.delete();
        cmd(CMD_GET_CPU_REGS, none);
        expect_ok(CMD_GET_CPU_REGS, 7, "GET_CPU_REGS");
    endtask

    // ────────────────────────────────────────────────
    // Tests
    // ────────────────────────────────────────────────
    initial begin
        foreach (mem[i]) mem[i] = 8'($urandom);
        foreach (io[i]) io[i] = 8'($urandom);

        $display("Starting pod_core testbench");
        tgt_run = 1'b1;  // 4 MHz
        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        #20_000;

        // ─────────────────────────────────────────────
        $display("Test 1: ECHO 0, 3, 64 words");
        for (int k = 0; k < 3; k++) begin
            automatic int n = (k == 0) ? 0 : (k == 1) ? 3 : 64;
            pl.delete();
            for (int i = 0; i < n; i++) pl.push_back($urandom);
            cmd(CMD_ECHO, pl);
            expect_ok(CMD_ECHO, n, $sformatf("ECHO %0d", n));
            check(rpl.size() == pl.size(), "ECHO length differs");
            foreach (pl[i]) if (i < rpl.size()) check(rpl[i] == pl[i], "ECHO payload differs");
        end

        // ─────────────────────────────────────────────
        $display("Test 2: GET_STATUS, GET_MODE");
        pl.delete();
        cmd(CMD_GET_STATUS, pl);
        expect_ok(CMD_GET_STATUS, 4, "GET_STATUS");
        if (rpl.size() == 4) begin
            check(rpl[0] == 32'h03_02_01_01, $sformatf("status w0 %h", rpl[0]));
            check(rpl[1] == 32'hABCD_EF10, "status w1 (git hash)");
            check(rpl[2] == 32'h137B_0900, $sformatf(
                  "status w2 %h (4987 mV, power, mode TEST, clock present)", rpl[2]));
            check(rpl[3] == 32'h0, $sformatf("status w3 %h (link counters)", rpl[3]));
        end
        cmd(CMD_GET_MODE, pl);
        expect_ok(CMD_GET_MODE, 1, "GET_MODE");
        check(rpl.size() == 1 && rpl[0] == 32'(MODE_TEST), "GET_MODE value");

        // ─────────────────────────────────────────────
        $display("Test 3: clock config and monitor");
        cmd(CMD_GET_CLOCK_CFG, pl);
        expect_ok(CMD_GET_CLOCK_CFG, 3, "GET_CLOCK_CFG");
        check(rpl.size() == 3 && rpl[0] == 0 && rpl[1] == 32'h1062_4DD3 && rpl[2] == 1250,
              $sformatf("clock config defaults %p", rpl));
        cmd(CMD_GET_CLOCK, pl);
        expect_ok(CMD_GET_CLOCK, 7, "GET_CLOCK");
        if (rpl.size() == 7) begin
            check(rpl[0][2:0] == 3'b011, $sformatf("GET_CLOCK flags %b", rpl[0][2:0]));
            check(rpl[1] >= 30 && rpl[1] <= 32, $sformatf("4 MHz period %0d ticks", rpl[1]));
            check(rpl[6] == 125_000_000, "tick frequency");
            $display("    4 MHz target: period %0d, high %0d, low %0d, min %0d, max %0d ticks",
                     rpl[1], rpl[2], rpl[3], rpl[4], rpl[5]);
        end
        set_pl(3, 32'h0000_0101, 32'h1234_5678, 32'h0000_0800);  // TARGET, clear counters
        cmd(CMD_SET_CLOCK_CFG, pl);
        expect_ok(CMD_SET_CLOCK_CFG, 0, "SET_CLOCK_CFG");
        pl.delete();
        cmd(CMD_GET_CLOCK_CFG, pl);
        check(rpl.size() == 3 && rpl[0] == 1 && rpl[1] == 32'h1234_5678 && rpl[2] == 32'h800,
              $sformatf("clock config read back %p", rpl));
        set_pl(3, 32'h0, 32'h1062_4DD3, 32'd1250);  // back to AUTO
        cmd(CMD_SET_CLOCK_CFG, pl);

        // ─────────────────────────────────────────────
        $display("Test 4: bus settings");
        pl.delete();
        cmd(CMD_GET_BUS, pl);
        expect_ok(CMD_GET_BUS, 1, "GET_BUS");
        check(rpl.size() == 1 && rpl[0] == 32'd1024, $sformatf("GET_BUS default %h", rpl[0]));
        set_pl(1, 32'h003C_0010);
        cmd(CMD_SET_BUS, pl);
        expect_ok(CMD_SET_BUS, 0, "SET_BUS");
        pl.delete();
        cmd(CMD_GET_BUS, pl);
        check(rpl.size() == 1 && rpl[0] == 32'h003C_0010, $sformatf("GET_BUS %h", rpl[0]));
        set_pl(1, 32'd1024);
        cmd(CMD_SET_BUS, pl);

        // ─────────────────────────────────────────────
        $display("Test 5: READ");
        for (int k = 0; k < 7; k++) begin
            automatic int n = (k < 5) ? k + 1 : (k == 5) ? 127 : 128;
            read_check(16'($urandom_range(0, 16'hE000)), SPACE_MEM, n);
        end
        read_check(16'hFFFE, SPACE_MEM, 4);  // wraps to 0000
        read_check(16'h3312, SPACE_IO, 4, 1);  // fixed port
        read_check(16'h0040, SPACE_IO, 6);
        read_check(16'h1000, SPACE_M1, 8);
        check(rpl.size() > 0 && rpl[0] == 32'h0, $sformatf("M1 read BS %h", rpl[0]));

        // ─────────────────────────────────────────────
        $display("Test 6: WRITE and FILL");
        write_check(16'h2000, SPACE_MEM, 1);
        write_check(16'h2100, SPACE_MEM, 5);
        write_check(16'h2200, SPACE_MEM, 128);
        write_check(16'h0080, SPACE_IO, 3);
        set_pl(3, ba(16'h3000, SPACE_MEM), 32'd300, 32'h5A);
        cmd(CMD_FILL, pl);
        expect_ok(CMD_FILL, 1, "FILL");
        for (int i = 0; i < 300; i++) check(mem[16'(16'h3000 + i)] == 8'h5A, "FILL data");

        // ─────────────────────────────────────────────
        $display("Test 7: wait states and wait limit");
        read_check(16'hF100, SPACE_MEM, 4);
        if (rpl.size() > 0) begin
            $display("    slow memory: BS %h", rpl[0]);
            check(rpl[0][31:16] > 0 && rpl[0][2:0] == 3'b000, "slow memory: no waits in BS");
        end
        set_pl(1, 32'd5);
        cmd(CMD_SET_BUS, pl);
        hold_wait = 1'b1;
        read_check(16'h0100, SPACE_MEM, 2);
        hold_wait = 1'b0;
        check(rpl.size() > 0 && rpl[0] == {16'd10, 16'h0001}, $sformatf(
              "held /WAIT: BS %h, expected 10 waits + WAIT_TIMEOUT", rpl[0]));
        set_pl(1, 32'd1024);
        cmd(CMD_SET_BUS, pl);

        // ─────────────────────────────────────────────
        $display("Test 8: error responses");
        pl.delete();
        cmd(8'h66, pl);
        expect_err(8'h66, ERR_UNKNOWN_CMD, 0, "unassigned code");
        set_pl(1, 32'h0);
        cmd(CMD_GET_STATUS, pl);
        expect_err(CMD_GET_STATUS, ERR_BAD_LENGTH, 0, "GET_STATUS with a payload");
        set_pl(2, ba(16'h0, SPACE_MEM), 32'd0);
        cmd(CMD_READ, pl);
        expect_err(CMD_READ, ERR_BAD_PARAM, 1, "READ 0 bytes");
        set_pl(2, ba(16'h0, SPACE_MEM), 32'd129);
        cmd(CMD_READ, pl);
        expect_err(CMD_READ, ERR_BAD_PARAM, 1, "READ 129 bytes");
        set_pl(2, 32'h0003_0000, 32'd4);
        cmd(CMD_READ, pl);
        expect_err(CMD_READ, ERR_BAD_PARAM, 0, "READ space 3");
        set_pl(3, ba(16'h0, SPACE_M1), 32'd1, 32'h0);
        cmd(CMD_WRITE, pl);
        expect_err(CMD_WRITE, ERR_BAD_PARAM, 0, "WRITE to M1 space");
        set_pl(3, ba(16'h0, SPACE_MEM), 32'd5, 32'h0);
        cmd(CMD_WRITE, pl);
        expect_err(CMD_WRITE, ERR_BAD_LENGTH, 0, "WRITE 5 bytes in 1 word");
        set_pl(3, ba(16'h0, SPACE_MEM), 32'd65537, 32'h0);
        cmd(CMD_FILL, pl);
        expect_err(CMD_FILL, ERR_BAD_PARAM, 1, "FILL 65537");
        set_pl(1, 32'h11);
        cmd(CMD_SET_MODE, pl);
        expect_err(CMD_SET_MODE, ERR_BAD_PARAM, 0, "SET_MODE RUN, bit 4");
        set_pl(1, 32'h401);
        cmd(CMD_SET_MODE, pl);
        expect_err(CMD_SET_MODE, ERR_BAD_PARAM, 0, "SET_MODE RUN, bit 10");
        set_pl(1, 32'd7);
        cmd(CMD_SET_MODE, pl);
        expect_err(CMD_SET_MODE, ERR_BAD_PARAM, 0, "SET_MODE 7");
        set_pl(3, 32'h3, 32'h0, 32'h0);
        cmd(CMD_SET_CLOCK_CFG, pl);
        expect_err(CMD_SET_CLOCK_CFG, ERR_BAD_PARAM, 0, "SET_CLOCK_CFG source 3");
        set_pl(1, 32'(MODE_STOP));
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE STOP");
        check(rpl.size() == 1 && rpl[0] == 32'(MODE_STOP), "SET_MODE STOP value");
        set_pl(2, ba(16'h0, SPACE_MEM), 32'd4);
        cmd(CMD_READ, pl);
        expect_err(CMD_READ, ERR_WRONG_MODE, 0, "READ in STOP");
        pl.delete();
        cmd(CMD_ECHO, pl);
        expect_ok(CMD_ECHO, 0, "ECHO in STOP");
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE TEST");

        // ─────────────────────────────────────────────
        $display("Test 9: internal clock with the target clock stopped");
        tgt_run = 1'b0;
        #20_000;
        set_pl(3, 32'(CLK_SRC_INTERNAL), 32'h1062_4DD3, 32'd1250);
        cmd(CMD_SET_CLOCK_CFG, pl);
        read_check(16'h4000, SPACE_MEM, 16);
        check(rpl.size() > 0 && rpl[0][2] == 1'b1, "BS INTERNAL not set");
        pl.delete();
        cmd(CMD_GET_STATUS, pl);
        check(rpl.size() == 4 && rpl[2][9:8] == 2'b10, $sformatf(
              "status w2 %h: expected clock absent, on internal", rpl[2]));
        set_pl(3, 32'(CLK_SRC_AUTO), 32'h1062_4DD3, 32'd1250);
        cmd(CMD_SET_CLOCK_CFG, pl);
        tgt_run = 1'b1;
        #20_000;
        pl.delete();
        cmd(CMD_GET_CLOCK, pl);
        check(rpl.size() == 7 && rpl[0][15:8] != 0, "clock loss not counted");
        set_pl(3, 32'(CLK_SRC_AUTO) | 32'h100, 32'h1062_4DD3, 32'd1250);  // clear counters
        cmd(CMD_SET_CLOCK_CFG, pl);
        pl.delete();
        cmd(CMD_GET_CLOCK, pl);
        check(rpl.size() == 7 && rpl[0][31:8] == 0 && rpl[0][0], $sformatf(
              "GET_CLOCK w0 %h after clearing the counters", rpl.size() == 7 ? rpl[0] : 0));

        // ─────────────────────────────────────────────
        $display("Test 10: 60 random READ/WRITE commands");
        for (int k = 0; k < 60; k++) begin
            automatic int n = $urandom_range(1, 128);
            automatic logic [15:0] a = 16'($urandom);
            if ($urandom_range(0, 1) != 0) read_check(a, SPACE_MEM, n);
            else write_check(a, SPACE_MEM, n);
        end
        pl.delete();
        cmd(CMD_GET_STATUS, pl);
        check(rpl.size() == 4 && rpl[3] == 0, $sformatf("link counters %h at the end", rpl[3]));

        // ─────────────────────────────────────────────
        $display("Test 11: RAM test, all sub-tests, 2 passes, busy rules");
        set_pl(5, 32'h5000, 32'h503F, 32'h7, 32'd2, 32'h1234);
        cmd(CMD_RAM_TEST, pl);
        expect_ok(CMD_RAM_TEST, 0, "RAM_TEST start");
        set_pl(2, ba(16'h0, SPACE_MEM), 32'd4);
        cmd(CMD_READ, pl);
        expect_err(CMD_READ, ERR_BUSY, 0, "READ while a test runs");
        set_pl(1, 32'(MODE_STOP));
        cmd(CMD_SET_MODE, pl);
        expect_err(CMD_SET_MODE, ERR_BUSY, 0, "SET_MODE while a test runs");
        set_pl(3, 32'h7000, 32'h7001, 32'd1);
        cmd(CMD_ROM_CRC, pl);
        expect_err(CMD_ROM_CRC, ERR_BUSY, 0, "second test while a test runs");
        pl.delete();
        cmd(CMD_GET_STATUS, pl);
        check(rpl.size() == 4 && rpl[2][10], "GET_STATUS: test-running bit not set");
        wait_test();
        check(rpl[0] == st0(TEST_RAM, 0, 1, 0, 0), $sformatf("RAM test status w0 %h", rpl[0]));
        check(rpl[1] == 2 && rpl[2] == 0, $sformatf("RAM test: %0d passes, %0d errors", rpl[1],
                                                    rpl[2]));
        check(rpl[7] == 32'h0, $sformatf("RAM test BS %h", rpl[7]));
        pl.delete();
        cmd(CMD_GET_TEST_ERRORS, pl);
        expect_ok(CMD_GET_TEST_ERRORS, 0, "GET_TEST_ERRORS after a clean test");

        // ─────────────────────────────────────────────
        $display("Test 12: RAM test on a stuck data bit");
        set_pl(5, 32'h6000, 32'h6003, 32'h1, 32'd1, 32'd0);  // walking 0s
        cmd(CMD_RAM_TEST, pl);
        wait_test();
        check(rpl[0] == st0(TEST_RAM, 0, 1, 0, 0) && rpl[2] == 4 &&
              rpl[3] == 32'hFFF7_6000 && rpl[4] == 32'hFFF7_6003, $sformatf(
              "walking 0s: status %p (expected 4 errors, F7 read as FF at 6000..6003)", rpl));
        pl.delete();
        cmd(CMD_GET_TEST_ERRORS, pl);
        expect_ok(CMD_GET_TEST_ERRORS, 4, "GET_TEST_ERRORS");
        for (int i = 0; i < 4 && i < rpl.size(); i++) begin
            check(rpl[i] == {16'hFFF7, 16'(16'h6000 + i)}, $sformatf("error log %0d: %h", i,
                                                                     rpl[i]));
        end
        set_pl(5, 32'h6000, 32'h6003, 32'h101, 32'd1, 32'd0);  // stop on the first error
        cmd(CMD_RAM_TEST, pl);
        wait_test();
        check(rpl[0] == st0(TEST_RAM, 0, 0, 1, 0) && rpl[2] == 1, $sformatf(
              "stop on error: w0 %h, %0d errors", rpl[0], rpl[2]));
        set_pl(5, 32'h6000, 32'h60FF, 32'h4, 32'd1, 32'hBEEF);  // random: log fills up
        cmd(CMD_RAM_TEST, pl);
        wait_test();
        $display("    random test over the stuck bit: %0d errors", rpl[2]);
        check(rpl[2] > 32 && rpl[2] < 256, "random test: error count");
        pl.delete();
        cmd(CMD_GET_TEST_ERRORS, pl);
        expect_ok(CMD_GET_TEST_ERRORS, 32, "GET_TEST_ERRORS, full log");

        // ─────────────────────────────────────────────
        $display("Test 13: ROM CRC, stable and intermittent");
        set_pl(3, 32'h7000, 32'h70FF, 32'd3);
        cmd(CMD_ROM_CRC, pl);
        expect_ok(CMD_ROM_CRC, 0, "ROM_CRC start");
        wait_test();
        check(rpl[0] == st0(TEST_ROM_CRC, 0, 1, 0, 0) && rpl[1] == 3, $sformatf(
              "ROM CRC status %h, %0d passes", rpl[0], rpl[1]));
        check(rpl[5] == ref_crc(16'h7000, 256) && rpl[6] == rpl[5], $sformatf(
              "ROM CRC %h / first %h, expected %h", rpl[5], rpl[6], ref_crc(16'h7000, 256)));
        begin
            automatic logic [31:0] crc_before = ref_crc(16'h7000, 256);
            set_pl(3, 32'h7000, 32'h70FF, 32'd0);  // until stopped
            cmd(CMD_ROM_CRC, pl);
            wait_passes(1);
            mem[16'h7010] = ~mem[16'h7010];  // the "ROM" changes under test
            wait_passes(3);
            pl.delete();
            cmd(CMD_STOP_TEST, pl);
            expect_ok(CMD_STOP_TEST, 8, "STOP_TEST");
            check(rpl.size() == 8 && rpl[0] == st0(TEST_ROM_CRC, 0, 0, 0, 1) &&
                  rpl[6] == crc_before && rpl[5] == ref_crc(16'h7000, 256), $sformatf(
                  "intermittent ROM: status %p", rpl));
        end
        read_check(16'h7000, SPACE_MEM, 16);  // bus usable again after STOP_TEST

        // ─────────────────────────────────────────────
        $display("Test 14: read loop on a fixed I/O port");
        begin
            automatic int n0 = n_io_rd;
            set_pl(3, ba(16'h1234, SPACE_IO, 1), 32'd10, 32'd5);
            cmd(CMD_READ_LOOP, pl);
            expect_ok(CMD_READ_LOOP, 0, "READ_LOOP start");
            wait_test();
            check(rpl[0] == st0(TEST_READ_LOOP, 0, 1, 0, 0) && rpl[1] == 5, $sformatf(
                  "read loop status %h, %0d passes", rpl[0], rpl[1]));
            check(n_io_rd - n0 == 50, $sformatf("read loop: %0d I/O reads, expected 50",
                                                n_io_rd - n0));
            check(rpl[5] == ref_crc(16'h1234, 10, 1), "read loop CRC");
        end

        // ─────────────────────────────────────────────
        $display("Test 15: write loop, alternating value; stop an endless loop");
        set_pl(4, ba(16'h7800, SPACE_MEM), 32'd16, 32'd2, 32'h1A5);  // A5, then 5A
        cmd(CMD_WRITE_LOOP, pl);
        expect_ok(CMD_WRITE_LOOP, 0, "WRITE_LOOP start");
        wait_test();
        check(rpl[0] == st0(TEST_WRITE_LOOP, 0, 1, 0, 0) && rpl[1] == 2, $sformatf(
              "write loop status %h, %0d passes", rpl[0], rpl[1]));
        for (int i = 0; i < 16; i++) check(mem[16'h7800+16'(i)] == 8'h5A, "write loop data");
        set_pl(4, ba(16'h7900, SPACE_MEM), 32'd4, 32'd0, 32'h3C);
        cmd(CMD_WRITE_LOOP, pl);
        #200_000;
        pl.delete();
        cmd(CMD_STOP_TEST, pl);
        check(rpl.size() == 8 && rpl[0] == st0(TEST_WRITE_LOOP, 0, 0, 0, 0) && rpl[1] > 10,
              $sformatf("stopped write loop: %p", rpl));
        cmd(CMD_STOP_TEST, pl);  // nothing running: just reports
        expect_ok(CMD_STOP_TEST, 8, "STOP_TEST when idle");

        // ─────────────────────────────────────────────
        $display("Test 16: test command parameter errors");
        set_pl(5, 32'h5010, 32'h5000, 32'h7, 32'd1, 32'd0);
        cmd(CMD_RAM_TEST, pl);
        expect_err(CMD_RAM_TEST, ERR_BAD_PARAM, 1, "RAM_TEST end < start");
        set_pl(5, 32'h5000, 32'h5010, 32'h100, 32'd1, 32'd0);
        cmd(CMD_RAM_TEST, pl);
        expect_err(CMD_RAM_TEST, ERR_BAD_PARAM, 2, "RAM_TEST no sub-test");
        set_pl(3, 32'h0003_0000, 32'd4, 32'd1);
        cmd(CMD_READ_LOOP, pl);
        expect_err(CMD_READ_LOOP, ERR_BAD_PARAM, 0, "READ_LOOP space 3");
        set_pl(3, ba(16'h0, SPACE_MEM), 32'd0, 32'd1);
        cmd(CMD_READ_LOOP, pl);
        expect_err(CMD_READ_LOOP, ERR_BAD_PARAM, 1, "READ_LOOP 0 bytes");
        set_pl(4, ba(16'h0, SPACE_M1), 32'd4, 32'd1, 32'd0);
        cmd(CMD_WRITE_LOOP, pl);
        expect_err(CMD_WRITE_LOOP, ERR_BAD_PARAM, 0, "WRITE_LOOP to M1 space");
        set_pl(2, 32'h7000, 32'h70FF);
        cmd(CMD_ROM_CRC, pl);
        expect_err(CMD_ROM_CRC, ERR_BAD_LENGTH, 0, "ROM_CRC 2 words");
        set_pl(1, 32'(MODE_STOP));
        cmd(CMD_SET_MODE, pl);
        set_pl(3, 32'h7000, 32'h70FF, 32'd1);
        cmd(CMD_ROM_CRC, pl);
        expect_err(CMD_ROM_CRC, ERR_WRONG_MODE, 0, "ROM_CRC in STOP");
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);

        // ─────────────────────────────────────────────
        $display("Test 17: GET_PINS");
        int_n    = 1'b0;
        reset_n  = 1'b0;
        busreq_n = 1'b1;
        nmi_n    = 1'b1;
        read_check(16'h1238, SPACE_MEM, 1);  // leaves A = 0x1238 (A3 = 1: probe high)
        pl.delete();
        cmd(CMD_GET_PINS, pl);
        expect_ok(CMD_GET_PINS, 6, "GET_PINS");
        if (rpl.size() == 6) begin
            check(rpl[0][15:0] == 16'h1238, $sformatf("GET_PINS address %h", rpl[0][15:0]));
            check(rpl[0][31:24] == 8'h00, "GET_PINS w0 reserved bits");
            check(rpl[1] == 32'h0000_00FF, $sformatf("GET_PINS controls %h (all inactive)", rpl[1]));
            check(rpl[2][4:0] == 5'b10101 && rpl[2][6] && rpl[2][31:7] == '0, $sformatf(
                  "GET_PINS inputs %b (/WAIT 1 /INT 0 /NMI 1 /RESET 0 /BUSREQ 1, probe 1)",
                  rpl[2][6:0]));
        end
        int_n   = 1'b1;
        reset_n = 1'b1;
        // activity: nothing moved since the last GET_PINS except /INT and /RESET just now
        cmd(CMD_GET_PINS, pl);
        expect_ok(CMD_GET_PINS, 6, "GET_PINS activity");
        if (rpl.size() == 6) begin
            check(rpl[3] == '0 && rpl[4] == '0, $sformatf(
                  "GET_PINS no bus activity (w3 %h w4 %h)", rpl[3], rpl[4]));
            check(rpl[5][4:0] == 5'b01010, $sformatf(
                  "GET_PINS activity %b (/INT and /RESET changed)", rpl[5][4:0]));
            check(rpl[2][1] && rpl[2][3], "GET_PINS /INT and /RESET now high");
        end
        // a low pulse that is over before the read: level high, toggling
        #500ns nmi_n = 1'b0;
        #300ns nmi_n = 1'b1;
        cmd(CMD_GET_PINS, pl);
        expect_ok(CMD_GET_PINS, 6, "GET_PINS pulse");
        if (rpl.size() == 6) begin
            check(rpl[2][2] && rpl[5][4:0] == 5'b00100, $sformatf(
                  "GET_PINS /NMI pulse: level %b, activity %b", rpl[2][2], rpl[5][4:0]));
        end
        // reported once: the next read sees no activity
        cmd(CMD_GET_PINS, pl);
        expect_ok(CMD_GET_PINS, 6, "GET_PINS after pulse");
        if (rpl.size() == 6) begin
            check(rpl[5][4:0] == '0, $sformatf("GET_PINS activity cleared %b", rpl[5][4:0]));
        end
        // a pulse older than the window is not reported, even with no read in between
        #500ns busreq_n = 1'b0;
        #300ns busreq_n = 1'b1;
        #((lpPIN_ACT_CYCLES * 8 + 2000) * 1ns);
        cmd(CMD_GET_PINS, pl);
        expect_ok(CMD_GET_PINS, 6, "GET_PINS after window");
        if (rpl.size() == 6) begin
            check(rpl[2][4] && rpl[5][4:0] == '0, $sformatf(
                  "GET_PINS old /BUSREQ pulse: level %b, activity %b", rpl[2][4], rpl[5][4:0]));
        end
        // inside the window it is
        #500ns busreq_n = 1'b0;
        #300ns busreq_n = 1'b1;
        #((lpPIN_ACT_CYCLES * 8 / 2 - 2000) * 1ns);
        cmd(CMD_GET_PINS, pl);
        expect_ok(CMD_GET_PINS, 6, "GET_PINS within window");
        if (rpl.size() == 6) begin
            check(rpl[5][4] == 1'b1, "GET_PINS /BUSREQ pulse half a window ago");
        end

        // ─────────────────────────────────────────────
        $display("Test 18: idle behaviours: watchdog kick, DRAM refresh");
        pl.delete();
        cmd(CMD_GET_IDLE, pl);
        expect_ok(CMD_GET_IDLE, 4, "GET_IDLE");
        check(rpl.size() == 4 && rpl[0] == 0 && rpl[1] == 0 && rpl[2] == 0 && rpl[3] == 0,
              $sformatf("GET_IDLE defaults %p", rpl));
        // memory write 0xA5 to 0x4000 every 50 us
        set_pl(3, 32'h00A5_0001, 32'h0000_4000, 32'd50);
        n_kick = 0;
        cmd(CMD_SET_IDLE, pl);
        expect_ok(CMD_SET_IDLE, 0, "SET_IDLE");
        #500_000;
        pl.delete();
        cmd(CMD_GET_IDLE, pl);
        check(rpl.size() == 4 && rpl[0] == 32'h00A5_0001 && rpl[1] == 32'h4000 && rpl[2] == 50,
              $sformatf("GET_IDLE read back %p", rpl));
        $display("    500 us: %0d kicks seen, %0d counted by the pod", n_kick, rpl[3]);
        check(n_kick >= 9 && n_kick <= 11, $sformatf("%0d kicks in 500 us at 50 us", n_kick));
        check(rpl.size() == 4 && int'(rpl[3]) == n_kick, "kick count");
        check(mem[16'h4000] == 8'hA5, "kick value");
        // add refresh (M1 at 0x0100); bus commands and a test still see only their own cycles
        set_pl(3, 32'h00A5_0003, 32'h0100_4000, 32'd50);
        cmd(CMD_SET_IDLE, pl);
        n_m1 = 0;
        #100_000;
        $display("    refresh: %0d M1 cycles in 100 us", n_m1);
        check(n_m1 >= 60, $sformatf("only %0d refresh cycles in 100 us", n_m1));
        for (int k = 0; k < 6; k++) read_check(16'($urandom_range(0, 16'hE000)), SPACE_MEM, 37);
        write_check(16'h2300, SPACE_MEM, 64);
        set_pl(3, 32'h7000, 32'h70FF, 32'd3);
        cmd(CMD_ROM_CRC, pl);
        expect_ok(CMD_ROM_CRC, 0, "ROM_CRC with refresh on");
        wait_test();
        check(rpl.size() == 8 && rpl[0] == st0(TEST_ROM_CRC, 0, 1, 0, 0) && rpl[1] == 3 &&
              rpl[5] == ref_crc(16'h7000, 256), $sformatf("ROM_CRC with refresh: %p", rpl));
        // STOP mode: no idle cycles
        set_pl(1, 32'(MODE_STOP));
        cmd(CMD_SET_MODE, pl);
        #5_000;
        n_m1 = 0;
        #50_000;
        check(n_m1 == 0, $sformatf("%0d M1 cycles in STOP mode", n_m1));
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);
        set_pl(3, 32'h0000_0201, 32'h0, 32'd10);
        cmd(CMD_SET_IDLE, pl);
        expect_err(CMD_SET_IDLE, ERR_BAD_PARAM, 0, "SET_IDLE watchdog space M1");
        set_pl(3, 32'h0, 32'h0, 32'h0);
        cmd(CMD_SET_IDLE, pl);
        #5_000;
        n_m1   = 0;
        n_kick = 0;
        #100_000;
        check(n_m1 == 0 && n_kick == 0, "idle cycles after SET_IDLE off");

        // ─────────────────────────────────────────────
        $display("Test 19: signature analysis");
        pl.delete();
        cmd(CMD_GET_SIGNATURE, pl);
        expect_ok(CMD_GET_SIGNATURE, 4, "GET_SIGNATURE");
        check(rpl.size() == 4 && rpl[0] == 0 && rpl[2] == 0, "signature before SIG_CONFIG");
        // one window per pass, delay 2
        set_pl(3, 32'h1, 32'h0, 32'd2);
        cmd(CMD_SIG_CONFIG, pl);
        expect_ok(CMD_SIG_CONFIG, 0, "SIG_CONFIG");
        set_pl(3, ba(16'h1000, SPACE_MEM), 32'd64, 32'd4);
        cmd(CMD_READ_LOOP, pl);
        wait_test();
        pl.delete();
        cmd(CMD_GET_SIGNATURE, pl);
        expect_ok(CMD_GET_SIGNATURE, 4, "GET_SIGNATURE");
        if (rpl.size() == 4) begin
            $display("    64-byte sweep: signature %h (expected %h), %0d samples, %0d windows",
                     rpl[0][15:0], ref_sig(16'h1000, 64), rpl[1], rpl[2]);
            check(rpl[0][15:0] == ref_sig(16'h1000, 64), "signature value");
            check(rpl[0][21:16] == 6'b010011, $sformatf("signature flags %b (valid, stable, en)",
                                                        rpl[0][21:16]));
            check(rpl[1] == 64 && rpl[2] == 4 && rpl[3] == {16'd0, ref_sig(16'h1000, 64)},
                  "signature samples / windows / first");
        end
        // address-qualified: 0x1008..0x1017 within each sweep
        set_pl(3, 32'h3, 32'h1017_1008, 32'd0);
        cmd(CMD_SIG_CONFIG, pl);
        set_pl(3, ba(16'h1000, SPACE_MEM), 32'd64, 32'd2);
        cmd(CMD_READ_LOOP, pl);
        wait_test();
        pl.delete();
        cmd(CMD_GET_SIGNATURE, pl);
        check(rpl.size() == 4 && rpl[0][15:0] == ref_sig(16'h1008, 16) && rpl[1] == 16 &&
              rpl[2] == 2 && rpl[0][17:16] == 2'b11, $sformatf(
              "address-qualified signature %p, expected %h x16, 2 windows", rpl,
              ref_sig(16'h1008, 16)));
        // unrelated probe signal: unstable
        probe_mode = 1'b1;
        set_pl(3, 32'h1, 32'h0, 32'd0);
        cmd(CMD_SIG_CONFIG, pl);
        set_pl(3, ba(16'h1000, SPACE_MEM), 32'd64, 32'd4);
        cmd(CMD_READ_LOOP, pl);
        wait_test();
        pl.delete();
        cmd(CMD_GET_SIGNATURE, pl);
        check(rpl.size() == 4 && rpl[0][16] && rpl[0][18] && rpl[2] == 4, $sformatf(
              "noise probe: not flagged as changed %p", rpl));
        probe_mode = 1'b0;
        set_pl(3, 32'h1, 32'h0, 32'd16);
        cmd(CMD_SIG_CONFIG, pl);
        expect_err(CMD_SIG_CONFIG, ERR_BAD_PARAM, 2, "SIG_CONFIG delay 16");

        // ─────────────────────────────────────────────
        $display("Test 20: pin short test");
        pl.delete();
        cmd(CMD_PIN_SHORT_TEST, pl);
        expect_ok(CMD_PIN_SHORT_TEST, 4, "PIN_SHORT_TEST");
        check(rpl.size() == 4 && rpl[0] == 0 && rpl[1] == 0 && rpl[2] == 0, $sformatf(
              "clean board: %p", rpl));
        read_check(16'h0200, SPACE_MEM, 16);  // bus still works afterwards
        stuck0[5] = 1'b1;  // A5 stuck low
        pl.delete();
        cmd(CMD_PIN_SHORT_TEST, pl);
        check(rpl.size() == 4 && rpl[0] == 32'h20 && rpl[1] == 0 && rpl[2] == {16'd0, 8'd5, 8'd24} &&
              rpl[3] == 32'hFF00_0000, $sformatf("A5 stuck low: %p", rpl));
        stuck0 = '0;
        stuck1[26] = 1'b1;  // /IORQ stuck high
        cmd(CMD_PIN_SHORT_TEST, pl);
        check(rpl.size() == 4 && rpl[0] == 0 && rpl[1] == 32'h0400_0000 &&
              rpl[2] == {16'd0, 8'd50, 8'd1}, $sformatf("/IORQ stuck high: %p", rpl));
        stuck1 = '0;
        sh_en  = 1'b1;  // D2-D3 shorted
        sh_a   = 18;
        sh_b   = 19;
        cmd(CMD_PIN_SHORT_TEST, pl);
        check(rpl.size() == 4 && rpl[0] == 32'h000C_0000 && rpl[1] == 0 &&
              rpl[2] == {16'd0, 8'd18, 8'd4}, $sformatf("D2-D3 short: %p", rpl));
        sh_en  = 1'b0;
        pwr_ok = 1'b0;
        cmd(CMD_PIN_SHORT_TEST, pl);
        expect_err(CMD_PIN_SHORT_TEST, ERR_NO_POWER, 0, "PIN_SHORT_TEST without power");
        pwr_ok = 1'b1;
        #1_000;
        // power lost during the test
        fork
            begin
                #15_000;
                pwr_ok = 1'b0;
            end
        join_none
        cmd(CMD_PIN_SHORT_TEST, pl);
        expect_err(CMD_PIN_SHORT_TEST, ERR_NO_POWER, 0, "PIN_SHORT_TEST power lost");
        pwr_ok = 1'b1;
        #1_000;
        set_pl(1, 32'(MODE_STOP));
        cmd(CMD_SET_MODE, pl);
        pl.delete();
        cmd(CMD_PIN_SHORT_TEST, pl);
        expect_err(CMD_PIN_SHORT_TEST, ERR_WRONG_MODE, 0, "PIN_SHORT_TEST in STOP");
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);
        read_check(16'h0300, SPACE_MEM, 8);

        // ─────────────────────────────────────────────
        $display("Test 21: RUN: program, HALT, registers, Stop");
        foreach (mem[i]) mem[i] = 8'h00;  // NOP
        // 0000 LD SP,8000h / LD HL,5000h / LD B,10h
        // 0008 loop: LD (HL),B / INC HL / DJNZ loop
        // 000C IN A,(20h) / OUT (21h),A / CALL 0020h / HALT
        // 0020 LD A,5Ah / LD (5010h),A / RET
        poke('h0000, "31 00 80 21 00 50 06 10 70 23 10 FC DB 20 D3 21 CD 20 00 76");
        poke('h0020, "3E 5A 32 10 50 C9");
        io[8'h20] = 8'hC3;
        io[8'h21] = 8'h00;
        pwr_ok = 1'b0;
        #1000;
        set_pl(1, 32'(MODE_RUN));
        cmd(CMD_SET_MODE, pl);
        expect_err(CMD_SET_MODE, ERR_NO_POWER, 0, "SET_MODE RUN without target power");
        pwr_ok = 1'b1;
        #1000;
        run_chk = 1'b1;
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE RUN");
        check(rpl.size() == 1 && rpl[0] == 32'(MODE_RUN), "SET_MODE RUN value");
        #400_000;
        check(!halt_n, "RUN: /HALT not low at the end of the program");
        for (int i = 0; i < 16; i++) begin
            check(mem[16'h5000+16'(i)] == 8'(16 - i), $sformatf("RUN: mem[%h] = %h", 32'h5000 + i,
                                                                 mem[16'h5000+16'(i)]));
        end
        check(io[8'h21] == 8'hC3, $sformatf("RUN: OUT (21h) = %h", io[8'h21]));
        check(mem[16'h5010] == 8'h5A, "RUN: LD (5010h),A");
        check(mem[16'h7FFF] == 8'h00 && mem[16'h7FFE] == 8'h13, "RUN: CALL return address");
        run_status();
        if (rpl.size() == 8) begin
            check(rpl[0][0] && rpl[0][3] && !rpl[0][1] && !rpl[0][7], $sformatf(
                  "RUN status flags %h", rpl[0]));
            check(rpl[1] == 32'h0014 || rpl[1] == 32'h0013, $sformatf("RUN last fetch %h",
                                                                         rpl[1]));
            check(rpl[2] > 100 && rpl[3] > rpl[2] && rpl[4] == 0, $sformatf(
                  "RUN counters %p", rpl));
        end
        pl.delete();
        cmd(CMD_GET_STATUS, pl);
        check(rpl.size() == 4 && rpl[2][3:0] == 4'(MODE_RUN) && !rpl[2][5], $sformatf(
              "GET_STATUS in RUN %h", rpl.size() == 4 ? rpl[2] : 0));
        set_pl(2, ba(16'h0, SPACE_MEM), 32'd4);
        cmd(CMD_READ, pl);
        expect_err(CMD_READ, ERR_WRONG_MODE, 0, "READ in RUN");
        cpu_regs();
        if (rpl.size() == 7) begin
            check(rpl[0][15:8] == 8'h5A, $sformatf("REGS A = %h", rpl[0][15:8]));
            check(rpl[1][15:8] == 8'h00, "REGS B");
            check(rpl[3][15:0] == 16'h5010, $sformatf("REGS HL = %h", rpl[3][15:0]));
            check(rpl[5][15:0] == 16'h8000, $sformatf("REGS SP = %h", rpl[5][15:0]));
            check(rpl[6][24] && !rpl[6][25], $sformatf("REGS flags %h", rpl[6]));
        end
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE TEST from RUN");
        #5_000;
        run_chk = 1'b0;
        run_status();
        if (rpl.size() == 8) begin
            check(!rpl[0][0] && rpl[0][7] && !rpl[0][8], $sformatf("Stopped flags %h", rpl[0]));
        end
        cpu_regs();
        check(rpl.size() == 7 && rpl[6][25] && rpl[0][15:8] == 8'h5A, "REGS after Stop");
        check(halt_n && busak_n && mreq_n && rd_n && wr_n && !data_oe, "TEST idle pins after Stop");
        read_check(16'h5000, SPACE_MEM, 17);
        write_check(16'h5100, SPACE_MEM, 8);
        $display("  RUN strobe latency %0.1f-%0.1f ns", lat_min, lat_max);

        // ─────────────────────────────────────────────
        $display("Test 22: RUN: board /RESET pulse, IM 1 interrupts, NMI, /WAIT, /RESET, Stop");
        foreach (mem[i]) mem[i] = 8'h00;
        // 0000 LD SP,8000h / IM 1 / EI / LD HL,0
        // 0009 loop: INC HL / LD (5100h),HL / JR loop
        // 0038 PUSH AF / LD A,(5110h) / INC A / LD (5110h),A / POP AF / EI / RET
        // 0066 PUSH AF / LD A,(5120h) / INC A / LD (5120h),A / POP AF / RETN
        poke('h0000, "31 00 80 ED 56 FB 21 00 00 23 22 00 51 18 FA");
        poke('h0038, "F5 3A 10 51 3C 32 10 51 F1 FB C9");
        poke('h0066, "F5 3A 20 51 3C 32 20 51 F1 ED 45");
        n_tgt_rst = 0;
        run_chk = 1'b1;
        set_pl(1, 32'h100 | 32'(MODE_RUN));
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE RUN with /RESET pulse");
        #300_000;
        run_status();
        check(rpl.size() == 8 && rpl[0][1] && rpl[0][9] && rpl[2] == 0,
              "RUN: core held in reset during the board /RESET pulse");
        #2_500_000;
        check(n_tgt_rst == 1, "RUN: one board /RESET pulse");
        check(mem[16'h5101] == 8'h00 && mem[16'h5100] != 8'h00, $sformatf(
              "RUN: main loop running (HL = %h%h)", mem[16'h5101], mem[16'h5100]));
        for (int k = 0; k < 3; k++) begin
            int_n = 1'b0;
            @(negedge iorq_n iff !m1_n);
            #200;
            int_n = 1'b1;
            #50_000;
        end
        nmi_n = 1'b0;
        #2_000;
        nmi_n = 1'b1;
        #50_000;
        check(mem[16'h5110] == 8'd3, $sformatf("RUN: %0d interrupts serviced", mem[16'h5110]));
        check(mem[16'h5120] == 8'd1, $sformatf("RUN: %0d NMIs serviced", mem[16'h5120]));
        hold_wait = 1'b1;
        #20_000;
        hold_wait = 1'b0;
        #10_000;
        run_status();
        if (rpl.size() == 8) begin
            check(rpl[4] == {16'd1, 16'd3}, $sformatf("RUN: INT acks / NMIs %h", rpl[4]));
            check(rpl[5] >= 70, $sformatf("RUN: %0d wait states", rpl[5]));
            check(rpl[0][31:16] == 0 && rpl[7] >= 1, $sformatf("RUN: w0 %h, %0d ms", rpl[0],
                                                               rpl[7]));
        end
        // target /RESET: the core restarts (HL counts from 0 again)
        cpu_regs();
        begin
            automatic logic [15:0] hl0 = rpl.size() == 7 ? rpl[3][15:0] : 16'h0;
            reset_n = 1'b0;
        #2_000;
            reset_n = 1'b1;
            #20_000;
            run_status();
            check(rpl.size() == 8 && rpl[0][31:16] == 16'd1 && rpl[0][0], $sformatf(
                  "RUN: target /RESET counted (w0 %h)", rpl.size() == 8 ? rpl[0] : 0));
            cpu_regs();
            check(rpl.size() == 7 && rpl[3][15:0] < hl0 && rpl[6][17:16] == 2'd1, $sformatf(
                  "RUN: restart after /RESET (HL %h -> %h)", hl0, rpl.size() == 7 ? rpl[3] : 0));
        end
        // Stop with /WAIT held low: cut after the wait limit (1024 by default)
        hold_wait = 1'b1;
        #5_000;
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE TEST with /WAIT low");
        set_pl(2, ba(16'h0, SPACE_MEM), 32'd4);
        cmd(CMD_READ, pl);
        expect_err(CMD_READ, ERR_BUSY, 0, "READ while leaving RUN");
        #300_000;
        run_chk = 1'b0;
        run_status();
        check(rpl.size() == 8 && !rpl[0][0] && rpl[0][7] && rpl[0][8], $sformatf(
              "Stop cut at the wait limit (w0 %h)", rpl.size() == 8 ? rpl[0] : 0));
        hold_wait = 1'b0;
        read_check(16'h0000, SPACE_MEM, 8);

        // ─────────────────────────────────────────────
        $display("Test 23: RUN: /BUSREQ grants the bus");
        n_busak = 0;
        run_chk = 1'b1;
        set_pl(1, 32'(MODE_RUN));
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE RUN");
        #100_000;
        busreq_n = 1'b0;
        #20_000;
        check(!busak_n && bus_float, "/BUSACK not low with /BUSREQ");
        run_status();
        check(rpl.size() == 8 && rpl[0][4], "run status: bus granted");
        begin
            automatic logic [31:0] f0 = rpl.size() == 8 ? rpl[2] : 0;
            #20_000;
            run_status();
            check(rpl.size() == 8 && rpl[2] == f0, "no fetches while the bus is granted");
        end
        busreq_n = 1'b1;
        #50_000;
        check(busak_n && n_busak == 1, "/BUSACK released");
        run_status();
        check(rpl.size() == 8 && !rpl[0][4], "run status: bus back");
        set_pl(1, 32'(MODE_STOP));
        cmd(CMD_SET_MODE, pl);
        expect_ok(CMD_SET_MODE, 1, "SET_MODE STOP from RUN");
        #10_000;
        run_chk = 1'b0;
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);
        read_check(16'h5100, SPACE_MEM, 2);

        // ─────────────────────────────────────────────
        $display("Test 24: field update: FW_ENTER_UPDATER");
        cmd(CMD_FW_INFO, pl0);
        expect_err(CMD_FW_INFO, ERR_WRONG_MODE, 0, "FW_INFO in the application");
        cmd(CMD_FW_WRITE, pl0);
        expect_err(CMD_FW_WRITE, ERR_WRONG_MODE, 0, "FW_WRITE in the application");
        cmd(CMD_GET_STATUS, pl0);
        check(rpl.size() == 4 && rpl[2][7:4] == pIMAGE_APP, "GET_STATUS image: application");
        set_pl(1, 32'd0);
        cmd(CMD_FW_ENTER_UPDATER, pl);
        expect_err(CMD_FW_ENTER_UPDATER, ERR_BAD_LENGTH, 0, "FW_ENTER_UPDATER length");
        set_pl(1, 32'(MODE_STOP));
        cmd(CMD_SET_MODE, pl);
        cmd(CMD_FW_ENTER_UPDATER, pl0);
        expect_err(CMD_FW_ENTER_UPDATER, ERR_WRONG_MODE, 0, "FW_ENTER_UPDATER in STOP");
        set_pl(1, 32'(MODE_TEST));
        cmd(CMD_SET_MODE, pl);
        check(n_enter == 0, "reconfiguration requested by an error");
        cmd(CMD_FW_ENTER_UPDATER, pl0);
        expect_ok(CMD_FW_ENTER_UPDATER, 0, "FW_ENTER_UPDATER");
        #1000;
        check(n_enter == 1, "FW_ENTER_UPDATER: no reconfiguration request");

        // Final report
        $display("");
        $display("Tests completed at %0t: %0d responses", $time, n_rsp);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");
        #100;
        $finish;
    end

endmodule

`default_nettype wire
