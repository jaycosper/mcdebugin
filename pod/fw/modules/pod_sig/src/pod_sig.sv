`timescale 1ns / 1ps
`default_nettype none

// Signature analysis (requirements §8.1, protocol/pod-commands.md SIG_CONFIG / GET_SIGNATURE).
//
// The probe level from the handheld (i_probe, asynchronous) is sampled once per qualified bus
// cycle, i.e. every cycle of the running background test or loop (pod_core: i_qual). z80_bus
// marks each cycle's sample point (i_strobe: the T3 rising edge of an M1 cycle, the T3 falling
// edge of any other, where the Z80 latches read data); the sample is taken pDELAY + 3 clocks
// later (2-flop synchronizer + this module's register), pDELAY = 0..15 from SIG_CONFIG for the
// probe cable delay. The samples shift into the HP 5004A LFSR, x^16 + x^12 + x^9 + x^7 + 1:
//
//     fb = sample ^ q[6] ^ q[8] ^ q[11] ^ q[15];   q <= {q[14:0], fb};   q starts at 0
//
// Window (start / stop gate), one signature per window:
//   - default: one pass of the test or loop. The window opens with the first cycle of the test
//     (or, when configured while a test runs, at the next pass boundary) and is closed and
//     reopened at every pass boundary (i_pass_end). A pass cut short by STOP_TEST is discarded.
//   - address-qualified: opens at a qualified cycle whose address is `start` (that sample is the
//     first), closes after the qualified cycle whose address is `stop` (that sample is the last);
//     start == stop gives one-sample windows. Pass boundaries are ignored.
//
// After each window: last signature and its sample count, window count, first signature;
// `stable` when the last two windows matched, `changed` (sticky) when any window differed from
// the first. SIG_CONFIG clears all of it.
//
// A pass boundary arrives a few clocks after the last cycle's o_done; a sample still pending
// then belongs to the old window, so the boundary waits for it (close_pend). The next cycle's
// sample point is at least five half T-states later, more than the longest delay.
module pod_sig (
    input wire i_clk,
    input wire i_rst_n,

    // SIG_CONFIG payload words, applied on i_set
    input wire        i_set,
    input wire [31:0] i_w0,
    input wire [31:0] i_w1,
    input wire [31:0] i_w2,

    input wire        i_probe,       // asynchronous probe level
    input wire        i_strobe,      // sample point of the current bus cycle (pulse)
    input wire        i_qual,        // the current bus cycle belongs to the stimulus
    input wire [15:0] i_addr,        // the current bus cycle's address
    input wire        i_test_start,  // a background test / loop starts (pulse)
    input wire        i_pass_end,    // a pass of it has completed (pulse)
    input wire        i_test_busy,

    // GET_SIGNATURE response words
    output logic [31:0] o_w0,
    output logic [31:0] o_w1,
    output logic [31:0] o_w2,
    output logic [31:0] o_w3
);

    function automatic logic [15:0] lfsr_shift(logic [15:0] q, logic b);
        return {q[14:0], b ^ q[6] ^ q[8] ^ q[11] ^ q[15]};
    endfunction

    // configuration
    logic        en;
    logic        aq;  // address-qualified window
    logic [15:0] a_start;
    logic [15:0] a_stop;
    logic [ 3:0] delay;

    // probe synchronizer
    logic [ 1:0] probe_s;

    // ────────────────────────────────────────────────
    // Sample point delay
    // ────────────────────────────────────────────────
    logic        pend;  // a sample is pending
    logic [ 3:0] cnt;
    logic        s_start;  // the pending sample's address is `start`
    logic        s_stop;  // ... is `stop`
    logic        take;  // take the sample now (pend with cnt == 0; a register for timing)
    logic        bit_s;

    assign bit_s = probe_s[1];

    // ────────────────────────────────────────────────
    // Window
    // ────────────────────────────────────────────────
    logic open;
    logic close_pend;
    logic [15:0] lfsr;
    logic [31:0] n;
    logic [15:0] lfsr_t;  // after this clock's sample
    logic [31:0] n_t;
    logic n_lo_max;  // n[15:0] == 16'hFFFF, kept as a register: the carry into n[31:16] (timing)
    logic shift_in;  // the sample goes into the window
    logic aq_open;  // address-qualified: this sample opens a window
    logic aq_close;  // address-qualified: this sample closes the window
    logic bnd;  // pass-boundary close / reopen now
    logic busy_q;

    // window close, recorded one clock later (timing)
    logic cl_v;
    logic [15:0] cl_lfsr;
    logic [31:0] cl_n;

    // results
    logic valid;
    logic stable;
    logic changed;
    logic overrun;
    logic [15:0] sig_last;
    logic [15:0] sig_first;
    logic [31:0] n_last;
    logic [31:0] windows;

    always_comb begin
        aq_open  = en && aq && take && !open && s_start;
        aq_close = en && aq && take && (open || aq_open) && s_stop;
        shift_in = en && take && (open || aq_open);
        lfsr_t   = shift_in ? lfsr_shift(aq_open ? 16'd0 : lfsr, bit_s) : lfsr;
        n_t      = n;
        if (shift_in) begin
            n_t[15:0]  = aq_open ? 16'd1 : n[15:0] + 1'b1;
            n_t[31:16] = aq_open ? 16'd0 : n[31:16] + 16'(n_lo_max);
        end
        bnd = en && !aq && (close_pend || i_pass_end) && (!pend || take);
    end

    assign o_w0 = {10'd0, open, en, overrun, changed, stable, valid, sig_last};
    assign o_w1 = n_last;
    assign o_w2 = windows;
    assign o_w3 = {16'd0, sig_first};

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            probe_s <= '0;
        end else begin
            probe_s <= {probe_s[0], i_probe};
        end
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            en         <= 1'b0;
            aq         <= 1'b0;
            a_start    <= '0;
            a_stop     <= '0;
            delay      <= '0;
            pend       <= 1'b0;
            cnt        <= '0;
            take       <= 1'b0;
            s_start    <= 1'b0;
            s_stop     <= 1'b0;
            cl_v       <= 1'b0;
            cl_lfsr    <= '0;
            cl_n       <= '0;
            open       <= 1'b0;
            close_pend <= 1'b0;
            lfsr       <= '0;
            n          <= '0;
            n_lo_max   <= 1'b0;
            busy_q     <= 1'b0;
            valid      <= 1'b0;
            stable     <= 1'b0;
            changed    <= 1'b0;
            overrun    <= 1'b0;
            sig_last   <= '0;
            sig_first  <= '0;
            n_last     <= '0;
            windows    <= '0;
        end else begin
            busy_q <= i_test_busy;

            // sample point delay
            if (pend) begin
                cnt <= cnt - 1'b1;
            end
            take <= pend && !take && (cnt == 4'd1);
            if (take) begin
                pend <= 1'b0;
            end
            if (en && i_strobe && i_qual) begin
                if (pend && !take) begin
                    overrun <= 1'b1;  // previous sample still pending: this one is lost
                end else begin
                    pend    <= 1'b1;
                    cnt     <= delay;
                    take    <= delay == '0;
                    s_start <= i_addr == a_start;
                    s_stop  <= i_addr == a_stop;
                end
            end

            // window
            lfsr <= lfsr_t;
            n    <= n_t;
            if (shift_in) begin
                n_lo_max <= !aq_open && (n[15:0] == 16'hFFFE);
            end
            if (aq_open) begin
                open <= 1'b1;
            end
            if (i_pass_end && pend && !take) begin
                close_pend <= 1'b1;
            end else if (bnd) begin
                close_pend <= 1'b0;
            end

            cl_v    <= (bnd && open) || aq_close;
            cl_lfsr <= lfsr_t;
            cl_n    <= n_t;
            if (cl_v) begin
                valid    <= 1'b1;
                sig_last <= cl_lfsr;
                n_last   <= cl_n;
                stable   <= valid && (cl_lfsr == sig_last);
                if (windows == '0) begin
                    sig_first <= cl_lfsr;
                end else if (cl_lfsr != sig_first) begin
                    changed <= 1'b1;
                end
                if (windows != '1) begin
                    windows <= windows + 1'b1;
                end
            end
            if (aq_close) begin
                open <= 1'b0;
            end
            if (bnd || (en && !aq && i_test_start)) begin
                // test start or pass boundary: a new window (none after the last pass)
                open     <= i_test_start || i_test_busy;
                lfsr     <= '0;
                n        <= '0;
                n_lo_max <= 1'b0;
            end else if (en && !aq && busy_q && !i_test_busy && !close_pend) begin
                open <= 1'b0;  // test ended (or stopped) mid-pass: discard
            end

            if (i_set) begin
                en         <= i_w0[0];
                aq         <= i_w0[1];
                a_start    <= i_w1[15:0];
                a_stop     <= i_w1[31:16];
                delay      <= i_w2[3:0];
                pend       <= 1'b0;
                take       <= 1'b0;
                cl_v       <= 1'b0;
                open       <= 1'b0;
                close_pend <= 1'b0;
                lfsr       <= '0;
                n          <= '0;
                n_lo_max   <= 1'b0;
                valid      <= 1'b0;
                stable     <= 1'b0;
                changed    <= 1'b0;
                overrun    <= 1'b0;
                sig_last   <= '0;
                sig_first  <= '0;
                n_last     <= '0;
                windows    <= '0;
            end
        end
    end

endmodule

`default_nettype wire
