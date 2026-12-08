`timescale 1ns / 1ps
`default_nettype none

// Test-mode idle behaviours (requirements §3.1, protocol/pod-commands.md SET_IDLE): bus cycles the
// pod runs on its own while nothing else uses the bus.
//
//   - Watchdog kick: every period (µs) a write of a value to an address in memory or I/O space.
//     The period timer runs all the time. A kick that falls due while the bus is not free waits,
//     and kicks due during the wait merge into one.
//   - DRAM refresh: back-to-back M1 cycles (opcode fetch + refresh) at a fixed address, like a
//     halted Z80. The R register (z80_bus) steps once per cycle.
//
// i_allow (set by pod_core) is true only in TEST mode with no command in progress, no background
// test and no pin test. One cycle is in flight at a time, so z80_bus goes idle for a moment
// between cycles (tgt_clock may switch the clock source then) and a command that arrives waits
// for at most one cycle.
module pod_idle
    import protocol_pkg::*;
#(
    parameter int pCLK_HZ = 125_000_000
) (
    input wire i_clk,
    input wire i_rst_n,

    // SET_IDLE: payload words, applied on i_set
    input wire        i_set,
    input wire [31:0] i_w0,
    input wire [31:0] i_w1,
    input wire [31:0] i_w2,

    // GET_IDLE response words
    output logic [31:0] o_w0,
    output logic [31:0] o_w1,
    output logic [31:0] o_w2,
    output logic [31:0] o_w3,

    input wire i_allow,

    // bus requests (z80_bus through the pod_core mux; i_done only for this master's cycles)
    output logic           o_req_valid,
    input  wire            i_req_ready,
    output bus_op_t        o_req_op,
    output logic    [15:0] o_req_addr,
    output logic    [ 7:0] o_req_wdata,
    input  wire            i_done
);

    localparam int lpUS   = pCLK_HZ / 1_000_000;
    localparam int lpUS_W = $clog2(lpUS);

    // configuration
    logic        wd_en;
    logic        rf_en;
    logic [ 1:0] wd_space;
    logic [ 7:0] wd_value;
    logic [15:0] wd_addr;
    logic [15:0] rf_addr;
    logic [31:0] wd_period;
    logic [31:0] kicks;

    assign o_w0 = {8'd0, wd_value, 6'd0, wd_space, 6'd0, rf_en, wd_en};
    assign o_w1 = {rf_addr, wd_addr};
    assign o_w2 = wd_period;
    assign o_w3 = kicks;

    // ────────────────────────────────────────────────
    // Watchdog period timer
    // ────────────────────────────────────────────────
    logic [lpUS_W-1:0] pre;
    logic              us_tick;
    logic [      31:0] us_cnt;  // µs to the next kick - 1 (down-counter: no wide compare)
    logic              kick_pend;
    logic              wd_run;

    assign us_tick = (pre == lpUS_W'(lpUS - 1));
    assign wd_run  = wd_en && (wd_period != '0);

    // ────────────────────────────────────────────────
    // Requests
    // ────────────────────────────────────────────────
    logic busy;  // a cycle is in flight
    logic is_kick;
    logic accept;

    assign is_kick     = kick_pend;
    assign o_req_valid = i_allow && !busy && (kick_pend || rf_en);
    assign o_req_addr  = is_kick ? wd_addr : rf_addr;
    assign o_req_wdata = wd_value;
    assign o_req_op    = !is_kick ? BUS_M1 : (wd_space == SPACE_IO) ? BUS_IO_WR : BUS_MEM_WR;
    assign accept      = o_req_valid && i_req_ready;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            wd_en     <= 1'b0;
            rf_en     <= 1'b0;
            wd_space  <= '0;
            wd_value  <= '0;
            wd_addr   <= '0;
            rf_addr   <= '0;
            wd_period <= '0;
            kicks     <= '0;
            pre       <= '0;
            us_cnt    <= '0;
            kick_pend <= 1'b0;
            busy      <= 1'b0;
        end else begin
            pre <= us_tick ? '0 : pre + 1'b1;
            if (us_tick && wd_run) begin
                if (us_cnt == '0) begin
                    us_cnt    <= wd_period - 1'b1;
                    kick_pend <= 1'b1;
                end else begin
                    us_cnt <= us_cnt - 1'b1;
                end
            end

            if (accept) begin
                busy <= 1'b1;
                if (is_kick) begin
                    kick_pend <= 1'b0;
                    if (kicks != '1) begin
                        kicks <= kicks + 1'b1;
                    end
                end
            end else if (i_done) begin
                busy <= 1'b0;
            end

            if (i_set) begin
                wd_en     <= i_w0[0];
                rf_en     <= i_w0[1];
                wd_space  <= i_w0[9:8];
                wd_value  <= i_w0[23:16];
                wd_addr   <= i_w1[15:0];
                rf_addr   <= i_w1[31:16];
                wd_period <= i_w2;
                us_cnt    <= i_w2 - 1'b1;
                kick_pend <= 1'b0;
                kicks     <= '0;
            end
        end
    end

endmodule

`default_nettype wire
