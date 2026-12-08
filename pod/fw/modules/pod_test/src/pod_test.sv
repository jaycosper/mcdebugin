`timescale 1ns / 1ps
`default_nettype none

// Background test engine (protocol/pod-commands.md §6): RAM test, ROM CRC, read loop, write loop.
//
// Started by pod_cmd with its parameters, then runs on its own, issuing z80_bus requests back to
// back, until all passes are done, it is stopped (i_stop), or it stops on an error. While
// o_busy is set it owns the bus (pod_core muxes the requests) and pod_cmd keeps answering
// status commands from the outputs below.
//
// Each request carries a tag (expected byte, compare / CRC / last-of-pass flags) through a small
// FIFO that pops on z80_bus o_done, so results are checked in order while cycles overlap. Result
// processing is pipelined (capture, compare / CRC, end of pass) to keep the CRC and compares
// out of the bus-done path.
//
// RAM test, per pass, for each enabled sub-test in order:
//   walking 0s / walking 1s: per address, for each bit, write the pattern and read it back;
//   random: write the whole range from a xorshift32 sequence, then regenerate and read it back
//           (catches address faults); the seed is i_seed + pass index.
// ROM CRC / read loop: read the range (read loop: optionally a fixed address); CRC-32/MPEG-2 of
// each pass's bytes in order; a pass CRC that differs from pass 1 sets o_crc_changed.
// Write loop: write the range with i_wvalue (i_walt: ~value on odd passes).
module pod_test
    import protocol_pkg::*;
(
    input wire i_clk,
    input wire i_rst_n,

    // control (from pod_cmd)
    input     wire               i_start,        // pulse; ignored while busy
    input var test_kind_t        i_kind,
    input     wire        [15:0] i_base,
    input     wire        [16:0] i_count,        // bytes per sweep, 1..65536
    input     wire        [ 1:0] i_space,        // bus_space_t (RAM/ROM: memory)
    input     wire               i_fixed,        // don't increment the address
    input     wire        [15:0] i_passes,       // 0 = until stopped
    input     wire        [ 2:0] i_ram_tests,    // bit0 walking 0s, bit1 walking 1s, bit2 random
    input     wire               i_stop_on_err,
    input     wire        [31:0] i_seed,
    input     wire        [ 7:0] i_wvalue,
    input     wire               i_walt,
    input     wire               i_stop,         // pulse: stop after the cycles in flight
    input     wire               i_src_internal,

    // status
    output logic              o_busy,
    output test_kind_t        o_kind,
    output logic              o_done,         // all passes completed
    output logic              o_err_stopped,  // stopped on the first error
    output logic              o_crc_changed,
    output logic       [31:0] o_passes,       // passes completed
    output logic              o_pass_end,     // pulse: o_passes steps (signature window)
    output logic       [31:0] o_err_count,    // saturating
    output logic       [31:0] o_first_err,    // {actual, expected, address}
    output logic       [31:0] o_last_err,
    output logic       [31:0] o_crc_last,
    output logic       [31:0] o_crc_first,
    output logic       [31:0] o_bs,           // bus status word over the test
    output logic       [ 5:0] o_log_count,    // errors in the log, 0..32
    input  wire        [ 4:0] i_log_rd_addr,
    output logic       [31:0] o_log_rd_data,  // one cycle latency

    // bus requests and results (z80_bus, through the pod_core mux)
    output logic           o_req_valid,
    input  wire            i_req_ready,
    output bus_op_t        o_req_op,
    output logic    [15:0] o_req_addr,
    output logic    [ 7:0] o_req_wdata,
    input  wire            i_done,
    input  wire     [ 7:0] i_rdata,
    input  wire     [15:0] i_waits,
    input  wire            i_wait_timeout,
    input  wire            i_clk_lost
);

    // RAM sub-tests, in execution order
    typedef enum logic [2:0] {
        SUB_WALK0,
        SUB_WALK1,
        SUB_RNDW,
        SUB_RNDR,
        SUB_END
    } sub_t;

    function automatic logic [31:0] xorshift32(logic [31:0] x);
        logic [31:0] y = x;
        y = y ^ (y << 13);
        y = y ^ (y >> 17);
        y = y ^ (y << 5);
        return y;
    endfunction

    // ────────────────────────────────────────────────
    // Parameters of the running test
    // ────────────────────────────────────────────────
    logic        stop_req;
    logic [15:0] base;
    logic [16:0] count_m1;
    logic [ 1:0] space;
    logic        fixed;
    logic [15:0] pass_left;  // passes still to issue (i_passes != 0)
    logic        finite;  // i_passes != 0
    logic        pass_one;  // pass_left == 1: the pass being issued is the last
    logic [ 2:0] tests;
    logic        stop_on_err;
    logic [ 7:0] wvalue;
    logic        walt;

    function automatic sub_t first_sub(logic [2:0] t);
        if (t[0]) return SUB_WALK0;
        if (t[1]) return SUB_WALK1;
        return SUB_RNDW;
    endfunction

    function automatic sub_t next_sub(sub_t s, logic [2:0] t);
        case (s)
            SUB_WALK0: return t[1] ? SUB_WALK1 : (t[2] ? SUB_RNDW : SUB_END);
            SUB_WALK1: return t[2] ? SUB_RNDW : SUB_END;
            SUB_RNDW:  return SUB_RNDR;
            default:   return SUB_END;
        endcase
    endfunction

    // the xorshift generator must not start at 0
    function automatic logic [31:0] nz(logic [31:0] x);
        return (x == '0) ? 32'd1 : x;
    endfunction

    // ────────────────────────────────────────────────
    // Request sequencer
    // ────────────────────────────────────────────────
    logic [31:0] iss_pass;  // passes fully issued
    logic        iss_done;  // all passes issued
    logic [16:0] idx;
    sub_t        sub;
    logic [ 2:0] bitn;
    logic        rw;  // walking: 0 = write the pattern, 1 = read it back
    logic [31:0] rng;
    logic [31:0] seed_cur;  // seed + passes issued (random sub-test of the current pass)
    logic [31:0] seed_nxt;  // seed_cur + 1

    logic [ 7:0] pat;
    logic        op_wr;
    logic [ 7:0] op_data;  // write data, or expected read data
    logic        op_cmp;
    logic        op_crc;
    logic        addr_step;  // this request is the last one at its address
    logic        end_sweep;
    sub_t        nsub;
    logic        pass_end;  // this request is the last one of the pass

    logic [ 2:0] fcount;  // requests in flight
    logic        accept;

    assign pat = (sub == SUB_WALK1) ? (8'b1 << bitn) : ~(8'b1 << bitn);
    // idx == count_m1, kept as a register with a down-counter of the bytes left (timing)
    logic [16:0] idx_left;  // count_m1 - idx
    assign nsub = next_sub(sub, tests);

    always_comb begin
        op_wr     = 1'b0;
        op_data   = 8'h00;
        op_cmp    = 1'b0;
        op_crc    = 1'b0;
        addr_step = 1'b1;
        case (o_kind)
            TEST_RAM: begin
                case (sub)
                    SUB_WALK0, SUB_WALK1: begin
                        op_wr     = !rw;
                        op_data   = pat;
                        op_cmp    = rw;
                        addr_step = rw && (bitn == 3'd7);
                    end
                    SUB_RNDW: begin
                        op_wr   = 1'b1;
                        op_data = rng[7:0];
                    end
                    default: begin  // SUB_RNDR
                        op_data = rng[7:0];
                        op_cmp  = 1'b1;
                    end
                endcase
            end
            TEST_WRITE_LOOP: begin
                op_wr   = 1'b1;
                op_data = (walt && iss_pass[0]) ? ~wvalue : wvalue;
            end
            default: op_crc = 1'b1;  // ROM CRC, read loop
        endcase
        pass_end = addr_step && end_sweep && (o_kind != TEST_RAM || nsub == SUB_END);
        case (space)
            SPACE_IO: o_req_op = op_wr ? BUS_IO_WR : BUS_IO_RD;
            SPACE_M1: o_req_op = BUS_M1;
            default:  o_req_op = op_wr ? BUS_MEM_WR : BUS_MEM_RD;
        endcase
    end

    assign o_req_valid = o_busy && !stop_req && !iss_done && (fcount < 3'd3);
    assign o_req_addr  = fixed ? base : base + idx[15:0];
    assign o_req_wdata = op_data;
    assign accept      = o_req_valid && i_req_ready;

    // ────────────────────────────────────────────────
    // In-flight tags
    // ────────────────────────────────────────────────
    typedef struct packed {
        logic        last;  // last request of a pass
        logic        cmp;
        logic        crc;
        logic [7:0]  exp;
        logic [15:0] addr;
    } tag_t;

    tag_t [3:0] fifo;
    logic [1:0] wr_ptr;
    logic [1:0] rd_ptr;
    logic       pop;

    assign pop = i_done && (fcount != '0);

    // ────────────────────────────────────────────────
    // Result pipeline
    // ────────────────────────────────────────────────
    logic        s1_v;  // stage 1: captured result
    tag_t        s1_tag;
    logic [ 7:0] s1_data;
    logic        s2_v;  // stage 2: end of pass, CRC compare
    logic [31:0] crc;
    logic [31:0] crc_new;
    logic        s1_err;
    logic [31:0] err_word;
    logic [16:0] waits_sum;
    logic        bs_wto;
    logic        bs_lost;
    logic        bs_int;
    logic [15:0] bs_waits;

    assign crc_new    = crc32_update_byte(crc, s1_data);
    assign err_word   = {s1_data, s1_tag.exp, s1_tag.addr};
    assign waits_sum  = {1'b0, bs_waits} + {1'b0, i_waits};
    assign o_bs       = {bs_waits, 13'd0, bs_int, bs_lost, bs_wto};
    assign o_pass_end = s2_v;

    (* ramstyle = "M9K" *) logic [31:0] log_ram[pTEST_LOG_DEPTH];
    always_ff @(posedge i_clk) begin
        if (s1_v && s1_err && (o_log_count < 6'(pTEST_LOG_DEPTH))) begin
            log_ram[o_log_count[4:0]] <= err_word;
        end
        o_log_rd_data <= log_ram[i_log_rd_addr];
    end

    // ────────────────────────────────────────────────
    // Control
    // ────────────────────────────────────────────────
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            o_busy        <= 1'b0;
            o_kind        <= TEST_NONE;
            o_done        <= 1'b0;
            o_err_stopped <= 1'b0;
            o_crc_changed <= 1'b0;
            o_passes      <= '0;
            o_err_count   <= '0;
            o_first_err   <= '0;
            o_last_err    <= '0;
            o_crc_last    <= '0;
            o_crc_first   <= '0;
            o_log_count   <= '0;
            stop_req      <= 1'b0;
            base          <= '0;
            count_m1      <= '0;
            space         <= '0;
            fixed         <= 1'b0;
            pass_left     <= '0;
            finite        <= 1'b0;
            pass_one      <= 1'b0;
            tests         <= '0;
            stop_on_err   <= 1'b0;
            wvalue        <= '0;
            walt          <= 1'b0;
            iss_pass      <= '0;
            iss_done      <= 1'b0;
            idx           <= '0;
            idx_left      <= '0;
            end_sweep     <= 1'b0;
            sub           <= SUB_WALK0;
            bitn          <= '0;
            rw            <= 1'b0;
            rng           <= 32'd1;
            seed_cur      <= '0;
            seed_nxt      <= '0;
            fifo          <= '0;
            wr_ptr        <= '0;
            rd_ptr        <= '0;
            fcount        <= '0;
            s1_v          <= 1'b0;
            s1_tag        <= '0;
            s1_data       <= '0;
            s1_err        <= 1'b0;
            s2_v          <= 1'b0;
            crc           <= pCRC_INIT;
            bs_wto        <= 1'b0;
            bs_lost       <= 1'b0;
            bs_int        <= 1'b0;
            bs_waits      <= '0;
        end else if (!o_busy) begin
            s1_v <= 1'b0;
            s2_v <= 1'b0;
            if (i_start) begin
                o_busy        <= 1'b1;
                o_kind        <= i_kind;
                o_done        <= 1'b0;
                o_err_stopped <= 1'b0;
                o_crc_changed <= 1'b0;
                o_passes      <= '0;
                o_err_count   <= '0;
                o_first_err   <= '0;
                o_last_err    <= '0;
                o_crc_last    <= '0;
                o_crc_first   <= '0;
                o_log_count   <= '0;
                stop_req      <= 1'b0;
                base          <= i_base;
                count_m1      <= i_count - 1'b1;
                space         <= i_space;
                fixed         <= i_fixed;
                pass_left     <= i_passes;
                finite        <= i_passes != '0;
                pass_one      <= i_passes == 16'd1;
                tests         <= i_ram_tests;
                stop_on_err   <= i_stop_on_err;
                wvalue        <= i_wvalue;
                walt          <= i_walt;
                iss_pass      <= '0;
                iss_done      <= 1'b0;
                idx           <= '0;
                idx_left      <= i_count - 1'b1;
                end_sweep     <= i_count == 17'd1;
                sub           <= first_sub(i_ram_tests);
                bitn          <= '0;
                rw            <= 1'b0;
                rng           <= nz(i_seed);
                seed_cur      <= i_seed;
                seed_nxt      <= i_seed + 1'b1;
                wr_ptr        <= '0;
                rd_ptr        <= '0;
                fcount        <= '0;
                crc           <= pCRC_INIT;
                bs_wto        <= 1'b0;
                bs_lost       <= 1'b0;
                bs_int        <= 1'b0;
                bs_waits      <= '0;
            end
        end else begin
            if (i_stop) begin
                stop_req <= 1'b1;
            end

            // ── issue ──
            if (accept) begin
                fifo[wr_ptr].last <= pass_end;
                fifo[wr_ptr].cmp  <= op_cmp;
                fifo[wr_ptr].crc  <= op_crc;
                fifo[wr_ptr].exp  <= op_data;
                fifo[wr_ptr].addr <= o_req_addr;
                wr_ptr            <= wr_ptr + 1'b1;
                if (o_kind == TEST_RAM && (sub == SUB_WALK0 || sub == SUB_WALK1)) begin
                    rw <= !rw;
                    if (rw) begin
                        bitn <= bitn + 1'b1;
                    end
                end
                if (o_kind == TEST_RAM && (sub == SUB_RNDW || sub == SUB_RNDR)) begin
                    rng <= xorshift32(rng);
                end
                if (addr_step) begin
                    if (!end_sweep) begin
                        idx       <= idx + 1'b1;
                        idx_left  <= idx_left - 1'b1;
                        end_sweep <= idx_left == 17'd1;
                    end else begin
                        idx       <= '0;
                        idx_left  <= count_m1;
                        end_sweep <= count_m1 == '0;
                        if (pass_end) begin
                            iss_pass  <= iss_pass + 1'b1;
                            seed_cur  <= seed_nxt;
                            seed_nxt  <= seed_nxt + 1'b1;
                            // counted down rather than compared with iss_pass (timing)
                            pass_left <= pass_left - 1'b1;
                            pass_one  <= pass_left == 16'd2;
                            if (finite && pass_one) begin
                                iss_done <= 1'b1;
                            end
                            if (o_kind == TEST_RAM) begin
                                sub <= first_sub(tests);
                                rng <= nz(seed_nxt);
                            end
                        end else begin  // RAM: next sub-test
                            sub <= nsub;
                            rng <= nz(seed_cur);
                        end
                    end
                end
            end

            // ── stage 1: capture a result ──
            s1_v <= pop;
            if (pop) begin
                s1_tag   <= fifo[rd_ptr];
                s1_data  <= i_rdata;
                // compared on capture (timing)
                s1_err   <= fifo[rd_ptr].cmp && (i_rdata != fifo[rd_ptr].exp);
                rd_ptr   <= rd_ptr + 1'b1;
                bs_wto   <= bs_wto | i_wait_timeout;
                bs_lost  <= bs_lost | i_clk_lost;
                bs_int   <= bs_int | i_src_internal;
                bs_waits <= waits_sum[16] ? 16'hFFFF : waits_sum[15:0];
            end
            fcount <= fcount + 3'(accept) - 3'(pop);

            // ── stage 2: compare, CRC ──
            s2_v   <= s1_v && s1_tag.last;
            if (s1_v) begin
                if (s1_err) begin
                    if (o_err_count != '1) begin
                        o_err_count <= o_err_count + 1'b1;
                    end
                    if (o_err_count == '0) begin
                        o_first_err <= err_word;
                    end
                    o_last_err <= err_word;
                    if (o_log_count < 6'(pTEST_LOG_DEPTH)) begin
                        o_log_count <= o_log_count + 1'b1;
                    end
                    if (stop_on_err) begin
                        stop_req      <= 1'b1;
                        o_err_stopped <= 1'b1;
                    end
                end
                if (s1_tag.crc) begin
                    crc <= s1_tag.last ? pCRC_INIT : crc_new;
                    if (s1_tag.last) begin
                        o_crc_last <= crc_new;
                    end
                end
            end

            // ── stage 3: end of pass ──
            if (s2_v) begin
                o_passes <= o_passes + 1'b1;
                if (o_passes == '0) begin
                    o_crc_first <= o_crc_last;
                end else if (o_crc_last != o_crc_first) begin
                    o_crc_changed <= 1'b1;
                end
            end

            // ── finished: nothing more to issue and nothing in flight ──
            if ((stop_req || iss_done) && fcount == '0 && !pop && !s1_v && !s2_v) begin
                o_busy <= 1'b0;
                o_done <= iss_done;
            end
        end
    end

endmodule

`default_nettype wire
