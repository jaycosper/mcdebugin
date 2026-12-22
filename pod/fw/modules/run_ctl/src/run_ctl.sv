`timescale 1ns / 1ps
`default_nettype none

// RUN (emulation) mode control (pod/docs/emulation.md section 5): state machine, enable gating,
// core reset, the optional board /RESET pulse, run status counters (GET_RUN_STATUS) and the CPU
// register snapshot (GET_CPU_REGS).
//
//   R_IDLE  --run--> R_ENTER --bus engine idle--> R_PULSE (opt.) --> R_RESET --> R_RUN
//   R_RUN   --stop--> R_LEAVE --end of machine cycle--> R_IDLE
//
// - R_ENTER waits for z80_bus to finish; then the pins switch to the CPU (o_sel_cpu) and the core
//   is held in reset.
// - R_PULSE (SET_MODE w0 bit 8) pulls the target /RESET low for pRESET_PULSE_MS to
//   pRESET_PULSE_MS + 1 ms (expander P2 on the Trion pod, updated every 1 ms).
// - R_RESET holds the core in reset until the target /RESET has been high for pRESET_CLOCKS
//   target clock rises, then releases it. With no target clock it waits there, as a real CPU
//   would. In R_RUN a target /RESET seen low at a CLK rise sends the core back to R_RESET (board
//   reset button, watchdog).
// - R_LEAVE keeps the core running until a rising edge that would start a new machine cycle with
//   the bus quiet (no strobe, /M1 high, outside T1, bus not granted). That edge is not passed on:
//   the core freezes there and the pins go back to z80_bus. If that doesn't happen within
//   i_max_waits + 16 target clocks (or 65536 with no limit), or the clock is lost, the cycle is
//   cut instead (flag "cut").
// - Counters and the register snapshot are cleared on entering RUN and kept after Stop.
module run_ctl #(
    parameter int pCLK_HZ         = 125_000_000,
    parameter int pRESET_PULSE_MS = 100,
    parameter int pRESET_CLOCKS   = 3
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire i_run,          // mode is RUN (pod_cmd)
    input wire i_pulse_reset,  // SET_MODE option: pulse the board /RESET first
    input wire i_bus_idle,     // z80_bus has nothing in flight

    // target clock (tgt_clock)
    input wire i_ce_rise,
    input wire i_ce_fall,
    input wire i_tgt_present,
    input wire i_tgt_lost,     // pulse
    input wire i_glitch,       // pulse

    input wire [15:0] i_max_waits,  // SET_BUS wait limit (0 = none)

    // edge-tapped target inputs (tgt_sample)
    input wire i_reset_n_s,
    input wire i_wait_n_s,
    input wire i_nmi_n_s,

    // core (cpu_z80)
    input wire [ 15:0] i_addr,
    input wire         i_m1_n,
    input wire         i_mreq_n,
    input wire         i_iorq_n,
    input wire         i_rd_n,
    input wire         i_wr_n,
    input wire         i_rfsh_n,
    input wire         i_halt_n,
    input wire         i_busak_n,
    input wire [  2:0] i_tstate,
    input wire [211:0] i_reg,

    // control
    output logic o_active,      // not R_IDLE: clock source forced to Target, bus masters held off
    output logic o_sel_cpu,     // pins from the CPU core
    output logic o_core_rst_n,
    output logic o_ce_rise,     // gated enables for the core
    output logic o_ce_fall,
    output logic o_tgt_reset,   // pull the target /RESET low

    // GET_RUN_STATUS words 0-7 and GET_CPU_REGS words 0-6
    output logic [7:0][31:0] o_run_w,
    output logic [6:0][31:0] o_regs_w
);

    localparam int lpMS_CYCLES = pCLK_HZ / 1000;
    localparam int lpMS_W = $clog2(lpMS_CYCLES + 1);

    typedef enum logic [2:0] {
        R_IDLE,
        R_ENTER,
        R_PULSE,
        R_RESET,
        R_RUN,
        R_LEAVE
    } run_state_t;
    run_state_t              state;

    logic                    pulse_opt;
    logic       [       1:0] rst_cnt;  // target clock rises with /RESET high
    logic       [       9:0] pulse_ms;
    logic       [      16:0] leave_cnt;
    logic       [      16:0] leave_lim;
    logic                    freeze;  // this ce_rise ends R_LEAVE
    logic                    cut;
    logic                    lim_hit;  // leave_cnt >= leave_lim, two register stages (timing)
    logic                    lim_hi_gt;  // first stage: leave_cnt vs leave_lim, high and low halves
    logic                    lim_hi_eq;
    logic                    lim_lo_ge;
    logic                    quiet;
    logic                    go;  // enables reach the core

    // ms tick
    logic       [lpMS_W-1:0] ms_div;
    logic                    ms_tick;
    always_ff @(posedge i_clk) begin
        if (!i_rst_n || ms_div == '0) begin
            ms_div <= lpMS_W'(lpMS_CYCLES - 1);
        end else begin
            ms_div <= ms_div - 1'b1;
        end
        ms_tick <= ms_div == '0;
    end

    assign quiet = i_mreq_n && i_iorq_n && i_rd_n && i_wr_n && i_m1_n && i_busak_n &&
        (i_tstate != 3'd1);
    assign freeze = (state == R_LEAVE) && i_ce_rise && quiet;
    assign cut = (state == R_LEAVE) && (!i_tgt_present || lim_hit);
    assign go = (state == R_RUN) || ((state == R_LEAVE) && !cut);
    assign o_ce_rise = go && i_ce_rise && !freeze;
    assign o_ce_fall = go && i_ce_fall;
    assign o_active = state != R_IDLE;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state        <= R_IDLE;
            o_sel_cpu    <= 1'b0;
            o_core_rst_n <= 1'b0;
            o_tgt_reset  <= 1'b0;
            pulse_opt    <= 1'b0;
            rst_cnt      <= '0;
            pulse_ms     <= '0;
            leave_cnt    <= '0;
            leave_lim    <= '0;
            lim_hit      <= 1'b0;
            lim_hi_gt    <= 1'b0;
            lim_hi_eq    <= 1'b0;
            lim_lo_ge    <= 1'b0;
        end else begin
            leave_lim <= (i_max_waits == '0) ? 17'h1_0000 : 17'(i_max_waits) + 17'd16;
            // leave_cnt >= leave_lim in two stages: cut follows the counting enable by 2 clocks,
            // still before the next enable (>= 5 sys_clk apart). leave_cnt is 0 outside R_LEAVE,
            // so the first stage holds no stale result when R_LEAVE starts.
            lim_hi_gt <= leave_cnt[16:8] > leave_lim[16:8];
            lim_hi_eq <= leave_cnt[16:8] == leave_lim[16:8];
            lim_lo_ge <= leave_cnt[7:0] >= leave_lim[7:0];
            lim_hit   <= (state == R_LEAVE) && (lim_hi_gt || (lim_hi_eq && lim_lo_ge));
            case (state)
                R_IDLE: begin
                    o_sel_cpu <= 1'b0;
                    leave_cnt <= '0;
                    if (i_run) begin
                        state        <= R_ENTER;
                        pulse_opt    <= i_pulse_reset;
                        o_core_rst_n <= 1'b0;  // reset before the pins switch to the core
                    end
                end
                R_ENTER: begin
                    if (!i_run) begin
                        state <= R_IDLE;
                    end else if (i_bus_idle) begin
                        o_sel_cpu   <= 1'b1;
                        rst_cnt     <= '0;
                        pulse_ms    <= 10'(pRESET_PULSE_MS);
                        o_tgt_reset <= pulse_opt;
                        state       <= pulse_opt ? R_PULSE : R_RESET;
                    end
                end
                R_PULSE: begin
                    if (!i_run) begin
                        o_tgt_reset <= 1'b0;
                        state       <= R_IDLE;
                    end else if (ms_tick) begin
                        if (pulse_ms == '0) begin
                            o_tgt_reset <= 1'b0;
                            state       <= R_RESET;
                        end else begin
                            pulse_ms <= pulse_ms - 1'b1;
                        end
                    end
                end
                R_RESET: begin
                    o_core_rst_n <= 1'b0;
                    if (!i_run) begin
                        state <= R_IDLE;
                    end else if (!i_reset_n_s) begin
                        rst_cnt <= '0;
                    end else if (i_ce_rise) begin
                        if (rst_cnt == 2'(pRESET_CLOCKS - 1)) begin
                            o_core_rst_n <= 1'b1;  // the core starts at the next rise
                            state        <= R_RUN;
                        end else begin
                            rst_cnt <= rst_cnt + 1'b1;
                        end
                    end
                end
                R_RUN: begin
                    if (!i_run) begin
                        state     <= R_LEAVE;
                        leave_cnt <= '0;
                    end else if (!i_reset_n_s && i_ce_rise) begin
                        o_core_rst_n <= 1'b0;  // sampled on a CLK rise, as the Z80 does
                        rst_cnt      <= '0;
                        state        <= R_RESET;
                    end
                end
                default: begin  // R_LEAVE
                    if (freeze || cut) begin
                        state <= R_IDLE;
                    end else if (i_ce_rise) begin
                        leave_cnt <= leave_cnt + 1'b1;
                    end
                end
            endcase
        end
    end

    // ────────────────────────────────────────────────
    // Status counters
    // ────────────────────────────────────────────────
    logic mreq_d, iorq_d, nmi_d, reset_d;
    logic mreq_fall, iorq_fall, fetch;
    logic clear;  // entering RUN
    logic stopped, was_cut;
    logic [15:0] last_pc;
    logic [31:0] n_fetch, n_cycles, n_waits, n_ms;
    logic [15:0] n_intack, n_nmi, n_stops, n_glitch, n_resets;

    assign mreq_fall = mreq_d && !i_mreq_n;
    assign iorq_fall = iorq_d && !i_iorq_n;
    assign fetch     = mreq_fall && !i_m1_n;
    assign clear     = (state == R_IDLE) && i_run;

    always_ff @(posedge i_clk) begin
        mreq_d  <= i_mreq_n;
        iorq_d  <= i_iorq_n;
        nmi_d   <= i_nmi_n_s;
        reset_d <= i_reset_n_s;
        if (!i_rst_n || clear) begin
            stopped  <= 1'b0;
            was_cut  <= 1'b0;
            last_pc  <= '0;
            n_fetch  <= '0;
            n_cycles <= '0;
            n_waits  <= '0;
            n_ms     <= '0;
            n_intack <= '0;
            n_nmi    <= '0;
            n_stops  <= '0;
            n_glitch <= '0;
            n_resets <= '0;
        end else begin
            if (state == R_LEAVE && (freeze || cut)) begin
                stopped <= 1'b1;
                was_cut <= cut;
            end
            if (o_sel_cpu && o_core_rst_n) begin
                if (fetch) begin
                    last_pc <= i_addr;
                    n_fetch <= n_fetch + 1'b1;
                end
                if ((mreq_fall && i_rfsh_n) || iorq_fall) begin
                    n_cycles <= n_cycles + 1'b1;
                end
                if (iorq_fall && !i_m1_n) begin
                    n_intack <= n_intack + 1'b1;
                end
                if (o_ce_fall && i_tstate == 3'd2 && !i_wait_n_s) begin
                    n_waits <= n_waits + 1'b1;
                end
            end
            if (state == R_RUN || state == R_LEAVE) begin
                if (nmi_d && !i_nmi_n_s) begin
                    n_nmi <= n_nmi + 1'b1;
                end
            end
            if (state == R_RUN && reset_d && !i_reset_n_s) begin
                n_resets <= n_resets + 1'b1;
            end
            if (o_active) begin
                if (i_tgt_lost) begin
                    n_stops <= n_stops + 1'b1;
                end
                if (i_glitch) begin
                    n_glitch <= n_glitch + 1'b1;
                end
                if (ms_tick) begin
                    n_ms <= n_ms + 1'b1;
                end
            end
        end
    end

    logic in_reset;
    assign in_reset = (state == R_ENTER) || (state == R_PULSE) || (state == R_RESET);

    assign o_run_w[0] = {
        n_resets,
        6'd0,
        o_tgt_reset,
        was_cut,
        stopped,
        !i_tgt_present && o_active,
        (state == R_RUN) && !i_wait_n_s,
        o_sel_cpu && !i_busak_n,
        o_sel_cpu && o_core_rst_n && !i_halt_n,
        !i_reset_n_s,
        in_reset,
        state == R_RUN
    };
    assign o_run_w[1] = {16'd0, last_pc};
    assign o_run_w[2] = n_fetch;
    assign o_run_w[3] = n_cycles;
    assign o_run_w[4] = {n_nmi, n_intack};
    assign o_run_w[5] = n_waits;
    assign o_run_w[6] = {n_glitch, n_stops};
    assign o_run_w[7] = n_ms;

    // ────────────────────────────────────────────────
    // Register snapshot: at every opcode fetch (prefix bytes included) and at the freeze
    // ────────────────────────────────────────────────
    logic [211:0] regs;
    logic regs_valid, regs_at_stop;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n || clear) begin
            regs         <= '0;
            regs_valid   <= 1'b0;
            regs_at_stop <= 1'b0;
        end else if (state == R_LEAVE && (freeze || cut)) begin
            regs         <= i_reg;
            regs_valid   <= 1'b1;
            regs_at_stop <= 1'b1;
        end else if (o_sel_cpu && o_core_rst_n && fetch) begin
            regs       <= i_reg;
            regs_valid <= 1'b1;
        end
    end

    // REG: [7:0] A, [15:8] F, [23:16] A', [31:24] F', [39:32] I, [47:40] R, [63:48] SP,
    // [79:64] PC, then 16-bit BC, DE, HL, IX, BC', DE', HL', IY from bit 80, [209:208] IM,
    // [210] IFF1, [211] IFF2
    assign o_regs_w[0] = {regs[23:16], regs[31:24], regs[7:0], regs[15:8]};  // {AF', AF}
    assign o_regs_w[1] = {regs[159:144], regs[95:80]};  // {BC', BC}
    assign o_regs_w[2] = {regs[175:160], regs[111:96]};  // {DE', DE}
    assign o_regs_w[3] = {regs[191:176], regs[127:112]};  // {HL', HL}
    assign o_regs_w[4] = {regs[207:192], regs[143:128]};  // {IY, IX}
    assign o_regs_w[5] = {regs[79:64], regs[63:48]};  // {PC, SP}
    assign o_regs_w[6] = {
        6'd0,
        regs_at_stop,
        regs_valid,
        4'd0,
        regs[211],
        regs[210],
        regs[209:208],
        regs[47:40],
        regs[39:32]
    };

endmodule

`default_nettype wire
