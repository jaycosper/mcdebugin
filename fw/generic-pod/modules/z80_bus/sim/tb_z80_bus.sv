`timescale 1ns / 1ps
`default_nettype none

// Testbench for z80_bus, driven by tgt_clock from a target clock model.
//
// A golden model runs on the target clock edges themselves (event-driven, exact edge times):
// it follows each machine cycle from the Z80 datasheet rules, samples /WAIT and data at the
// edge instant, and at every edge checks the pins the DUT showed during the half T-state that
// just ended (controls, address, data out). Results (read data, wait count, R register) are
// compared at o_done. A target bus model provides memory and I/O space and a /WAIT generator.
//
// "Narrow" modes make the target drive read data, or assert /WAIT, only from 10 ns before to
// 1 ns after each clock edge, so a DUT sampling on the wrong side of the edge fails (§10.6).
module tb_z80_bus;
    import protocol_pkg::*;

    localparam int lpLOSS_CYCLES = 1250;

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 50_000_000;
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    // ────────────────────────────────────────────────
    // Target clock model
    // ────────────────────────────────────────────────
    logic tgt_clk = 1'b0;
    bit tgt_run = 1'b0;
    real hi_ns = 125.0, lo_ns = 125.0;

    initial begin
        #2.3;
        forever begin
            if (!tgt_run) begin
                wait (tgt_run);
            end
            tgt_clk = 1'b1;
            #(hi_ns);
            tgt_clk = 1'b0;
            #(lo_ns);
        end
    end

    task automatic set_clock(real freq_mhz, real duty);
        hi_ns = 1000.0 / freq_mhz * duty;
        lo_ns = 1000.0 / freq_mhz * (1.0 - duty);
    endtask

    // ────────────────────────────────────────────────
    // DUTs
    // ────────────────────────────────────────────────
    clk_src_t src_sel = CLK_SRC_TARGET;
    logic [31:0] nco_step = '0;
    logic ce_rise, ce_fall, src_internal, tgt_lost;

    tgt_clock u_clk (
        .i_clk         (clk),
        .i_rst_n       (rst_n),
        .i_tgt_clk     (tgt_clk),
        .i_src_sel     (src_sel),
        .i_nco_step    (nco_step),
        .i_loss_timeout(24'(lpLOSS_CYCLES)),
        .i_bus_idle    (1'b1),
        .i_clear_counts(1'b0),
        .o_ce_rise     (ce_rise),
        .o_ce_fall     (ce_fall),
        .o_src_internal(src_internal),
        .o_tgt_level   (),
        .o_tgt_present (),
        .o_tgt_lost    (tgt_lost),
        .o_glitch      (),
        .o_glitch_count(),
        .o_loss_count  (),
        .o_meas_valid  (),
        .o_meas_update (),
        .o_period_avg  (),
        .o_high_avg    (),
        .o_low_avg     (),
        .o_period_min  (),
        .o_period_max  ()
    );

    logic req_valid = 1'b0, req_ready;
    bus_op_t req_op = BUS_M1;
    logic [15:0] req_addr = '0, max_waits = '0;
    logic [7:0] req_wdata = '0, ireg = 8'h3C;
    logic done, wait_timeout, clk_lost, busy;
    logic [7:0] rdata, rreg;
    logic [15:0] waits;
    bus_tstate_t tstate;
    logic [15:0] addr;
    logic [7:0] dout, din;
    logic data_oe, m1_n, mreq_n, iorq_n, rd_n, wr_n, rfsh_n, wait_n;

    z80_bus dut (
        .i_clk         (clk),
        .i_rst_n       (rst_n),
        .i_ce_rise     (ce_rise),
        .i_ce_fall     (ce_fall),
        .i_clk_lost    (tgt_lost),
        .i_req_valid   (req_valid),
        .o_req_ready   (req_ready),
        .i_req_op      (req_op),
        .i_req_addr    (req_addr),
        .i_req_wdata   (req_wdata),
        .i_max_waits   (max_waits),
        .i_ireg        (ireg),
        .o_done        (done),
        .o_rdata       (rdata),
        .o_waits       (waits),
        .o_wait_timeout(wait_timeout),
        .o_clk_lost    (clk_lost),
        .o_busy        (busy),
        .o_tstate      (tstate),
        .o_rreg        (rreg),
        .o_sample      (),
        .o_cyc_addr    (),
        .o_addr        (addr),
        .o_data        (dout),
        .o_data_oe     (data_oe),
        .o_m1_n        (m1_n),
        .o_mreq_n      (mreq_n),
        .o_iorq_n      (iorq_n),
        .o_rd_n        (rd_n),
        .o_wr_n        (wr_n),
        .o_rfsh_n      (rfsh_n),
        .i_data_s      (din_s),
        .i_wait_n_s    (wait_n_s)
    );

    // input history, as in pod_core
    logic [7:0] din_s;
    logic       wait_n_s;
    tgt_sample #(
        .pWIDTH(9)
    ) u_sample (
        .i_clk (clk),
        .i_pins({wait_n, din}),
        .o_tap ({wait_n_s, din_s})
    );

    // ────────────────────────────────────────────────
    // Target bus model
    // ────────────────────────────────────────────────
    int test_errors = 0;
    task automatic check(bit cond, string msg);
        if (!cond) begin
            $display("%0t: ERROR! %s", $time, msg);
            test_errors++;
        end
    endtask

    logic [7:0] mem[65536];
    logic [7:0] io[256];
    bit narrow_rd = 1'b0, narrow_wait = 1'b0;
    bit win = 1'b0;  // within [edge - 10 ns, edge + 1 ns]
    int wait_cfg = 0, wcnt = 0;
    logic tgt_oe, active;
    logic [7:0] tgt_dout;

    assign active = (!mreq_n && rfsh_n) || !iorq_n;  // a cycle the board decodes
    always_comb begin
        tgt_oe   = !rd_n && (!mreq_n || !iorq_n);
        tgt_dout = !mreq_n ? mem[addr] : io[addr[7:0]];
        if (narrow_rd && !win) tgt_dout = ~tgt_dout;
    end
    assign din    = data_oe ? dout : (tgt_oe ? tgt_dout : 8'hFF);
    assign wait_n = narrow_wait ? !(win && active) : !(active && wcnt > 0);

    always @(tgt_clk) begin
        automatic real next = tgt_clk ? hi_ns : lo_ns;
        fork
            begin
                #(next - 10.0);
                win = 1'b1;
                #11.0;
                win = 1'b0;
            end
        join_none
    end

    // wait-state generator: a counter clocked by the target clock, tco 15 ns
    always @(posedge active) wcnt = wait_cfg;
    always @(posedge tgt_clk) begin
        if (active && wcnt > 0) begin
            fork
                begin
                    #15.0;
                    if (wcnt > 0) wcnt--;
                end
            join_none
        end
    end

    // writes: the board stores while /WR is low
    always @(negedge clk) begin
        if (!wr_n && !mreq_n) mem[addr] = din;
        if (!wr_n && !iorq_n) io[addr[7:0]] = din;
        check(!(data_oe && tgt_oe), "bus contention");
    end

    // ────────────────────────────────────────────────
    // Golden model
    // ────────────────────────────────────────────────
    typedef struct {
        bus_op_t     op;
        logic [15:0] addr;
        logic [7:0]  wdata;
    } req_t;
    typedef struct {
        logic [7:0] rd;
        int         nw;
        bit         wto;
        logic [7:0] r_after;
    } res_t;

    bit gen = 1'b0;
    req_t gq[$];  // requests, in order, for the golden model
    res_t res_q[$];  // golden results, in order
    req_t done_q[$];  // requests, in order, for the result checks
    bus_tstate_t gst = TS_IDLE;
    bit ghalf_hi;
    req_t gcur;
    bit gwait;
    int gnw;
    bit gwto;
    logic [7:0] grd, gr = '0;
    int halves_checked = 0, cycles_checked = 0;

    function automatic bit is_io_op(bus_op_t o);
        return o == BUS_IO_RD || o == BUS_IO_WR;
    endfunction

    // expected {m1, mreq, iorq, rd, wr, rfsh, oe} (active high) for a half T-state
    function automatic logic [6:0] expected(bus_op_t o, bus_tstate_t t, bit h);
        bit t1h = t == TS_T1 && h, t1l = t == TS_T1 && !h;
        bit t2h = t == TS_T2 && h, t2l = t == TS_T2 && !h;
        bit tw = t == TS_TW;
        bit t3h = t == TS_T3 && h, t3l = t == TS_T3 && !h;
        bit t4h = t == TS_T4 && h, t4l = t == TS_T4 && !h;
        bit m1 = 0, mreq = 0, iorq = 0, rd = 0, wr = 0, rfsh = 0, oe = 0;
        case (o)
            BUS_M1: begin
                m1   = t1h | t1l | t2h | t2l | tw;
                mreq = t1l | t2h | t2l | tw | t3l | t4h;
                rd   = t1l | t2h | t2l | tw;
                rfsh = t3h | t3l | t4h | t4l;
            end
            BUS_MEM_RD: begin
                mreq = t1l | t2h | t2l | tw | t3h;
                rd   = mreq;
            end
            BUS_MEM_WR: begin
                mreq = t1l | t2h | t2l | tw | t3h;
                wr   = t2l | tw | t3h;
                oe   = t1l | t2h | t2l | tw | t3h | t3l;
            end
            BUS_IO_RD: begin
                iorq = t2h | t2l | tw | t3h;
                rd   = iorq;
            end
            default: begin  // BUS_IO_WR
                iorq = t2h | t2l | tw | t3h;
                wr   = iorq;
                oe   = t1l | t2h | t2l | tw | t3h | t3l;
            end
        endcase
        return {m1, mreq, iorq, rd, wr, rfsh, oe};
    endfunction

    function automatic logic [6:0] pins_now();
        return {!m1_n, !mreq_n, !iorq_n, !rd_n, !wr_n, !rfsh_n, data_oe};
    endfunction

    task automatic check_half();
        logic [6:0] e = expected(gcur.op, gst, ghalf_hi);
        logic [15:0] ea = (gcur.op == BUS_M1 && (gst == TS_T3 || gst == TS_T4)) ? {ireg, gr} :
            gcur.addr;
        halves_checked++;
        check(pins_now() == e, $sformatf("%s %s%s: pins m1/mreq/iorq/rd/wr/rfsh/oe %b, expected %b",
                                         gcur.op.name(), gst.name(), ghalf_hi ? "H" : "L",
                                         pins_now(), e));
        check(addr == ea, $sformatf("%s %s: address %h, expected %h", gcur.op.name(), gst.name(),
                                    addr, ea));
        if (e[0]) begin
            check(dout == gcur.wdata, $sformatf("%s: data out %h, expected %h", gcur.op.name(),
                                                dout, gcur.wdata));
        end
    endtask

    always @(tgt_clk) begin
        if (gen) begin
            automatic bit rise = tgt_clk;
            if (gst == TS_IDLE && !rise && tstate == TS_T1) begin
                // the DUT started a cycle at the previous rise
                check(gq.size() != 0, "cycle without a request");
                gcur     = gq.pop_front();
                gst      = TS_T1;
                ghalf_hi = 1'b1;
                gnw      = 0;
                gwto     = 1'b0;
                gwait    = 1'b0;
            end
            if (gst == TS_IDLE) begin
                check(pins_now() == 7'b0, $sformatf("idle: pins %b", pins_now()));
            end else begin
                check_half();
                if (rise) begin
                    automatic bus_tstate_t prev = gst;
                    automatic bit endc = 1'b0;
                    case (gst)
                        TS_T1: gst = TS_T2;
                        TS_T2, TS_TW: begin
                            if (gst == TS_T2 && is_io_op(gcur.op)) begin
                                gst = TS_TW;
                            end else if (gwait && (max_waits == 0 || gnw < int'(max_waits))) begin
                                gst = TS_TW;
                                gnw++;
                            end else begin
                                if (gwait) gwto = 1'b1;
                                gst = TS_T3;
                            end
                        end
                        TS_T3: begin
                            if (gcur.op == BUS_M1) gst = TS_T4;
                            else endc = 1'b1;
                        end
                        default: endc = 1'b1;
                    endcase
                    if (gcur.op == BUS_M1 && gst == TS_T3 && prev != TS_T3) grd = din;
                    if (endc) begin
                        if (gcur.op == BUS_M1) gr[6:0] = gr[6:0] + 1'b1;
                        res_q.push_back('{rd: grd, nw: gnw, wto: gwto, r_after: gr});
                        cycles_checked++;
                        gst = TS_IDLE;
                    end
                    ghalf_hi = 1'b1;
                end else begin
                    ghalf_hi = 1'b0;
                    if ((gst == TS_T2 && !is_io_op(gcur.op)) || gst == TS_TW) gwait = !wait_n;
                    if (gst == TS_T3 && (gcur.op == BUS_MEM_RD || gcur.op == BUS_IO_RD)) grd = din;
                end
            end
        end
    end

    // ────────────────────────────────────────────────
    // Result checks
    // ────────────────────────────────────────────────
    int n_done = 0, n_waits_total = 0;
    always @(negedge clk) begin
        if (rst_n && done) begin
            automatic req_t r;
            n_done++;
            n_waits_total += int'(waits);
            if (done_q.size() == 0) begin
                check(1'b0, "o_done without a request");
            end else begin
                r = done_q.pop_front();
                case (r.op)
                    BUS_MEM_WR:
                    check(mem[r.addr] == r.wdata, $sformatf(
                          "MEM WR %h: memory %h, expected %h", r.addr, mem[r.addr], r.wdata));
                    BUS_IO_WR:
                    check(io[r.addr[7:0]] == r.wdata, $sformatf(
                          "IO WR %h: port %h, expected %h", r.addr, io[r.addr[7:0]], r.wdata));
                    BUS_IO_RD:
                    check(rdata == io[r.addr[7:0]], $sformatf(
                          "IO RD %h: %h, expected %h", r.addr, rdata, io[r.addr[7:0]]));
                    default:  // M1, MEM RD
                    check(rdata == mem[r.addr], $sformatf(
                          "%s %h: %h, expected %h", r.op.name(), r.addr, rdata, mem[r.addr]));
                endcase
                if (gen) begin
                    if (res_q.size() == 0) begin
                        check(1'b0, "o_done before the golden model finished the cycle");
                    end else begin
                        automatic res_t e = res_q.pop_front();
                        if (r.op != BUS_MEM_WR && r.op != BUS_IO_WR) begin
                            check(rdata == e.rd, $sformatf("%s: read %h, golden %h", r.op.name(),
                                                           rdata, e.rd));
                        end
                        check(int'(waits) == e.nw, $sformatf(
                              "%s: %0d waits, golden %0d", r.op.name(), waits, e.nw));
                        check(wait_timeout == e.wto, "wait time-out flag differs from golden");
                        check(!clk_lost, "clock-lost flag on a clean clock");
                    end
                end
            end
        end
    end
    // R register (checked once the golden model has finished the M1 cycle)
    always @(negedge clk) begin
        if (gen && rst_n && tstate == TS_IDLE && gst == TS_IDLE && res_q.size() == 0 &&
            gq.size() == 0 && !busy) begin
            check(rreg == gr, $sformatf("R register %h, golden %h", rreg, gr));
        end
    end

    // ────────────────────────────────────────────────
    // Stimulus helpers
    // ────────────────────────────────────────────────
    task automatic issue(bus_op_t op, logic [15:0] a, logic [7:0] d);
        @(negedge clk);
        req_op    = op;
        req_addr  = a;
        req_wdata = d;
        req_valid = 1'b1;
        @(posedge clk iff req_ready);
        @(negedge clk);
        req_valid = 1'b0;
        if (gen) gq.push_back('{op: op, addr: a, wdata: d});
        done_q.push_back('{op: op, addr: a, wdata: d});
    endtask

    task automatic drain();
        int t = 0;
        while ((busy || done_q.size() != 0) && t < 5_000_000) begin
            #100;
            t += 100;
        end
        #2000;
        check(done_q.size() == 0, $sformatf("%0d requests never completed", done_q.size()));
    endtask

    task automatic random_ops(int n, int max_wait_cfg);
        for (int k = 0; k < n; k++) begin
            automatic bus_op_t op = bus_op_t'($urandom_range(0, 4));
            wait_cfg = $urandom_range(0, max_wait_cfg);
            issue(op, 16'($urandom), 8'($urandom));
        end
        drain();
    endtask

    // ────────────────────────────────────────────────
    // Stimulus
    // ────────────────────────────────────────────────
    initial begin
        int c0, w0;
        foreach (mem[i]) mem[i] = 8'($urandom);
        foreach (io[i]) io[i] = 8'($urandom);

        $display("Starting z80_bus testbench");
        repeat (10) @(posedge clk);
        rst_n = 1'b1;

        // ─────────────────────────────────────────────
        $display("Test 1: each cycle type at 4 MHz, no waits");
        set_clock(4.0, 0.5);
        tgt_run = 1'b1;
        #2000;
        gen = 1'b1;
        issue(BUS_M1, 16'h0000, 8'h00);
        issue(BUS_MEM_RD, 16'h1234, 8'h00);
        issue(BUS_MEM_WR, 16'h8001, 8'hA5);
        issue(BUS_MEM_RD, 16'h8001, 8'h00);
        issue(BUS_IO_RD, 16'h12FE, 8'h00);
        issue(BUS_IO_WR, 16'hAB7F, 8'h5A);
        issue(BUS_IO_RD, 16'hAB7F, 8'h00);
        issue(BUS_M1, 16'h0001, 8'h00);
        drain();

        // ─────────────────────────────────────────────
        $display("Test 2: random cycles with wait states, 4 MHz");
        w0 = n_waits_total;
        random_ops(300, 3);
        $display("    %0d wait states inserted", n_waits_total - w0);
        check(n_waits_total > w0, "no wait states were exercised");

        // ─────────────────────────────────────────────
        $display("Test 3: random cycles at 10 MHz, 40%% and 60%% duty");
        gen = 1'b0;
        tgt_run = 1'b0;
        #2000;
        set_clock(10.0, 0.4);
        tgt_run = 1'b1;
        #2000;
        gen = 1'b1;
        random_ops(300, 3);
        gen = 1'b0;
        tgt_run = 1'b0;
        #2000;
        set_clock(10.0, 0.6);
        tgt_run = 1'b1;
        #2000;
        gen = 1'b1;
        random_ops(300, 3);

        // ─────────────────────────────────────────────
        $display("Test 4: narrow read-data window (data valid edge-10..edge+1 ns only)");
        wait_cfg  = 0;
        narrow_rd = 1'b1;
        for (int k = 0; k < 100; k++) begin
            automatic bus_op_t op = (k % 3 == 0) ? BUS_M1 : (k % 3 == 1) ? BUS_MEM_RD : BUS_IO_RD;
            issue(op, 16'($urandom), 8'h00);
        end
        drain();
        narrow_rd = 1'b0;

        // ─────────────────────────────────────────────
        $display("Test 5: narrow /WAIT pulses (low edge-10..edge+1 ns only), wait limit 3");
        max_waits   = 16'd3;
        narrow_wait = 1'b1;
        w0          = n_waits_total;
        c0          = n_done;
        random_ops(100, 0);
        check(n_waits_total - w0 == 3 * (n_done - c0), $sformatf(
              "narrow /WAIT: %0d waits in %0d cycles, expected 3 each", n_waits_total - w0,
              n_done - c0));
        narrow_wait = 1'b0;
        max_waits   = '0;

        // ─────────────────────────────────────────────
        $display("Test 6: INTERNAL clock source, target clock stopped");
        gen = 1'b0;
        tgt_run = 1'b0;
        src_sel = CLK_SRC_INTERNAL;
        nco_step = 32'(longint'(2.0 * 4.0e6 / 125.0e6 * 4294967296.0));
        #2000;
        random_ops(200, 0);

        // ─────────────────────────────────────────────
        $display("Test 7: AUTO, clock lost during a waited cycle, wait limit 64");
        set_clock(4.0, 0.5);
        tgt_run = 1'b1;
        src_sel = CLK_SRC_AUTO;
        #20_000;
        check(!src_internal, "AUTO: not on the target clock");
        max_waits = 16'd64;
        wait_cfg  = 1_000_000;  // /WAIT held: the counter only runs on the target clock
        issue(BUS_MEM_RD, 16'h4242, 8'h00);
        #3000;
        tgt_run = 1'b0;
        @(posedge clk iff done);
        @(negedge clk);
        check(clk_lost && wait_timeout && waits == 16'd64, $sformatf(
              "clock lost: flags lost %b time-out %b, %0d waits", clk_lost, wait_timeout, waits));
        check(src_internal, "AUTO: did not fall back to the NCO");
        drain();

        // Final report
        $display("");
        $display("Tests completed at %0t: %0d cycles, %0d golden-checked, %0d half T-states checked",
                 $time, n_done, cycles_checked, halves_checked);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

endmodule

`default_nettype wire
