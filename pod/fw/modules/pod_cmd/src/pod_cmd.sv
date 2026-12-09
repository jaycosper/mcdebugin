`timescale 1ns / 1ps
`default_nettype none

// Command dispatcher: executes the v0.1 command set (protocol/pod-commands.md) received through
// pod_protocol, using tgt_clock (clock settings and monitor) and z80_bus (bus cycles).
//
// One command at a time: fetch the first payload words, decode and check (error responses as
// in pod-commands.md §1), execute, write the response payload into the response RAM, send the
// response and release the command, then wait until the response is on the wire.
//
// READ / WRITE / FILL keep z80_bus's one-deep request buffer full, so bytes run as back-to-back
// machine cycles. READ data is packed into response words as the cycles complete; the bus
// status word (BS) is written last, at payload word 0.
module pod_cmd
    import protocol_pkg::*;
#(
    parameter int pCLK_HZ      = 125_000_000,
    parameter bit pHAS_UPDATER = 1'b0          // FW_ENTER_UPDATER (Trion; else NOT_IMPL)
) (
    input wire i_clk,
    input wire i_rst_n,

    // identity
    input wire [23:0] i_fw_version,  // {major, minor, patch}
    input wire [31:0] i_git_hash,    // [31:4] short hash, [3:0] 0 clean / F dirty

    // target supply (tgt_power; 0 = not measured)
    input wire        i_tgt_pwr_ok,  // target powered
    input wire [15:0] i_tgt_mv,      // target supply, mV

    // command (pod_protocol)
    input     wire                                 i_cmd_valid,
    input var header_t                             i_cmd_hdr,
    output    logic                                o_cmd_complete,
    output    logic      [pPAYLOAD_ADDR_WIDTH-1:0] o_cmd_rd_addr,
    input var msg_data_t                           i_cmd_rd_data,

    // response (pod_protocol)
    output logic                                o_rsp_wr_en,
    output logic      [pPAYLOAD_ADDR_WIDTH-1:0] o_rsp_wr_addr,
    output msg_data_t                           o_rsp_wr_data,
    output header_t                             o_rsp_hdr,
    output logic                                o_rsp_ready,
    input  wire                                 i_rsp_sent,

    // link counters (pod_protocol)
    input wire [7:0] i_rx_error_count,
    input wire [7:0] i_cmd_error_count,
    input wire [7:0] i_rsp_error_count,

    // clock settings (tgt_clock)
    output clk_src_t        o_clk_src,
    output logic     [31:0] o_nco_step,
    output logic     [23:0] o_loss_timeout,
    output logic            o_clk_clear,     // pulse: clear glitch/loss counters

    // clock status (tgt_clock)
    input wire        i_tgt_present,
    input wire        i_src_internal,
    input wire [15:0] i_glitch_count,
    input wire [ 7:0] i_loss_count,
    input wire        i_meas_valid,
    input wire [23:0] i_period_avg,
    input wire [23:0] i_high_avg,
    input wire [23:0] i_low_avg,
    input wire [23:0] i_period_min,
    input wire [23:0] i_period_max,

    // bus settings (z80_bus)
    output logic [15:0] o_max_waits,
    output logic [ 7:0] o_ireg,

    // bus requests and results (z80_bus)
    output logic           o_bus_req_valid,
    input  wire            i_bus_req_ready,
    output bus_op_t        o_bus_req_op,
    output logic    [15:0] o_bus_req_addr,
    output logic    [ 7:0] o_bus_req_wdata,
    input  wire            i_bus_done,
    input  wire     [ 7:0] i_bus_rdata,
    input  wire     [15:0] i_bus_waits,
    input  wire            i_bus_wait_timeout,
    input  wire            i_bus_clk_lost,

    // background tests (pod_test)
    output    logic              o_test_start,
    output    test_kind_t        o_test_kind,
    output    logic       [15:0] o_test_base,
    output    logic       [16:0] o_test_count,
    output    logic       [ 1:0] o_test_space,
    output    logic              o_test_fixed,
    output    logic       [15:0] o_test_passes,
    output    logic       [ 2:0] o_test_ram_tests,
    output    logic              o_test_stop_on_err,
    output    logic       [31:0] o_test_seed,
    output    logic       [ 7:0] o_test_wvalue,
    output    logic              o_test_walt,
    output    logic              o_test_stop,
    input     wire               i_test_busy,
    input var test_kind_t        i_test_kind,
    input     wire               i_test_done,
    input     wire               i_test_err_stopped,
    input     wire               i_test_crc_changed,
    input     wire        [31:0] i_test_passes,
    input     wire        [31:0] i_test_err_count,
    input     wire        [31:0] i_test_first_err,
    input     wire        [31:0] i_test_last_err,
    input     wire        [31:0] i_test_crc_last,
    input     wire        [31:0] i_test_crc_first,
    input     wire        [31:0] i_test_bs,
    input     wire        [ 5:0] i_test_log_count,
    output    logic       [ 4:0] o_test_log_rd_addr,
    input     wire        [31:0] i_test_log_rd_data,

    // GET_PINS words (pod_core pin sampler): levels w0-w2, activity w3-w5
    input  wire  [31:0] i_pins_w0,
    input  wire  [31:0] i_pins_w1,
    input  wire  [31:0] i_pins_w2,
    input  wire  [31:0] i_pins_w3,
    input  wire  [31:0] i_pins_w4,
    input  wire  [31:0] i_pins_w5,
    output logic        o_pins_snap, // the GET_PINS words are captured on this clock

    // SET_IDLE / SIG_CONFIG: payload words 0-2, applied on the set pulses
    output msg_data_t o_cfg_w0,
    output msg_data_t o_cfg_w1,
    output msg_data_t o_cfg_w2,

    // idle behaviours (pod_idle)
    output logic        o_idle_set,
    input  wire  [31:0] i_idle_w0,
    input  wire  [31:0] i_idle_w1,
    input  wire  [31:0] i_idle_w2,
    input  wire  [31:0] i_idle_w3,

    // signature analysis (pod_sig)
    output logic        o_sig_set,
    input  wire  [31:0] i_sig_w0,
    input  wire  [31:0] i_sig_w1,
    input  wire  [31:0] i_sig_w2,
    input  wire  [31:0] i_sig_w3,

    // pin short test (pin_test)
    output logic        o_pt_start,
    input  wire         i_pt_done,
    input  wire         i_pt_aborted,
    input  wire  [31:0] i_pt_w0,
    input  wire  [31:0] i_pt_w1,
    input  wire  [31:0] i_pt_w2,
    input  wire  [31:0] i_pt_w3,
    input  wire         i_bus_busy,    // z80_bus has a cycle in flight

    // RUN mode (run_ctl)
    output logic             o_run_pulse_reset,  // SET_MODE w0 bit 8
    output logic             o_run_out0_cmos,    // SET_MODE w0 bit 9
    input  wire              i_run_busy,         // run_ctl not idle (still leaving RUN)
    input  wire  [7:0][31:0] i_run_w,            // GET_RUN_STATUS words
    input  wire  [6:0][31:0] i_regs_w,           // GET_CPU_REGS words

    // field update: pulse once the FW_ENTER_UPDATER response is sent (reconfig_ctl, image 0)
    output logic o_enter_updater,

    output logic      o_active,  // a command is in progress (holds off the idle behaviours)
    output pod_mode_t o_mode
);

    localparam int lpAW = pPAYLOAD_ADDR_WIDTH;
    localparam logic [31:0] lpNCO_STEP_4MHZ = 32'h1062_4DD3;
    localparam logic [23:0] lpLOSS_TIMEOUT_DEF = 24'd1250;  // 10 us at 125 MHz
    localparam logic [15:0] lpMAX_WAITS_DEF = 16'd1024;

    typedef enum logic [3:0] {
        S_IDLE,
        S_FETCH,
        S_DECODE,
        S_EXEC,
        S_BUS,
        S_COPY,
        S_RSP,
        S_STOPWAIT,
        S_SEND,
        S_WAIT,
        S_PT
    } state_t;
    state_t               state;

    // ────────────────────────────────────────────────
    // Command fetch
    // ────────────────────────────────────────────────
    header_t              hdr;
    msg_data_t            p0;
    msg_data_t            p1;
    msg_data_t            p2;
    msg_data_t            p3;
    msg_data_t            p4;
    logic      [     2:0] fcnt;
    logic      [lpAW-1:0] rd_addr;
    logic      [     7:0] code;
    logic      [     7:0] len;

    assign code               = hdr.cmd_rsp;
    assign len                = hdr.payload_length;
    assign o_cmd_rd_addr      = rd_addr;
    assign o_test_log_rd_addr = rd_addr[4:0];
    assign o_cfg_w0           = p0;
    assign o_cfg_w1           = p1;
    assign o_cfg_w2           = p2;
    assign o_active           = (state != S_IDLE);

    // ────────────────────────────────────────────────
    // Decode (valid in S_DECODE)
    // ────────────────────────────────────────────────
    logic      [ 1:0] space;
    logic      [16:0] n_req;  // byte count: 16 bits (READ/WRITE) or 17 (FILL, loops)
    logic             cnt17;
    logic             known;  // implemented in this firmware
    logic             is_bus;  // runs bus cycles in the foreground
    logic             is_test;  // starts a background test / loop
    logic             uses_ba;  // word 0 is a bus address word, word 1 a count
    logic             ba_write;  // writes: M1 space not allowed
    logic             is_set;  // SET_* with a parameter check
    logic      [ 7:0] exp_len;  // fixed payload length (ECHO: any)
    logic             any_len;
    logic      [ 7:0] d_rsp_len;  // response payload words on success
    logic             d_err;
    err_code_t        d_err_code;
    logic      [ 7:0] d_err_detail;
    logic      [ 7:0] wr_len;  // WRITE: 2 + ceil(n/4)
    logic             len_bad;  // payload length wrong
    logic
        c_set_mode,
        c_set_idle,
        c_sig_cfg,
        c_range,
        c_ram_test,
        c_write,
        c_fw_enter,
        c_fw_other;  // registered code compares
    // decode table outputs before their registers
    logic t_known, t_is_bus, t_is_test, t_uses_ba, t_ba_write, t_is_set, t_any_len;
    logic [7:0] t_exp_len, t_d_rsp_len;

    assign space = p0[17:16];
    logic is_pt;  // pin short test
    assign cnt17  = (code == CMD_FILL) || (code == CMD_READ_LOOP) || (code == CMD_WRITE_LOOP);
    assign n_req  = cnt17 ? p1[16:0] : {1'b0, p1[15:0]};
    assign wr_len = 8'(32'd2 + ((32'(p1[15:0]) + 32'd3) >> 2));

    // SET_MODE: mode 0-2, options in bits 9:8, other bits 0
    logic mode_bad;
    assign mode_bad = (p0[3:0] > MODE_STOP) || (p0[7:4] != '0) || (p0[31:10] != '0);

    // count out of range: 1..128 (READ/WRITE) or 1..65536 (FILL, loops)
    logic count_bad;
    assign count_bad = (n_req == '0) ||
        (cnt17 ? (p1[31:17] != '0 || n_req > 17'h1_0000) : (n_req > 17'(pMAX_RW_BYTES)));

    // Checks on p1 registered ahead of S_DECODE (timing): p1 is loaded at fetch count 2, three
    // clocks before S_DECODE reads these, and the header (code, len) is stable since S_IDLE.
    // p2 (fetch count 3) likewise, two clocks ahead.
    // end < base and end - start + 1 each take two of those clocks.
    logic count_bad_q, end_lt_base_q, wr_len_bad_q, p2_hi_q;
    logic elb_lt_hi, elb_eq_hi, elb_lt_lo;
    logic [16:0] range_diff_q;  // end - start
    logic [16:0] range_cnt_q;  // RAM_TEST / ROM_CRC: end - start + 1
    always_ff @(posedge i_clk) begin
        count_bad_q   <= count_bad;
        elb_lt_hi     <= p1[15:8] < p0[15:8];
        elb_eq_hi     <= p1[15:8] == p0[15:8];
        elb_lt_lo     <= p1[7:0] < p0[7:0];
        end_lt_base_q <= elb_lt_hi || (elb_eq_hi && elb_lt_lo);
        range_diff_q  <= 17'(p1[15:0]) - 17'(p0[15:0]);
        range_cnt_q   <= range_diff_q + 17'd1;
        wr_len_bad_q  <= len != wr_len;
        p2_hi_q       <= p2[31:4] != '0;
    end

    always_comb begin
        t_known     = 1'b1;
        t_is_bus    = 1'b0;
        t_is_test   = 1'b0;
        t_uses_ba   = 1'b0;
        t_ba_write  = 1'b0;
        t_is_set    = 1'b0;
        t_any_len   = 1'b0;
        t_exp_len   = 8'd0;
        t_d_rsp_len = 8'd0;
        case (code)
            CMD_GET_STATUS: t_d_rsp_len = 8'd4;
            CMD_GET_MODE: t_d_rsp_len = 8'd1;
            CMD_SET_MODE: begin
                t_exp_len   = 8'd1;
                t_d_rsp_len = 8'd1;
                t_is_set    = 1'b1;
            end
            CMD_GET_CLOCK: t_d_rsp_len = 8'd7;
            CMD_GET_CLOCK_CFG: t_d_rsp_len = 8'd3;
            CMD_SET_CLOCK_CFG: begin
                t_exp_len = 8'd3;
                t_is_set  = 1'b1;
            end
            CMD_GET_IDLE: t_d_rsp_len = 8'd4;
            CMD_SET_IDLE: t_exp_len = 8'd3;
            CMD_GET_PINS: t_d_rsp_len = 8'd6;
            CMD_GET_BUS: t_d_rsp_len = 8'd1;
            CMD_SET_BUS: t_exp_len = 8'd1;
            CMD_READ: begin
                t_exp_len   = 8'd2;
                t_is_bus    = 1'b1;
                t_uses_ba   = 1'b1;
                t_d_rsp_len = 8'(32'd1 + ((32'(p1[15:0]) + 32'd3) >> 2));
            end
            CMD_WRITE: begin
                t_exp_len   = 8'd2;  // minimum; exact length checked below
                t_is_bus    = 1'b1;
                t_uses_ba   = 1'b1;
                t_ba_write  = 1'b1;
                t_d_rsp_len = 8'd1;
            end
            CMD_FILL: begin
                t_exp_len   = 8'd3;
                t_is_bus    = 1'b1;
                t_uses_ba   = 1'b1;
                t_ba_write  = 1'b1;
                t_d_rsp_len = 8'd1;
            end
            CMD_RAM_TEST: begin
                t_exp_len = 8'd5;
                t_is_test = 1'b1;
            end
            CMD_ROM_CRC: begin
                t_exp_len = 8'd3;
                t_is_test = 1'b1;
            end
            CMD_READ_LOOP: begin
                t_exp_len = 8'd3;
                t_is_test = 1'b1;
                t_uses_ba = 1'b1;
            end
            CMD_WRITE_LOOP: begin
                t_exp_len  = 8'd4;
                t_is_test  = 1'b1;
                t_uses_ba  = 1'b1;
                t_ba_write = 1'b1;
            end
            CMD_GET_TEST_STATUS: t_d_rsp_len = 8'd8;
            CMD_STOP_TEST: t_d_rsp_len = 8'd8;
            CMD_GET_TEST_ERRORS: t_d_rsp_len = 8'(i_test_log_count);
            CMD_PIN_SHORT_TEST: t_d_rsp_len = 8'd4;
            CMD_SIG_CONFIG: t_exp_len = 8'd3;
            CMD_GET_SIGNATURE: t_d_rsp_len = 8'd4;
            CMD_GET_RUN_STATUS: t_d_rsp_len = 8'd8;
            CMD_GET_CPU_REGS: t_d_rsp_len = 8'd7;
            CMD_FW_ENTER_UPDATER: begin
            end
            CMD_FW_INFO, CMD_FW_ERASE, CMD_FW_WRITE, CMD_FW_READ, CMD_FW_CRC, CMD_FW_COMMIT,
                CMD_FW_BOOT:
            t_any_len = 1'b1;  // updater only: WRONG_MODE
            CMD_ECHO: begin
                t_any_len   = 1'b1;
                t_d_rsp_len = len;
            end
            default: t_known = 1'b0;
        endcase

    end

    // The table above depends only on the header and p1, which are stable for several clocks
    // before S_DECODE (header since S_IDLE, p1 three clocks ahead), so it is registered (timing).
    // GET_TEST_ERRORS' length may be one clock old; it only decides how many entries are copied.
    always_ff @(posedge i_clk) begin
        known      <= t_known;
        is_bus     <= t_is_bus;
        is_test    <= t_is_test;
        uses_ba    <= t_uses_ba;
        ba_write   <= t_ba_write;
        is_set     <= t_is_set;
        d_rsp_len  <= t_d_rsp_len;
        len_bad    <= !t_any_len && (code == CMD_WRITE ? (len < t_exp_len) : (len != t_exp_len));
        is_pt      <= code == CMD_PIN_SHORT_TEST;
        c_set_mode <= code == CMD_SET_MODE;
        c_set_idle <= code == CMD_SET_IDLE;
        c_sig_cfg  <= code == CMD_SIG_CONFIG;
        c_range    <= (code == CMD_RAM_TEST) || (code == CMD_ROM_CRC);
        c_ram_test <= code == CMD_RAM_TEST;
        c_write    <= code == CMD_WRITE;
        c_fw_enter <= code == CMD_FW_ENTER_UPDATER;
        c_fw_other <= (code > CMD_FW_ENTER_UPDATER) && (code <= CMD_FW_BOOT);
    end

    always_comb begin
        d_err        = 1'b0;
        d_err_code   = ERR_UNKNOWN_CMD;
        d_err_detail = 8'd0;
        if (!known) begin
            d_err      = 1'b1;
            d_err_code = ERR_UNKNOWN_CMD;
        end else if (c_fw_other) begin
            d_err      = 1'b1;  // the updater's commands
            d_err_code = ERR_WRONG_MODE;
        end else if (c_fw_enter && !pHAS_UPDATER) begin
            d_err      = 1'b1;
            d_err_code = ERR_NOT_IMPL;
        end else if (len_bad) begin
            d_err      = 1'b1;
            d_err_code = ERR_BAD_LENGTH;
        end else if (c_fw_enter && o_mode != MODE_TEST) begin
            d_err      = 1'b1;
            d_err_code = ERR_WRONG_MODE;
        end else if (c_fw_enter && (i_test_busy || i_run_busy)) begin
            d_err      = 1'b1;
            d_err_code = ERR_BUSY;
        end else if ((is_bus || is_test || is_pt) && (o_mode != MODE_TEST)) begin
            d_err      = 1'b1;
            d_err_code = ERR_WRONG_MODE;
        end else if ((is_bus || is_test || is_pt || c_set_mode) && i_test_busy) begin
            d_err      = 1'b1;
            d_err_code = ERR_BUSY;
        end else if ((is_bus || is_test || is_pt) && i_run_busy) begin
            d_err      = 1'b1;  // still leaving RUN
            d_err_code = ERR_BUSY;
        end else if (is_pt && !i_tgt_pwr_ok) begin
            d_err      = 1'b1;
            d_err_code = ERR_NO_POWER;
        end else if (c_set_idle && p0[9]) begin
            d_err        = 1'b1;  // watchdog space: memory or I/O only
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd0;
        end else if (c_sig_cfg && p2_hi_q) begin
            d_err        = 1'b1;  // sample delay 0..15
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd2;
        end else if (uses_ba && ((space == 2'd3) || (ba_write && space == SPACE_M1))) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd0;
        end else if (uses_ba && count_bad_q) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd1;
        end else if (c_range && end_lt_base_q) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd1;
        end else if (c_ram_test && p2[2:0] == '0) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd2;
        end else if (c_write && wr_len_bad_q) begin
            d_err      = 1'b1;
            d_err_code = ERR_BAD_LENGTH;
        end else if (is_set && (c_set_mode ? mode_bad : (p0[1:0] == 2'd3))) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd0;
        end else if (c_set_mode && p0[3:0] == MODE_RUN && !i_tgt_pwr_ok) begin
            d_err      = 1'b1;
            d_err_code = ERR_NO_POWER;
        end
    end

    // ────────────────────────────────────────────────
    // Bus command execution
    // ────────────────────────────────────────────────
    logic             enter_pend;  // FW_ENTER_UPDATER accepted: reconfigure once answered
    logic      [ 7:0] cur_code;
    logic      [16:0] n_bytes;
    logic             dq_is_bus;  // registered decode: bus command
    logic      [16:0] left;  // bus cycles still to complete
    logic             last_one;  // the next completion is the last
    logic      [16:0] issued;
    logic      [16:0] iss_left;  // bus requests still to issue
    logic             iss_more;  // iss_left != 0, registered (timing)
    logic      [16:0] done_cnt;
    logic      [15:0] base_addr;
    logic      [ 1:0] bus_space;
    logic             fixed;
    logic      [ 7:0] fill_val;
    logic             rd_ok;  // i_cmd_rd_data holds the word for `issued`
    logic             bs_wto;
    logic             bs_lost;
    logic             bs_int;
    logic      [15:0] bs_waits;
    logic      [16:0] waits_sum;
    msg_data_t        acc;  // READ: bytes of the current response word
    msg_data_t        acc_next;
    logic             is_read;

    assign is_read = (cur_code == CMD_READ);
    assign o_bus_req_valid = (state == S_BUS) && iss_more &&
        (is_read || rd_ok || cur_code == CMD_FILL);
    assign o_bus_req_addr = fixed ? base_addr : base_addr + issued[15:0];
    assign o_bus_req_wdata = (cur_code == CMD_FILL) ? fill_val : i_cmd_rd_data[issued[1:0]*8+:8];
    assign waits_sum = {1'b0, bs_waits} + {1'b0, i_bus_waits};

    always_comb begin
        case (bus_space)
            SPACE_IO: o_bus_req_op = is_read ? BUS_IO_RD : BUS_IO_WR;
            SPACE_M1: o_bus_req_op = BUS_M1;
            default:  o_bus_req_op = is_read ? BUS_MEM_RD : BUS_MEM_WR;
        endcase
        acc_next                     = acc;
        acc_next[done_cnt[1:0]*8+:8] = i_bus_rdata;
    end

    // ────────────────────────────────────────────────
    // Response words
    // ────────────────────────────────────────────────
    logic      [7:0] rsp_len;
    logic      [7:0] wr_n;  // words to write in S_RSP
    logic      [7:0] widx;
    logic            rsp_err;
    err_code_t       err_code;
    logic      [7:0] err_detail;
    msg_data_t       rsp_word;

    // response layout, decoded once in S_DECODE (keeps the word mux shallow)
    typedef enum logic [3:0] {
        R_BS,         // bus status word (READ / WRITE / FILL)
        R_ERR,
        R_STATUS,
        R_MODE,
        R_CLOCK,
        R_CLOCK_CFG,
        R_BUS,
        R_TEST,
        R_IDLE,
        R_PINS,
        R_PT,
        R_SIG,
        R_RUN,
        R_REGS
    } rsel_t;
    rsel_t           rsel;
    rsel_t           d_rsel;
    rsel_t           t_rsel;  // response layout of a successful command
    rsel_t           rsel_ok;
    logic      [2:0] wi;  // word index within the response (all mux responses are <= 8 words)
    logic            wq_v;  // registered response word waiting to be written
    logic      [7:0] wq_addr;
    msg_data_t       wq_data;

    assign wi          = widx[2:0];

    // GET_IDLE / GET_PINS / PIN_SHORT_TEST / GET_SIGNATURE words, loaded every clock until S_RSP
    // starts and then held (keeps the per-word mux in S_RSP narrow). GET_PINS goes S_EXEC -> S_RSP,
    // so its words are last loaded in S_EXEC: o_pins_snap marks that clock, and pod_core restarts
    // the pin activity there.
    assign o_pins_snap = (state == S_EXEC) && (rsel == R_PINS);

    msg_data_t ext_w[8];
    always_ff @(posedge i_clk) begin
        if (state != S_RSP) begin
            case (rsel)
                R_IDLE: begin
                    ext_w[0] <= i_idle_w0;
                    ext_w[1] <= i_idle_w1;
                    ext_w[2] <= i_idle_w2;
                    ext_w[3] <= i_idle_w3;
                end
                R_PINS: begin
                    ext_w[0] <= i_pins_w0;
                    ext_w[1] <= i_pins_w1;
                    ext_w[2] <= i_pins_w2;
                    ext_w[3] <= i_pins_w3;
                    ext_w[4] <= i_pins_w4;
                    ext_w[5] <= i_pins_w5;
                    ext_w[6] <= '0;
                    ext_w[7] <= '0;
                end
                R_PT: begin
                    ext_w[0] <= i_pt_w0;
                    ext_w[1] <= i_pt_w1;
                    ext_w[2] <= i_pt_w2;
                    ext_w[3] <= i_pt_w3;
                end
                R_RUN: begin
                    for (int i = 0; i < 8; i++) begin
                        ext_w[i] <= i_run_w[i];
                    end
                end
                R_REGS: begin
                    for (int i = 0; i < 7; i++) begin
                        ext_w[i] <= i_regs_w[i];
                    end
                    ext_w[7] <= '0;
                end
                default: begin
                    ext_w[0] <= i_sig_w0;
                    ext_w[1] <= i_sig_w1;
                    ext_w[2] <= i_sig_w2;
                    ext_w[3] <= i_sig_w3;
                end
            endcase
        end
    end

    always_comb begin
        case (code)
            CMD_GET_STATUS:                     t_rsel = R_STATUS;
            CMD_GET_MODE, CMD_SET_MODE:         t_rsel = R_MODE;
            CMD_GET_CLOCK:                      t_rsel = R_CLOCK;
            CMD_GET_CLOCK_CFG:                  t_rsel = R_CLOCK_CFG;
            CMD_GET_BUS:                        t_rsel = R_BUS;
            CMD_GET_TEST_STATUS, CMD_STOP_TEST: t_rsel = R_TEST;
            CMD_GET_IDLE:                       t_rsel = R_IDLE;
            CMD_GET_PINS:                       t_rsel = R_PINS;
            CMD_PIN_SHORT_TEST:                 t_rsel = R_PT;
            CMD_GET_SIGNATURE:                  t_rsel = R_SIG;
            CMD_GET_RUN_STATUS:                 t_rsel = R_RUN;
            CMD_GET_CPU_REGS:                   t_rsel = R_REGS;
            default:                            t_rsel = R_BS;
        endcase
    end

    always_ff @(posedge i_clk) begin
        rsel_ok <= t_rsel;  // registered like the decode table above (timing)
    end
    assign d_rsel = d_err ? R_ERR : rsel_ok;

    always_comb begin
        rsp_word = '0;
        case (rsel)
            R_ERR: rsp_word = {16'd0, err_detail, 8'(err_code)};
            R_STATUS: begin
                case (wi)
                    3'd0:
                    rsp_word = {
                        i_fw_version[7:0], i_fw_version[15:8], i_fw_version[23:16], pPOD_TYPE_Z80
                    };
                    3'd1: rsp_word = i_git_hash;
                    3'd2:
                    rsp_word = {
                        i_tgt_mv,
                        4'd0,
                        i_tgt_pwr_ok,
                        i_test_busy,
                        i_src_internal,
                        i_tgt_present,
                        4'd0,
                        4'(o_mode)
                    };
                    default:
                    rsp_word = {8'd0, i_rsp_error_count, i_cmd_error_count, i_rx_error_count};
                endcase
            end
            R_MODE: rsp_word = {28'd0, 4'(o_mode)};
            R_CLOCK: begin
                case (wi)
                    3'd0:
                    rsp_word = {
                        i_glitch_count,
                        i_loss_count,
                        5'd0,
                        i_src_internal,
                        i_meas_valid,
                        i_tgt_present
                    };
                    3'd1: rsp_word = {8'd0, i_period_avg};
                    3'd2: rsp_word = {8'd0, i_high_avg};
                    3'd3: rsp_word = {8'd0, i_low_avg};
                    3'd4: rsp_word = {8'd0, i_period_min};
                    3'd5: rsp_word = {8'd0, i_period_max};
                    default: rsp_word = 32'(pCLK_HZ);
                endcase
            end
            R_CLOCK_CFG: begin
                case (wi)
                    3'd0:    rsp_word = {30'd0, 2'(o_clk_src)};
                    3'd1:    rsp_word = o_nco_step;
                    default: rsp_word = {8'd0, o_loss_timeout};
                endcase
            end
            R_BUS: rsp_word = {8'd0, o_ireg, o_max_waits};
            R_TEST: begin
                case (wi)
                    3'd0:
                    rsp_word = {
                        24'd0,
                        i_test_crc_changed,
                        i_test_err_stopped,
                        i_test_done,
                        i_test_busy,
                        4'(i_test_kind)
                    };
                    3'd1: rsp_word = i_test_passes;
                    3'd2: rsp_word = i_test_err_count;
                    3'd3: rsp_word = i_test_first_err;
                    3'd4: rsp_word = i_test_last_err;
                    3'd5: rsp_word = i_test_crc_last;
                    3'd6: rsp_word = i_test_crc_first;
                    default: rsp_word = i_test_bs;
                endcase
            end
            R_IDLE, R_PINS, R_PT, R_SIG, R_RUN, R_REGS: rsp_word = ext_w[wi];
            default: rsp_word = {bs_waits, 13'd0, bs_int, bs_lost, bs_wto};  // R_BS
        endcase
    end

    // ────────────────────────────────────────────────
    // Main FSM
    // ────────────────────────────────────────────────
    logic [6:0] cidx;  // ECHO / GET_TEST_ERRORS copy index
    logic       is_test_cmd;

    assign is_test_cmd = (code == CMD_RAM_TEST) || (code == CMD_ROM_CRC) ||
        (code == CMD_READ_LOOP) || (code == CMD_WRITE_LOOP);

    // commands whose success response has no payload
    logic no_payload;
    assign no_payload = (code == CMD_SET_CLOCK_CFG) || (code == CMD_SET_BUS) ||
        (code == CMD_SET_IDLE) || (code == CMD_SIG_CONFIG) || (code == CMD_FW_ENTER_UPDATER) ||
        is_test_cmd;

    logic pt_go;  // pin test started
    // S_EXEC's next state, decoded in S_DECODE (timing)
    logic dq_copy, dq_stop, dq_pt, dq_no_payload;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state              <= S_IDLE;
            hdr                <= '0;
            p0                 <= '0;
            p1                 <= '0;
            p2                 <= '0;
            p3                 <= '0;
            p4                 <= '0;
            fcnt               <= '0;
            rd_addr            <= '0;
            cur_code           <= '0;
            n_bytes            <= '0;
            dq_is_bus          <= 1'b0;
            dq_copy            <= 1'b0;
            dq_stop            <= 1'b0;
            dq_pt              <= 1'b0;
            dq_no_payload      <= 1'b0;
            left               <= '0;
            last_one           <= 1'b0;
            issued             <= '0;
            iss_left           <= '0;
            iss_more           <= 1'b0;
            done_cnt           <= '0;
            base_addr          <= '0;
            bus_space          <= '0;
            fixed              <= 1'b0;
            fill_val           <= '0;
            rd_ok              <= 1'b0;
            bs_wto             <= 1'b0;
            bs_lost            <= 1'b0;
            bs_int             <= 1'b0;
            bs_waits           <= '0;
            acc                <= '0;
            rsp_len            <= '0;
            wr_n               <= '0;
            widx               <= '0;
            rsp_err            <= 1'b0;
            rsel               <= R_BS;
            wq_v               <= 1'b0;
            wq_addr            <= '0;
            wq_data            <= '0;
            err_code           <= ERR_UNKNOWN_CMD;
            err_detail         <= '0;
            cidx               <= '0;
            pt_go              <= 1'b0;
            o_idle_set         <= 1'b0;
            o_sig_set          <= 1'b0;
            o_pt_start         <= 1'b0;
            o_enter_updater    <= 1'b0;
            enter_pend         <= 1'b0;
            o_cmd_complete     <= 1'b0;
            o_rsp_wr_en        <= 1'b0;
            o_rsp_wr_addr      <= '0;
            o_rsp_wr_data      <= '0;
            o_rsp_hdr          <= '0;
            o_rsp_ready        <= 1'b0;
            o_clk_src          <= CLK_SRC_AUTO;
            o_nco_step         <= lpNCO_STEP_4MHZ;
            o_loss_timeout     <= lpLOSS_TIMEOUT_DEF;
            o_clk_clear        <= 1'b0;
            o_max_waits        <= lpMAX_WAITS_DEF;
            o_ireg             <= '0;
            o_mode             <= MODE_TEST;
            o_run_pulse_reset  <= 1'b0;
            o_run_out0_cmos    <= 1'b0;
            o_test_start       <= 1'b0;
            o_test_kind        <= TEST_NONE;
            o_test_base        <= '0;
            o_test_count       <= '0;
            o_test_space       <= '0;
            o_test_fixed       <= 1'b0;
            o_test_passes      <= '0;
            o_test_ram_tests   <= '0;
            o_test_stop_on_err <= 1'b0;
            o_test_seed        <= '0;
            o_test_wvalue      <= '0;
            o_test_walt        <= 1'b0;
            o_test_stop        <= 1'b0;
        end else begin
            o_cmd_complete  <= 1'b0;
            o_rsp_wr_en     <= 1'b0;
            o_rsp_ready     <= 1'b0;
            o_clk_clear     <= 1'b0;
            o_test_start    <= 1'b0;
            o_test_stop     <= 1'b0;
            o_idle_set      <= 1'b0;
            o_sig_set       <= 1'b0;
            o_pt_start      <= 1'b0;
            o_enter_updater <= 1'b0;
            if (wq_v) begin
                o_rsp_wr_en   <= 1'b1;
                o_rsp_wr_addr <= lpAW'(wq_addr);
                o_rsp_wr_data <= wq_data;
            end

            case (state)
                S_IDLE: begin
                    rd_addr <= '0;
                    fcnt    <= '0;
                    if (i_cmd_valid) begin
                        hdr   <= i_cmd_hdr;
                        state <= S_FETCH;
                    end
                end

                S_FETCH: begin
                    // word k is requested with rd_addr = k and captured two cycles later
                    rd_addr <= rd_addr + 1'b1;
                    fcnt    <= fcnt + 1'b1;
                    case (fcnt)
                        3'd1: p0 <= i_cmd_rd_data;
                        3'd2: p1 <= i_cmd_rd_data;
                        3'd3: p2 <= i_cmd_rd_data;
                        3'd4: p3 <= i_cmd_rd_data;
                        3'd5: begin
                            p4    <= i_cmd_rd_data;
                            state <= S_DECODE;
                        end
                        default: begin
                        end
                    endcase
                end

                S_DECODE: begin
                    // register the decode result; act on it in S_EXEC (timing)
                    cur_code      <= code;
                    rsp_err       <= d_err;
                    rsel          <= d_rsel;
                    err_code      <= d_err_code;
                    err_detail    <= d_err_detail;
                    rsp_len       <= d_err ? 8'd1 : d_rsp_len;
                    dq_is_bus     <= is_bus;
                    dq_copy       <= (code == CMD_ECHO) || (code == CMD_GET_TEST_ERRORS);
                    dq_stop       <= code == CMD_STOP_TEST;
                    dq_pt         <= is_pt;
                    dq_no_payload <= no_payload;
                    n_bytes       <= n_req;
                    bus_space     <= space;
                    widx          <= '0;
                    state         <= S_EXEC;
                end

                S_EXEC: begin
                    wr_n <= dq_is_bus ? 8'd1 : rsp_len;  // words written in S_RSP
                    if (rsp_err) begin
                        state <= S_RSP;
                    end else begin
                        case (code)
                            CMD_SET_MODE: begin
                                o_mode            <= pod_mode_t'(p0[3:0]);
                                o_run_pulse_reset <= p0[8];
                                o_run_out0_cmos   <= p0[9];
                            end
                            CMD_SET_CLOCK_CFG: begin
                                o_clk_src      <= clk_src_t'(p0[1:0]);
                                o_clk_clear    <= p0[8];
                                o_nco_step     <= p1;
                                o_loss_timeout <= p2[23:0];
                            end
                            CMD_SET_BUS: begin
                                o_max_waits <= p0[15:0];
                                o_ireg      <= p0[23:16];
                            end
                            CMD_RAM_TEST, CMD_ROM_CRC, CMD_READ_LOOP, CMD_WRITE_LOOP: begin
                                o_test_start       <= 1'b1;
                                o_test_base        <= p0[15:0];
                                o_test_ram_tests   <= p2[2:0];
                                o_test_stop_on_err <= p2[8];
                                o_test_seed        <= p4;
                                o_test_wvalue      <= p3[7:0];
                                o_test_walt        <= p3[8];
                                if (code == CMD_RAM_TEST || code == CMD_ROM_CRC) begin
                                    // range start..end in memory
                                    o_test_count <= range_cnt_q;
                                    o_test_space <= SPACE_MEM;
                                    o_test_fixed <= 1'b0;
                                    o_test_passes <= (code == CMD_RAM_TEST) ? p3[15:0] : p2[15:0];
                                    o_test_kind <= (code == CMD_RAM_TEST) ? TEST_RAM : TEST_ROM_CRC;
                                end else begin
                                    o_test_count <= n_bytes;
                                    o_test_space <= bus_space;
                                    o_test_fixed <= p0[20];
                                    o_test_passes <= p2[15:0];
                                    o_test_kind <= (code == CMD_READ_LOOP) ? TEST_READ_LOOP :
                                        TEST_WRITE_LOOP;
                                end
                            end
                            CMD_STOP_TEST:        o_test_stop <= 1'b1;
                            CMD_FW_ENTER_UPDATER: enter_pend <= 1'b1;
                            CMD_SET_IDLE:         o_idle_set <= 1'b1;
                            CMD_SIG_CONFIG:       o_sig_set <= 1'b1;
                            default: begin
                            end
                        endcase
                        if (dq_is_bus) begin
                            issued    <= '0;
                            iss_left  <= n_bytes;
                            iss_more  <= 1'b1;  // n_bytes >= 1 (count check)
                            done_cnt  <= '0;
                            left      <= n_bytes;
                            last_one  <= (n_bytes == 17'd1);
                            base_addr <= p0[15:0];
                            fixed     <= p0[20];
                            fill_val  <= p2[7:0];
                            bs_wto    <= 1'b0;
                            bs_lost   <= 1'b0;
                            bs_int    <= 1'b0;
                            bs_waits  <= '0;
                            acc       <= '0;
                            rd_addr   <= lpAW'(2);  // WRITE data starts at payload word 2
                            rd_ok     <= 1'b0;
                            state     <= S_BUS;
                        end else if (dq_copy) begin
                            rd_addr <= '0;
                            cidx    <= '0;
                            state   <= S_COPY;
                        end else if (dq_stop) begin
                            state <= S_STOPWAIT;
                        end else if (dq_pt) begin
                            pt_go <= 1'b0;
                            state <= S_PT;
                        end else if (dq_no_payload) begin
                            state <= S_SEND;  // no response payload
                        end else begin
                            state <= S_RSP;
                        end
                    end
                end

                S_BUS: begin
                    rd_ok <= 1'b1;
                    if (o_bus_req_valid && i_bus_req_ready) begin
                        issued   <= issued + 1'b1;
                        iss_left <= iss_left - 1'b1;
                        iss_more <= iss_left != 17'd1;
                        rd_addr  <= lpAW'(17'd2 + ((issued + 17'd1) >> 2));
                        rd_ok    <= 1'b0;  // new word: valid two cycles after the address
                    end
                    if (i_bus_done) begin
                        done_cnt <= done_cnt + 1'b1;
                        left     <= left - 1'b1;
                        last_one <= (left == 17'd2);
                        bs_wto   <= bs_wto | i_bus_wait_timeout;
                        bs_lost  <= bs_lost | i_bus_clk_lost;
                        bs_int   <= bs_int | i_src_internal;
                        bs_waits <= waits_sum[16] ? 16'hFFFF : waits_sum[15:0];
                        if (is_read) begin
                            acc <= acc_next;
                            if (done_cnt[1:0] == 2'd3 || last_one) begin
                                o_rsp_wr_en   <= 1'b1;
                                o_rsp_wr_addr <= lpAW'(17'd1 + (done_cnt >> 2));
                                o_rsp_wr_data <= acc_next;
                                acc           <= '0;
                            end
                        end
                        if (last_one) begin
                            state <= S_RSP;
                        end
                    end
                end

                S_COPY: begin
                    // ECHO: word k is read with rd_addr = k and written one cycle later
                    rd_addr <= lpAW'(cidx + 1'b1);
                    cidx    <= cidx + 1'b1;
                    if (cidx != '0) begin
                        o_rsp_wr_en <= 1'b1;
                        o_rsp_wr_addr <= lpAW'(cidx - 1'b1);
                        o_rsp_wr_data <= (cur_code == CMD_GET_TEST_ERRORS) ? i_test_log_rd_data :
                            i_cmd_rd_data;
                    end
                    if (cidx == 7'(rsp_len)) begin
                        state <= S_SEND;
                    end
                end

                S_STOPWAIT: begin
                    // the stop pulse went out on entry; report once the test has wound down
                    if (!i_test_busy && !o_test_stop) begin
                        state <= S_RSP;
                    end
                end

                S_PT: begin
                    // start once the bus is idle (an idle-behaviour cycle may still be running)
                    if (!pt_go && !i_bus_busy) begin
                        o_pt_start <= 1'b1;
                        pt_go      <= 1'b1;
                    end
                    if (i_pt_done) begin
                        if (i_pt_aborted) begin
                            rsp_err    <= 1'b1;  // target power lost during the test
                            rsel       <= R_ERR;
                            err_code   <= ERR_NO_POWER;
                            err_detail <= 8'd0;
                            rsp_len    <= 8'd1;
                            wr_n       <= 8'd1;
                        end
                        state <= S_RSP;
                    end
                end

                S_RSP: begin
                    // word widx is muxed into wq_*, written to the response RAM one cycle later
                    if (widx != wr_n) begin
                        wq_v    <= 1'b1;
                        wq_addr <= widx;
                        wq_data <= rsp_word;
                        widx    <= widx + 1'b1;
                    end else begin
                        wq_v  <= 1'b0;
                        state <= S_SEND;
                    end
                end

                S_SEND: begin
                    o_rsp_hdr.marker         <= pHEADER_MARKER_VALID;
                    o_rsp_hdr.payload_length <= rsp_len;
                    o_rsp_hdr.tag            <= hdr.tag;
                    o_rsp_hdr.cmd_rsp        <= rsp_err ? (cur_code | pRSP_ERROR_FLAG) : cur_code;
                    o_rsp_ready              <= 1'b1;
                    o_cmd_complete           <= 1'b1;
                    state                    <= S_WAIT;
                end

                default: begin  // S_WAIT
                    if (i_rsp_sent) begin
                        o_enter_updater <= enter_pend;
                        enter_pend      <= 1'b0;
                        state           <= S_IDLE;
                    end
                end
            endcase
        end
    end

endmodule

`default_nettype wire
