`timescale 1ns / 1ps
`default_nettype none

// Testbench for tgt_clock (pod/docs/clocking.md §10, items 1-5 and 7).
//
// A target clock model with programmable frequency, duty, jitter, stop level and glitch
// injection drives the DUT. Checkers run all the time:
//   - o_ce_rise / o_ce_fall never together, strictly alternating, >= pMIN_HALF_CYCLES apart;
//   - while lat_chk is set (clean target clock, target source): one enable per model edge, of the
//     same polarity, 16-24 ns after the edge (input register + synchronizer + enable register).
module tb_tgt_clock;
    import protocol_pkg::*;

    localparam int lpMIN = 5;
    localparam int lpCNT_W = 24;
    localparam real lpCLK_NS = 8.0;
    localparam int lpLOSS_CYCLES = 1250;  // 10 us

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 20_000_000;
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
    bit   tgt_run = 1'b0;  // generate cycles
    bit   park_high = 1'b0;  // when stopped: stop after the high phase instead of the low one
    real  hi_ns = 125.0, lo_ns = 125.0, jit_ns = 0.0;

    function automatic real jit();
        if (jit_ns == 0.0) return 0.0;
        return (real'($urandom_range(0, 2000)) / 1000.0 - 1.0) * jit_ns;
    endfunction

    initial begin
        #1.7;  // keep edges off the clk grid
        forever begin
            if (!tgt_run && !park_high) begin
                wait (tgt_run);  // parked low
            end
            tgt_clk = 1'b1;
            #(hi_ns + jit());
            if (!tgt_run && park_high) begin
                wait (tgt_run);  // parked high
            end
            tgt_clk = 1'b0;
            #(lo_ns + jit());
        end
    end

    // ────────────────────────────────────────────────
    // DUT
    // ────────────────────────────────────────────────
    clk_src_t                 src_sel = CLK_SRC_TARGET;
    logic     [         31:0] nco_step = '0;
    logic     [lpCNT_W-1:0] loss_timeout = lpCNT_W'(lpLOSS_CYCLES);
    logic                     bus_idle = 1'b1;
    logic                     clear_counts = 1'b0;
    logic ce_rise, ce_fall, src_internal, tgt_level, tgt_present, tgt_lost, glitch;
    logic [15:0] glitch_count;
    logic [ 7:0] loss_count;
    logic meas_valid, meas_update;
    logic [lpCNT_W-1:0] period_avg, high_avg, low_avg, period_min, period_max;

    tgt_clock #(
        .pMIN_HALF_CYCLES(lpMIN),
        .pRETURN_EDGES   (32),
        .pCNT_W          (lpCNT_W),
        .pWIN_L2         (4)
    ) dut (
        .i_clk         (clk),
        .i_rst_n       (rst_n),
        .i_tgt_clk     (tgt_clk),
        .i_src_sel     (src_sel),
        .i_nco_step    (nco_step),
        .i_loss_timeout(loss_timeout),
        .i_bus_idle    (bus_idle),
        .i_clear_counts(clear_counts),
        .o_ce_rise     (ce_rise),
        .o_ce_fall     (ce_fall),
        .o_src_internal(src_internal),
        .o_tgt_level   (tgt_level),
        .o_tgt_present (tgt_present),
        .o_tgt_lost    (tgt_lost),
        .o_glitch      (glitch),
        .o_glitch_count(glitch_count),
        .o_loss_count  (loss_count),
        .o_meas_valid  (meas_valid),
        .o_meas_update (meas_update),
        .o_period_avg  (period_avg),
        .o_high_avg    (high_avg),
        .o_low_avg     (low_avg),
        .o_period_min  (period_min),
        .o_period_max  (period_max)
    );

    // ────────────────────────────────────────────────
    // Checkers
    // ────────────────────────────────────────────────
    int test_errors = 0;
    int n_rise = 0, n_fall = 0;  // enables seen
    int since_ce = 1000;
    bit have_ce = 1'b0, last_was_rise = 1'b0;
    bit lat_chk = 1'b0;
    real edge_t[$];
    bit edge_pol[$];
    real lat_min = 1.0e9, lat_max = 0.0;

    task automatic check(bit cond, string msg);
        if (!cond) begin
            $display("%0t: ERROR! %s", $time, msg);
            test_errors++;
        end
    endtask

    always @(tgt_clk) begin
        if (lat_chk) begin
            edge_t.push_back($realtime);
            edge_pol.push_back(tgt_clk);
        end
    end

    // Enables are registered on posedge; look at them half a clock later.
    always @(negedge clk) begin
        since_ce++;
        if (rst_n && (ce_rise || ce_fall)) begin
            check(!(ce_rise && ce_fall), "ce_rise and ce_fall together");
            if (have_ce) begin
                check(ce_rise != last_was_rise, "enables do not alternate");
                check(since_ce >= lpMIN, $sformatf("enables only %0d clocks apart", since_ce));
            end
            have_ce = 1'b1;
            last_was_rise = ce_rise;
            since_ce = 0;
            if (ce_rise) n_rise++;
            else n_fall++;
            if (lat_chk) begin
                if (edge_t.size() == 0) begin
                    check(1'b0, "enable without a target edge");
                end else begin
                    automatic real t = edge_t.pop_front();
                    automatic bit p = edge_pol.pop_front();
                    automatic real lat = ($realtime - lpCLK_NS / 2) - t;
                    check(p == ce_rise, "enable polarity differs from the target edge");
                    check(lat >= 16.0 && lat <= 24.0, $sformatf("edge->enable latency %0.2f ns", lat));
                    if (lat < lat_min) lat_min = lat;
                    if (lat > lat_max) lat_max = lat;
                end
            end
        end
    end

    // ────────────────────────────────────────────────
    // Helpers
    // ────────────────────────────────────────────────
    task automatic wait_ns(real ns);
        #(ns);
    endtask

    task automatic set_clock(real freq_mhz, real duty, real jitter);
        hi_ns  = 1000.0 / freq_mhz * duty;
        lo_ns  = 1000.0 / freq_mhz * (1.0 - duty);
        jit_ns = jitter;
    endtask

    // stop the model clock and wait for the DUT to report the loss
    task automatic stop_and_lose(bit high);
        park_high = high;
        tgt_run   = 1'b0;
        wait_ns((hi_ns + lo_ns) * 2 + lpLOSS_CYCLES * lpCLK_NS + 200);
    endtask

    function automatic bit near(int got, real exp, real tol);
        return (real'(got) >= exp - tol) && (real'(got) <= exp + tol);
    endfunction

    // nco step for a given T-state frequency (two ticks per T-state)
    function automatic logic [31:0] step_for(real freq_mhz);
        return 32'(longint'(2.0 * freq_mhz * 1.0e6 / 125.0e6 * 4294967296.0 + 0.5));
    endfunction

    // Clean run in TARGET mode at one frequency/duty; checks latency, counts, monitor
    task automatic sweep_point(real freq_mhz, real duty, real jitter, int ncycles);
        int r0, f0, mupd;
        real per_c, hi_c, lo_c, tol;
        set_clock(freq_mhz, duty, jitter);
        per_c = 1000.0 / freq_mhz / lpCLK_NS;
        hi_c  = per_c * duty;
        lo_c  = per_c * (1.0 - duty);
        tol   = 1.0 + jitter / lpCLK_NS;
        edge_t.delete();
        edge_pol.delete();
        lat_chk = 1'b1;
        r0      = n_rise;
        f0      = n_fall;
        tgt_run = 1'b1;
        wait_ns((hi_ns + lo_ns) * ncycles);
        park_high = 1'b0;
        tgt_run   = 1'b0;
        wait_ns(hi_ns + lo_ns + 100);
        lat_chk = 1'b0;
        check(edge_t.size() == 0, $sformatf("%0d target edges without an enable", edge_t.size()));
        check(n_rise - r0 == n_fall - f0, "rise/fall enable counts differ");
        check(!src_internal, "source left TARGET");
        check(glitch_count == 0, $sformatf("%0d glitches on a clean clock", glitch_count));
        check(meas_valid, "no monitor measurement");
        check(near(int'(period_avg), per_c, tol), $sformatf(
              "period avg %0d, expected %0.2f", period_avg, per_c));
        check(near(int'(high_avg), hi_c, tol), $sformatf(
              "high avg %0d, expected %0.2f", high_avg, hi_c));
        check(near(int'(low_avg), lo_c, tol), $sformatf(
              "low avg %0d, expected %0.2f", low_avg, lo_c));
        check(near(int'(period_min), per_c, tol + 1.0 + jitter / lpCLK_NS), $sformatf(
              "period min %0d, expected %0.2f", period_min, per_c));
        check(near(int'(period_max), per_c, tol + 1.0 + jitter / lpCLK_NS), $sformatf(
              "period max %0d, expected %0.2f", period_max, per_c));
        $display("    %5.2f MHz %2.0f%% jit %0.1f ns: %0d T, period avg %0d min %0d max %0d, high %0d low %0d",
                 freq_mhz, duty * 100, jitter, n_rise - r0, period_avg, period_min, period_max,
                 high_avg, low_avg);
        // let the DUT report the loss so the next point starts a fresh measurement
        wait_ns(lpLOSS_CYCLES * lpCLK_NS + 200);
        check(!tgt_present && !meas_valid, "loss not reported after the clock stopped");
    endtask

    // count enables over a time
    task automatic count_ce(real ns, output int rises, output int falls);
        int r0 = n_rise, f0 = n_fall;
        wait_ns(ns);
        rises = n_rise - r0;
        falls = n_fall - f0;
    endtask

    // ────────────────────────────────────────────────
    // Stimulus
    // ────────────────────────────────────────────────
    initial begin
        int r, f, g0, l0;
        real freqs[6] = '{1.0, 2.5, 4.0, 6.0, 8.0, 10.0};
        real duties[3] = '{0.4, 0.5, 0.6};

        $display("Starting tgt_clock testbench");
        repeat (10) @(posedge clk);
        rst_n = 1'b1;
        repeat (10) @(posedge clk);

        // ─────────────────────────────────────────────
        $display("Test 1: TARGET source, frequency/duty sweep");
        foreach (freqs[i]) begin
            foreach (duties[j]) begin
                sweep_point(freqs[i], duties[j], 0.0, 40);
            end
        end
        $display("    edge->enable latency %0.2f..%0.2f ns", lat_min, lat_max);
        check(loss_count == 8'(18), $sformatf(
              "loss count %0d", loss_count));

        // ─────────────────────────────────────────────
        $display("Test 2: +/-5 ns edge jitter");
        sweep_point(4.0, 0.5, 5.0, 100);
        sweep_point(10.0, 0.5, 5.0, 200);

        // ─────────────────────────────────────────────
        $display("Test 3: glitches");
        // clock parked low: a 20 ns runt pulse is flagged and stretched, never breaks alternation
        g0 = int'(glitch_count);
        r  = n_rise;
        f  = n_fall;
        @(negedge clk);
        tgt_clk = 1'b1;
        wait_ns(20);
        tgt_clk = 1'b0;
        wait_ns(200);
        check(int'(glitch_count) == g0 + 1, $sformatf("runt pulse: %0d glitches", int'(glitch_count) - g0));
        check(n_rise == r + 1 && n_fall == f + 1, "runt pulse: expected one rise and one fall");
        // ringing on a rising edge: high, 12 ns low, high. One glitch, one rise, no extra fall.
        g0 = int'(glitch_count);
        r  = n_rise;
        f  = n_fall;
        tgt_clk = 1'b1;
        wait_ns(10);
        tgt_clk = 1'b0;
        wait_ns(12);
        tgt_clk = 1'b1;
        wait_ns(200);
        check(int'(glitch_count) == g0 + 1, $sformatf("ringing: %0d glitches", int'(glitch_count) - g0));
        check(n_rise == r + 1 && n_fall == f, "ringing: expected exactly one rise");
        tgt_clk = 1'b0;
        wait_ns(200);
        clear_counts = 1'b1;
        @(negedge clk);
        clear_counts = 1'b0;
        @(negedge clk);
        check(glitch_count == 0 && loss_count == 0, "counters not cleared");

        // ─────────────────────────────────────────────
        $display("Test 4: TARGET source, stop high / stop low");
        set_clock(4.0, 0.5, 0.0);
        tgt_run = 1'b1;
        wait_ns(5000);
        stop_and_lose(1'b1);
        check(tgt_level && !tgt_present && loss_count == 1, "stop high: loss not reported");
        count_ce(5000, r, f);
        check(r == 0 && f == 0 && !src_internal, "stop high: enables while stopped");
        tgt_run = 1'b1;
        wait_ns(5000);
        check(tgt_present, "stop high: clock not back");
        stop_and_lose(1'b0);
        check(!tgt_level && !tgt_present && loss_count == 2, "stop low: loss not reported");
        count_ce(5000, r, f);
        check(r == 0 && f == 0, "stop low: enables while stopped");

        // ─────────────────────────────────────────────
        $display("Test 5: INTERNAL source, NCO rate and step clamp");
        src_sel  = CLK_SRC_INTERNAL;
        nco_step = step_for(2.5);
        wait_ns(1000);
        check(src_internal, "INTERNAL: source not internal");
        count_ce(40_000, r, f);
        check(r >= 99 && r <= 101, $sformatf("2.5 MHz NCO gave %0d T-states in 40 us", r));
        nco_step = '1;  // far above the limit: clamped to >= lpMIN clocks per tick
        count_ce(4000, r, f);
        $display("    clamped NCO: %0d T-states in 4 us", r);
        check(r >= 40 && r <= 50, "clamped NCO rate");
        // target clock running meanwhile is ignored
        nco_step = step_for(1.0);
        set_clock(4.0, 0.5, 0.0);
        tgt_run = 1'b1;
        count_ce(20_000, r, f);
        check(r >= 19 && r <= 21 && src_internal, $sformatf(
              "INTERNAL with target running: %0d T-states in 20 us", r));

        // ─────────────────────────────────────────────
        $display("Test 6: TARGET forced while on the NCO");
        tgt_run = 1'b0;
        wait_ns(2000);
        src_sel = CLK_SRC_TARGET;
        count_ce(5000, r, f);
        check(r == 0 && f == 0, "TARGET with no target clock: enables");
        tgt_run = 1'b1;
        wait_ns(2000);
        check(!src_internal, "TARGET: did not switch to the target clock");
        count_ce(10_000, r, f);
        check(r >= 39 && r <= 41, $sformatf("TARGET: %0d T-states in 10 us at 4 MHz", r));

        // ─────────────────────────────────────────────
        $display("Test 7: AUTO fallback and return");
        src_sel = CLK_SRC_AUTO;
        wait_ns(2000);
        check(!src_internal, "AUTO: left a running target clock");
        l0 = int'(loss_count);
        tgt_run = 1'b0;
        park_high = 1'b0;
        wait_ns(lpLOSS_CYCLES * lpCLK_NS + 1000);
        check(src_internal && int'(loss_count) == l0 + 1, "AUTO: no fallback on clock loss");
        count_ce(20_000, r, f);
        check(r >= 19 && r <= 21, $sformatf("AUTO fallback: %0d T-states in 20 us at 1 MHz", r));
        // target back but bus busy: stay on the NCO
        bus_idle = 1'b0;
        set_clock(6.0, 0.5, 0.0);
        tgt_run = 1'b1;
        wait_ns(20_000);
        check(src_internal, "AUTO: returned while the bus was busy");
        bus_idle = 1'b1;
        wait_ns(2000);
        check(!src_internal, "AUTO: did not return to the target clock");
        count_ce(10_000, r, f);
        check(r >= 59 && r <= 61, $sformatf("AUTO returned: %0d T-states in 10 us at 6 MHz", r));
        // a second loss and return
        tgt_run = 1'b0;
        wait_ns(lpLOSS_CYCLES * lpCLK_NS + 1000);
        check(src_internal, "AUTO: no second fallback");
        tgt_run = 1'b1;
        wait_ns(3000);
        check(!src_internal, "AUTO: no second return");

        // ─────────────────────────────────────────────
        $display("Test 8: random source switching, fast NCO (alternation/spacing checkers)");
        // NCO near the clamp, target at 7 MHz with jitter: switches land at every phase
        nco_step = step_for(11.0);
        set_clock(7.0, 0.5, 3.0);
        tgt_run = 1'b1;
        g0 = 0;
        for (int k = 0; k < 400; k++) begin
            @(negedge clk);
            src_sel = (src_sel == CLK_SRC_INTERNAL) ? CLK_SRC_TARGET : CLK_SRC_INTERNAL;
            repeat ($urandom_range(3, 60)) @(negedge clk);
            if (src_internal != (src_sel == CLK_SRC_INTERNAL)) g0++;
        end
        $display("    %0d of 400 switches still pending after the random wait", g0);
        src_sel = CLK_SRC_TARGET;
        wait_ns(1000);
        check(!src_internal, "stress: did not settle on the target clock");

        // Final report
        tgt_run = 1'b0;
        wait_ns(1000);
        $display("");
        $display("Tests completed at %0t: %0d rise / %0d fall enables", $time, n_rise, n_fall);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

endmodule

`default_nettype wire
