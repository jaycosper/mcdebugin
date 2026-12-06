`timescale 1ns / 1ps
`default_nettype none

// Test-mode Z80 bus engine (docs/clocking.md §8-§9).
//
// Runs one Z80 machine cycle per request (bus_op_t), T-state for T-state, advancing only on the
// clock enables from tgt_clock: i_ce_rise starts a T-state, i_ce_fall is its middle. Requests are
// buffered one deep, so a request accepted during a cycle starts right after it with no idle
// T-state (block operations run back to back, as on a real Z80).
//
// Control timing (Z80 datasheet), "H"/"L" = clock high/low half of the T-state:
//   M1      /M1 T1H..T2/Tw; /MREQ,/RD T1L..T2/Tw; data in at T3 rise;
//           /RFSH T3..T4, refresh address {I, R}, /MREQ T3L..T4H; R increments
//   MEM RD  /MREQ,/RD T1L..T3H; data in at T3 fall
//   MEM WR  /MREQ T1L..T3H, /WR T2L..T3H; data out T1L..end of T3
//   IO RD   /IORQ,/RD T2..T3H (T2, automatic Tw, T3); data in at T3 fall
//   IO WR   /IORQ,/WR T2..T3H; data out T1L..end of T3
// /WAIT is sampled at the fall of T2 (memory, M1) and of every Tw (all). A low sample adds a
// Tw. i_max_waits (0 = no limit) ends a cycle that waits longer, with o_wait_timeout set: a
// real Z80 would hang, the pod reports instead.
//
// Outputs are decoded from registers that change on the cycle after a clock enable; the top
// level registers them again in the I/O cells.
//
// Input sampling: i_data and i_wait_n are registered every i_clk into a short history. An
// enable reaches this module a fixed number of clocks after the target edge, so the history
// entry pSAMPLE_TAP is read: with tgt_clock's latency, tap 3 is the last sample taken before
// the target clock edge (setup side, never after the edge). See the timing note in
// docs/clocking.md §8.
module z80_bus
    import protocol_pkg::*;
#(
    parameter int pHIST_DEPTH = 6,
    parameter int pSAMPLE_TAP = 3
) (
    input wire i_clk,
    input wire i_rst_n,

    // clock enables (tgt_clock)
    input wire i_ce_rise,
    input wire i_ce_fall,
    input wire i_clk_lost, // pulse: target clock lost (flags the cycle in progress)

    // request (valid/ready)
    input     wire            i_req_valid,
    output    logic           o_req_ready,
    input var bus_op_t        i_req_op,
    input     wire     [15:0] i_req_addr,
    input     wire     [ 7:0] i_req_wdata,

    // settings
    input wire [15:0] i_max_waits,  // wait states before a cycle is cut short; 0 = no limit
    input wire [ 7:0] i_ireg,       // I register: refresh address high byte

    // result, valid with o_done
    output logic        o_done,          // pulse at the end of each cycle
    output logic [ 7:0] o_rdata,         // read data (M1, MEM RD, IO RD)
    output logic [15:0] o_waits,         // wait states inserted (not counting the I/O auto Tw)
    output logic        o_wait_timeout,  // cycle cut short by i_max_waits
    output logic        o_clk_lost,      // target clock lost during the cycle

    // status
    output logic               o_busy,
    output bus_tstate_t        o_tstate,
    output logic        [ 7:0] o_rreg,     // R register (refresh counter)
    output logic               o_sample,   // pulse: data sample point of the current cycle
    output logic        [15:0] o_cyc_addr, // address of the current (or last) cycle

    // bus pins (active-low controls)
    output logic [15:0] o_addr,
    output logic [ 7:0] o_data,
    output logic        o_data_oe,
    output logic        o_m1_n,
    output logic        o_mreq_n,
    output logic        o_iorq_n,
    output logic        o_rd_n,
    output logic        o_wr_n,
    output logic        o_rfsh_n,
    input  wire  [ 7:0] i_data,
    input  wire         i_wait_n
);

    // ────────────────────────────────────────────────
    // Input sample history
    // ────────────────────────────────────────────────
    // {wait_n, data}; [0] is the I/O cell register. Kept in flip-flops: Quartus would otherwise
    // map the history to an M9K shift register, which takes the pins without I/O-cell registers.
    (* altera_attribute = "-name AUTO_SHIFT_REGISTER_RECOGNITION OFF" *)
    logic [pHIST_DEPTH-1:0][8:0] hist;
    logic [            7:0]      data_s;
    logic                        wait_s;

    always_ff @(posedge i_clk) begin
        hist <= {hist[pHIST_DEPTH-2:0], {i_wait_n, i_data}};
    end
    assign data_s = hist[pSAMPLE_TAP][7:0];
    assign wait_s = hist[pSAMPLE_TAP][8];

    // ────────────────────────────────────────────────
    // Cycle state
    // ────────────────────────────────────────────────
    bus_tstate_t        tstate;
    logic               half_hi;  // in the clock-high half of the T-state
    bus_op_t            op;
    logic        [15:0] addr_q;
    logic        [ 7:0] wdata_q;
    logic        [ 7:0] rdata;
    logic        [ 7:0] rreg;
    logic               wait_req;  // last /WAIT sample was low
    logic        [15:0] n_waits;
    logic               wto;
    logic               lost;

    logic               pend_valid;
    bus_op_t            pend_op;
    logic        [15:0] pend_addr;
    logic        [ 7:0] pend_wdata;

    logic               is_io;
    logic               is_rd;
    logic               wait_limit;
    bus_tstate_t        nxt;
    logic               end_cyc;
    logic               start;
    logic               wait_more;
    logic               wait_cut;

    assign is_io       = (op == BUS_IO_RD) || (op == BUS_IO_WR);
    assign is_rd       = (op == BUS_MEM_RD) || (op == BUS_IO_RD);
    assign o_req_ready = !pend_valid;
    assign o_busy      = pend_valid || (tstate != TS_IDLE);
    assign o_tstate    = tstate;
    assign o_rreg      = rreg;
    assign o_cyc_addr  = addr_q;

    // n_waits >= i_max_waits in two registered stages, split into bytes (timing). n_waits changes
    // only at a clock rise, and tgt_clock spaces the enables several clocks apart.
    logic wl_on, wl_gt_hi, wl_eq_hi, wl_ge_lo;
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            wl_on      <= 1'b0;
            wl_gt_hi   <= 1'b0;
            wl_eq_hi   <= 1'b0;
            wl_ge_lo   <= 1'b0;
            wait_limit <= 1'b0;
        end else begin
            wl_on      <= i_max_waits != '0;
            wl_gt_hi   <= n_waits[15:8] > i_max_waits[15:8];
            wl_eq_hi   <= n_waits[15:8] == i_max_waits[15:8];
            wl_ge_lo   <= n_waits[7:0] >= i_max_waits[7:0];
            wait_limit <= wl_on && (wl_gt_hi || (wl_eq_hi && wl_ge_lo));
        end
    end

    // next T-state at a clock rise
    always_comb begin
        nxt       = tstate;
        end_cyc   = 1'b0;
        wait_more = 1'b0;
        wait_cut  = 1'b0;
        case (tstate)
            TS_T1: nxt = TS_T2;
            TS_T2, TS_TW: begin
                if (tstate == TS_T2 && is_io) begin
                    nxt = TS_TW;  // automatic I/O wait state
                end else if (!wait_req) begin
                    nxt = TS_T3;
                end else if (wait_limit) begin
                    nxt      = TS_T3;
                    wait_cut = 1'b1;
                end else begin
                    nxt       = TS_TW;
                    wait_more = 1'b1;
                end
            end
            TS_T3: begin
                if (op == BUS_M1) begin
                    nxt = TS_T4;
                end else begin
                    end_cyc = 1'b1;
                end
            end
            TS_T4: end_cyc = 1'b1;
            default: begin
            end
        endcase
        start = pend_valid && (end_cyc || (tstate == TS_IDLE));
        if (end_cyc || (tstate == TS_IDLE)) begin
            nxt = start ? TS_T1 : TS_IDLE;
        end
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            tstate         <= TS_IDLE;
            half_hi        <= 1'b0;
            op             <= BUS_M1;
            addr_q         <= '0;
            wdata_q        <= '0;
            rdata          <= '0;
            rreg           <= '0;
            wait_req       <= 1'b0;
            n_waits        <= '0;
            wto            <= 1'b0;
            lost           <= 1'b0;
            pend_valid     <= 1'b0;
            pend_op        <= BUS_M1;
            pend_addr      <= '0;
            pend_wdata     <= '0;
            o_done         <= 1'b0;
            o_rdata        <= '0;
            o_waits        <= '0;
            o_wait_timeout <= 1'b0;
            o_clk_lost     <= 1'b0;
            o_sample       <= 1'b0;
        end else begin
            o_done   <= 1'b0;
            o_sample <= 1'b0;
            if (i_req_valid && !pend_valid) begin
                pend_valid <= 1'b1;
                pend_op    <= i_req_op;
                pend_addr  <= i_req_addr;
                pend_wdata <= i_req_wdata;
            end
            if (i_clk_lost && (tstate != TS_IDLE)) begin
                lost <= 1'b1;
            end

            if (i_ce_rise) begin
                half_hi <= 1'b1;
                tstate  <= nxt;
                if (wait_more) begin
                    n_waits <= n_waits + 1'b1;
                end
                if (wait_cut) begin
                    wto <= 1'b1;
                end
                if (op == BUS_M1 && nxt == TS_T3) begin
                    rdata    <= data_s;  // opcode: sampled at the T3 rise
                    o_sample <= 1'b1;
                end
                if (end_cyc) begin
                    o_done         <= 1'b1;
                    o_rdata        <= rdata;
                    o_waits        <= n_waits;
                    o_wait_timeout <= wto;
                    o_clk_lost     <= lost || i_clk_lost;
                    if (op == BUS_M1) begin
                        rreg[6:0] <= rreg[6:0] + 1'b1;
                    end
                end
                if (start) begin
                    op         <= pend_op;
                    addr_q     <= pend_addr;
                    wdata_q    <= pend_wdata;
                    pend_valid <= 1'b0;
                    n_waits    <= '0;
                    wto        <= 1'b0;
                    lost       <= 1'b0;
                end
            end else if (i_ce_fall) begin
                half_hi <= 1'b0;
                if ((tstate == TS_T2 && !is_io) || tstate == TS_TW) begin
                    wait_req <= !wait_s;
                end
                if (tstate == TS_T3 && is_rd) begin
                    rdata <= data_s;
                end
                if (tstate == TS_T3 && op != BUS_M1) begin
                    o_sample <= 1'b1;
                end
            end
        end
    end

    // ────────────────────────────────────────────────
    // Pin decode
    // ────────────────────────────────────────────────
    logic t1h, t1l, t2tw, t3, t3h, t3l, t4, t4h;
    logic m1, mreq, iorq, rd, wr, rfsh, oe;

    assign t1h  = (tstate == TS_T1) && half_hi;
    assign t1l  = (tstate == TS_T1) && !half_hi;
    assign t2tw = (tstate == TS_T2) || (tstate == TS_TW);
    assign t3   = (tstate == TS_T3);
    assign t3h  = t3 && half_hi;
    assign t3l  = t3 && !half_hi;
    assign t4   = (tstate == TS_T4);
    assign t4h  = t4 && half_hi;

    always_comb begin
        m1   = 1'b0;
        mreq = 1'b0;
        iorq = 1'b0;
        rd   = 1'b0;
        wr   = 1'b0;
        rfsh = 1'b0;
        oe   = 1'b0;
        case (op)
            BUS_M1: begin
                m1   = t1h || t1l || t2tw;
                rd   = t1l || t2tw;
                rfsh = t3 || t4;
                mreq = t1l || t2tw || t3l || t4h;
            end
            BUS_MEM_RD: begin
                mreq = t1l || t2tw || t3h;
                rd   = mreq;
            end
            BUS_MEM_WR: begin
                mreq = t1l || t2tw || t3h;
                wr   = ((tstate == TS_T2) && !half_hi) || (tstate == TS_TW) || t3h;
                oe   = t1l || t2tw || t3;
            end
            BUS_IO_RD: begin
                iorq = t2tw || t3h;
                rd   = iorq;
            end
            BUS_IO_WR: begin
                iorq = t2tw || t3h;
                wr   = iorq;
                oe   = t1l || t2tw || t3;
            end
            default: begin
            end
        endcase
    end

    assign o_m1_n    = !m1;
    assign o_mreq_n  = !mreq;
    assign o_iorq_n  = !iorq;
    assign o_rd_n    = !rd;
    assign o_wr_n    = !wr;
    assign o_rfsh_n  = !rfsh;
    assign o_data_oe = oe;
    assign o_data    = wdata_q;
    assign o_addr    = (op == BUS_M1 && (t3 || t4)) ? {i_ireg, rreg} : addr_q;

endmodule

`default_nettype wire
