`timescale 1ns / 1ps
`default_nettype none

// Target-clock front end (docs/clocking.md §2-§6).
//
// The target board's CLK is sampled as data on i_clk (sys_clk) and never used as a clock. Each
// accepted CLK edge, or each tick of an internal NCO, becomes a one-cycle clock enable:
// o_ce_rise / o_ce_fall, each one half T-state. The Z80 core and the bus engine advance only on
// these pulses.
//
// Guarantees on the outputs, whatever the input does (the multicycle constraint relies on them):
//   - o_ce_rise and o_ce_fall strictly alternate and never fire together;
//   - consecutive enables are at least pMIN_HALF_CYCLES clocks apart.
//
// Edge detection: IOE input register + one synchronizer flop, then the first change of the
// synchronized level is an edge, with no voting. For pMIN_HALF_CYCLES clocks after an edge,
// further changes are ignored; one in that window is a glitch (o_glitch, o_glitch_count). A pulse
// shorter than the lockout is therefore stretched to pMIN_HALF_CYCLES rather than dropped, so the
// rise/fall alternation is never broken; the glitch report is what tells the handheld.
//
// Source (i_src_sel, clk_src_t): TARGET follows the target clock only; INTERNAL uses the NCO
// only; AUTO uses the target clock, falls back to the NCO when no target edge arrives within
// i_loss_timeout clocks, and returns when pRETURN_EDGES clean target edges have been seen and
// i_bus_idle is set. Switching to the NCO restarts its phase, so its first tick is at least
// pMIN_HALF_CYCLES away. Switching to the target happens on a target edge of the polarity due
// next, so alternation and spacing hold across every switch.
//
// Monitor: period, high and low time of the target clock in i_clk cycles, averaged over windows
// of 2**pWIN_L2 periods, plus min/max period per window. A loss of the target clock invalidates
// the measurement and restarts it.
module tgt_clock
    import protocol_pkg::*;
#(
    parameter int pMIN_HALF_CYCLES = 5,   // minimum accepted CLK high/low time, i_clk cycles
    parameter int pRETURN_EDGES    = 32,  // AUTO: clean target edges before switching back
    parameter int pCNT_W           = 24,  // width of time counters (i_clk cycles, saturating)
    parameter int pWIN_L2          = 4    // log2 of the monitor averaging window, in periods
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire i_tgt_clk,  // target CLK pin (via level translator); asynchronous

    // control
    input var clk_src_t              i_src_sel,
    input     wire      [      31:0] i_nco_step,      // NCO: f_half_tstate = f_clk*step/2**32
    input     wire      [pCNT_W-1:0] i_loss_timeout,  // i_clk cycles without an edge; 0 = never
    input     wire                   i_bus_idle,      // AUTO may return to the target clock
    input     wire                   i_clear_counts,  // clear glitch and loss counters

    // clock enables
    output logic o_ce_rise,
    output logic o_ce_fall,
    output logic o_src_internal, // enables currently come from the NCO

    // status
    output logic        o_tgt_level,     // synchronized target CLK level
    output logic        o_tgt_present,   // a target edge within i_loss_timeout
    output logic        o_tgt_lost,      // pulse: target clock lost (time-out)
    output logic        o_glitch,        // pulse: CLK changed inside the lockout
    output logic [15:0] o_glitch_count,  // saturating
    output logic [ 7:0] o_loss_count,    // saturating

    // monitor (target clock, i_clk cycles)
    output logic              o_meas_valid,   // a full window measured since the last loss
    output logic              o_meas_update,  // pulse: outputs below updated
    output logic [pCNT_W-1:0] o_period_avg,
    output logic [pCNT_W-1:0] o_high_avg,
    output logic [pCNT_W-1:0] o_low_avg,
    output logic [pCNT_W-1:0] o_period_min,
    output logic [pCNT_W-1:0] o_period_max
);

    localparam int lpLOCK_W = $clog2(pMIN_HALF_CYCLES + 1);
    localparam int lpRET_W = $clog2(pRETURN_EDGES + 1);
    localparam int lpSUM_W = pCNT_W + pWIN_L2;
    // largest NCO step that still gives >= pMIN_HALF_CYCLES clocks between ticks
    localparam longint lpMAX_STEP = (64'd1 << 32) / longint'(pMIN_HALF_CYCLES);
    localparam logic [pCNT_W-1:0] lpCNT_MAX = '1;

    // ────────────────────────────────────────────────
    // Input register and synchronizer
    // ────────────────────────────────────────────────
    logic tclk_ioe;  // first flop: meant for the I/O cell input register
    logic tclk_s;  // synchronized level
    logic tclk_s_d;  // previous synchronized level

    // no reset on tclk_ioe: an I/O-cell input register takes the pin directly
    always_ff @(posedge i_clk) begin
        tclk_ioe <= i_tgt_clk;
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            tclk_s   <= 1'b0;
            tclk_s_d <= 1'b0;
        end else begin
            tclk_s   <= tclk_ioe;
            tclk_s_d <= tclk_s;
        end
    end
    assign o_tgt_level = tclk_s;

    // ────────────────────────────────────────────────
    // Edge detection with lockout and glitch flag
    // ────────────────────────────────────────────────
    logic                level;  // level after the last accepted edge
    logic [lpLOCK_W-1:0] lock_cnt;
    logic                glitch_seen;  // already reported in this lockout
    logic                tgt_edge;
    logic                tgt_rise;

    assign tgt_edge = (lock_cnt == '0) && (tclk_s != level);
    assign tgt_rise = tclk_s;  // polarity, valid with tgt_edge

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            level       <= 1'b0;
            lock_cnt    <= '0;
            glitch_seen <= 1'b0;
            o_glitch    <= 1'b0;
        end else begin
            o_glitch <= 1'b0;
            if (tgt_edge) begin
                level       <= tclk_s;
                lock_cnt    <= lpLOCK_W'(pMIN_HALF_CYCLES - 1);
                glitch_seen <= 1'b0;
            end else if (lock_cnt != '0) begin
                lock_cnt <= lock_cnt - 1'b1;
                if ((tclk_s != tclk_s_d) && !glitch_seen) begin
                    glitch_seen <= 1'b1;
                    o_glitch    <= 1'b1;
                end
            end
        end
    end

    // ────────────────────────────────────────────────
    // Presence / loss and stability
    // ────────────────────────────────────────────────
    logic [ pCNT_W-1:0] since_edge;
    logic [lpRET_W-1:0] good_edges;  // clean target edges since the last glitch or loss
    logic               tgt_stable;

    assign tgt_stable = (good_edges == lpRET_W'(pRETURN_EDGES)) && o_tgt_present;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            since_edge     <= '0;
            o_tgt_present  <= 1'b0;
            o_tgt_lost     <= 1'b0;
            good_edges     <= '0;
            o_glitch_count <= '0;
            o_loss_count   <= '0;
        end else begin
            o_tgt_lost <= 1'b0;
            if (tgt_edge) begin
                since_edge    <= pCNT_W'(1);
                o_tgt_present <= 1'b1;
            end else begin
                if (since_edge != lpCNT_MAX) begin
                    since_edge <= since_edge + 1'b1;
                end
                if (o_tgt_present && (i_loss_timeout != '0) && (since_edge >= i_loss_timeout)) begin
                    o_tgt_present <= 1'b0;
                    o_tgt_lost    <= 1'b1;
                end
            end

            if (o_glitch || o_tgt_lost) begin
                good_edges <= '0;
            end else if (tgt_edge && (good_edges != lpRET_W'(pRETURN_EDGES))) begin
                good_edges <= good_edges + 1'b1;
            end

            if (i_clear_counts) begin
                o_glitch_count <= '0;
                o_loss_count   <= '0;
            end else begin
                if (o_glitch && (o_glitch_count != '1)) begin
                    o_glitch_count <= o_glitch_count + 1'b1;
                end
                if (o_tgt_lost && (o_loss_count != '1)) begin
                    o_loss_count <= o_loss_count + 1'b1;
                end
            end
        end
    end

    // ────────────────────────────────────────────────
    // Internal NCO
    // ────────────────────────────────────────────────
    logic [31:0] nco_step;  // clamped step, registered
    logic [31:0] nco_phase;
    logic        nco_carry;
    logic [31:0] nco_sum;
    logic        nco_tick;
    logic        nco_restart;

    assign {nco_carry, nco_sum} = {1'b0, nco_phase} + {1'b0, nco_step};

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            nco_step  <= '0;
            nco_phase <= '0;
            nco_tick  <= 1'b0;
        end else begin
            nco_step <= ({32'd0, i_nco_step} > lpMAX_STEP) ? 32'(lpMAX_STEP) : i_nco_step;
            if (nco_restart) begin
                nco_phase <= '0;
                nco_tick  <= 1'b0;
            end else begin
                nco_phase <= nco_sum;
                nco_tick  <= nco_carry;
            end
        end
    end

    // ────────────────────────────────────────────────
    // Source selection and clock-enable outputs
    // ────────────────────────────────────────────────
    logic                last_rise;  // polarity of the last enable sent
    logic [lpLOCK_W-1:0] since_ce;  // clocks since the last enable, saturating
    logic                want_internal;
    logic                to_target;
    logic                emit;
    logic                emit_rise;

    always_comb begin
        case (i_src_sel)
            CLK_SRC_TARGET: want_internal = 1'b0;
            CLK_SRC_INTERNAL: want_internal = 1'b1;
            // AUTO: leave the target when it is lost; return when it is stable and the bus idle
            default: want_internal = o_src_internal ? !(tgt_stable && i_bus_idle) : !o_tgt_present;
        endcase
    end

    // back to the target on an edge of the polarity due next, far enough from the last enable
    assign to_target = o_src_internal && !want_internal && tgt_edge && (tgt_rise != last_rise) &&
        (since_ce == lpLOCK_W'(pMIN_HALF_CYCLES));
    // leaving the target: restart the NCO so its first tick is a full step count away
    assign nco_restart = !o_src_internal && want_internal;

    always_comb begin
        if (!o_src_internal) begin
            emit      = tgt_edge;
            emit_rise = tgt_rise;
        end else if (to_target) begin
            emit      = 1'b1;
            emit_rise = tgt_rise;
        end else begin
            emit      = nco_tick && want_internal;
            emit_rise = !last_rise;
        end
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            o_src_internal <= (i_src_sel != CLK_SRC_TARGET);
            last_rise      <= 1'b0;
            since_ce       <= lpLOCK_W'(pMIN_HALF_CYCLES);
            o_ce_rise      <= 1'b0;
            o_ce_fall      <= 1'b0;
        end else begin
            o_ce_rise <= emit && emit_rise;
            o_ce_fall <= emit && !emit_rise;
            if (emit) begin
                last_rise <= emit_rise;
                since_ce  <= lpLOCK_W'(1);
            end else if (since_ce != lpLOCK_W'(pMIN_HALF_CYCLES)) begin
                since_ce <= since_ce + 1'b1;
            end
            if (nco_restart) begin
                o_src_internal <= 1'b1;
            end else if (to_target) begin
                o_src_internal <= 1'b0;
            end
        end
    end

    // ────────────────────────────────────────────────
    // Clock monitor
    // ────────────────────────────────────────────────
    logic [ pCNT_W-1:0] since_rise;
    logic [ pCNT_W-1:0] since_fall;
    logic [ pCNT_W-1:0] last_high;
    logic               seen_rise;  // a rise since the last loss
    logic               high_valid;  // last_high measured since the last loss
    logic [pWIN_L2-1:0] win_cnt;
    logic [lpSUM_W-1:0] sum_period;
    logic [lpSUM_W-1:0] sum_high;
    logic [lpSUM_W-1:0] sum_low;
    logic [ pCNT_W-1:0] win_min;
    logic [ pCNT_W-1:0] win_max;
    logic               sample;  // one complete period ends at this rise
    logic [lpSUM_W-1:0] nxt_period;
    logic [lpSUM_W-1:0] nxt_high;
    logic [lpSUM_W-1:0] nxt_low;
    logic [ pCNT_W-1:0] nxt_min;
    logic [ pCNT_W-1:0] nxt_max;

    assign sample = tgt_edge && tgt_rise && high_valid;

    always_comb begin
        if (win_cnt == '0) begin
            nxt_period = lpSUM_W'(since_rise);
            nxt_high   = lpSUM_W'(last_high);
            nxt_low    = lpSUM_W'(since_fall);
            nxt_min    = since_rise;
            nxt_max    = since_rise;
        end else begin
            nxt_period = sum_period + lpSUM_W'(since_rise);
            nxt_high   = sum_high + lpSUM_W'(last_high);
            nxt_low    = sum_low + lpSUM_W'(since_fall);
            nxt_min    = (since_rise < win_min) ? since_rise : win_min;
            nxt_max    = (since_rise > win_max) ? since_rise : win_max;
        end
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            since_rise    <= lpCNT_MAX;
            since_fall    <= lpCNT_MAX;
            last_high     <= '0;
            seen_rise     <= 1'b0;
            high_valid    <= 1'b0;
            win_cnt       <= '0;
            sum_period    <= '0;
            sum_high      <= '0;
            sum_low       <= '0;
            win_min       <= '0;
            win_max       <= '0;
            o_meas_valid  <= 1'b0;
            o_meas_update <= 1'b0;
            o_period_avg  <= '0;
            o_high_avg    <= '0;
            o_low_avg     <= '0;
            o_period_min  <= '0;
            o_period_max  <= '0;
        end else begin
            o_meas_update <= 1'b0;
            if (tgt_edge && tgt_rise) begin
                since_rise <= pCNT_W'(1);
            end else if (since_rise != lpCNT_MAX) begin
                since_rise <= since_rise + 1'b1;
            end
            if (tgt_edge && !tgt_rise) begin
                since_fall <= pCNT_W'(1);
            end else if (since_fall != lpCNT_MAX) begin
                since_fall <= since_fall + 1'b1;
            end

            if (o_tgt_lost) begin
                seen_rise    <= 1'b0;
                high_valid   <= 1'b0;
                win_cnt      <= '0;
                o_meas_valid <= 1'b0;
            end else if (tgt_edge) begin
                if (tgt_rise) begin
                    seen_rise <= 1'b1;
                end else if (seen_rise) begin
                    last_high  <= since_rise;
                    high_valid <= 1'b1;
                end
                if (sample) begin
                    sum_period <= nxt_period;
                    sum_high   <= nxt_high;
                    sum_low    <= nxt_low;
                    win_min    <= nxt_min;
                    win_max    <= nxt_max;
                    win_cnt    <= win_cnt + 1'b1;
                    if (win_cnt == '1) begin
                        o_period_avg  <= pCNT_W'(nxt_period >> pWIN_L2);
                        o_high_avg    <= pCNT_W'(nxt_high >> pWIN_L2);
                        o_low_avg     <= pCNT_W'(nxt_low >> pWIN_L2);
                        o_period_min  <= nxt_min;
                        o_period_max  <= nxt_max;
                        o_meas_valid  <= 1'b1;
                        o_meas_update <= 1'b1;
                    end
                end
            end
        end
    end

endmodule

`default_nettype wire
