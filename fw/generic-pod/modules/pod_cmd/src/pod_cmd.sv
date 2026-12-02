`timescale 1ns / 1ps
`default_nettype none

// Command dispatcher: executes the v0.1 command set (docs/pod-commands.md) received through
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
    parameter int pCLK_HZ = 125_000_000
) (
    input wire i_clk,
    input wire i_rst_n,

    // identity
    input wire [23:0] i_fw_version,  // {major, minor, patch}
    input wire [31:0] i_git_hash,    // [31:4] short hash, [3:0] 0 clean / F dirty

    // command (pod_protocol)
    input  wire                                 i_cmd_valid,
    input  header_t                             i_cmd_hdr,
    output logic                                o_cmd_complete,
    output logic      [pPAYLOAD_ADDR_WIDTH-1:0] o_cmd_rd_addr,
    input  msg_data_t                           i_cmd_rd_data,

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
        S_SEND,
        S_WAIT
    } state_t;
    state_t               state;

    // ────────────────────────────────────────────────
    // Command fetch
    // ────────────────────────────────────────────────
    header_t              hdr;
    msg_data_t            p0;
    msg_data_t            p1;
    msg_data_t            p2;
    logic      [     1:0] fcnt;
    logic      [lpAW-1:0] rd_addr;
    logic      [     7:0] code;
    logic      [     7:0] len;

    assign code          = hdr.cmd_rsp;
    assign len           = hdr.payload_length;
    assign o_cmd_rd_addr = rd_addr;

    // ────────────────────────────────────────────────
    // Decode (combinational, valid in S_DECODE)
    // ────────────────────────────────────────────────
    logic      [ 1:0] space;
    logic      [16:0] n_req;  // byte count requested (READ/WRITE: 16 bits; FILL: 17)
    logic             known;  // implemented in this firmware
    logic             later;  // assigned, not implemented yet
    logic             is_bus;
    logic             is_set;  // SET_* with a parameter check
    logic      [ 7:0] exp_len;  // fixed payload length (ECHO: any)
    logic             any_len;
    logic      [ 7:0] d_rsp_len;  // response payload words on success
    logic             d_err;
    err_code_t        d_err_code;
    logic      [ 7:0] d_err_detail;
    logic      [ 7:0] wr_len;  // WRITE: 2 + ceil(n/4)

    assign space  = p0[17:16];
    assign n_req  = (code == CMD_FILL) ? p1[16:0] : {1'b0, p1[15:0]};
    assign wr_len = 8'(32'd2 + ((32'(p1[15:0]) + 32'd3) >> 2));

    always_comb begin
        known        = 1'b1;
        later        = 1'b0;
        is_bus       = 1'b0;
        is_set       = 1'b0;
        any_len      = 1'b0;
        exp_len      = 8'd0;
        d_rsp_len    = 8'd0;
        d_err        = 1'b0;
        d_err_code   = ERR_UNKNOWN_CMD;
        d_err_detail = 8'd0;
        case (code)
            CMD_GET_STATUS:    d_rsp_len = 8'd4;
            CMD_GET_MODE:      d_rsp_len = 8'd1;
            CMD_SET_MODE: begin
                exp_len   = 8'd1;
                d_rsp_len = 8'd1;
                is_set    = 1'b1;
            end
            CMD_GET_CLOCK:     d_rsp_len = 8'd7;
            CMD_GET_CLOCK_CFG: d_rsp_len = 8'd3;
            CMD_SET_CLOCK_CFG: begin
                exp_len = 8'd3;
                is_set  = 1'b1;
            end
            CMD_GET_BUS:       d_rsp_len = 8'd1;
            CMD_SET_BUS:       exp_len = 8'd1;
            CMD_READ: begin
                exp_len   = 8'd2;
                is_bus    = 1'b1;
                d_rsp_len = 8'(32'd1 + ((32'(p1[15:0]) + 32'd3) >> 2));
            end
            CMD_WRITE: begin
                exp_len   = 8'd2;  // minimum; exact length checked below
                is_bus    = 1'b1;
                d_rsp_len = 8'd1;
            end
            CMD_FILL: begin
                exp_len   = 8'd3;
                is_bus    = 1'b1;
                d_rsp_len = 8'd1;
            end
            CMD_ECHO: begin
                any_len   = 1'b1;
                d_rsp_len = len;
            end
            default:           known = 1'b0;
        endcase

        // assigned codes not implemented yet
        case (code)
            CMD_GET_IDLE:        later = 1'b1;
            CMD_SET_IDLE:        later = 1'b1;
            CMD_GET_PINS:        later = 1'b1;
            CMD_RAM_TEST:        later = 1'b1;
            CMD_ROM_CRC:         later = 1'b1;
            CMD_READ_LOOP:       later = 1'b1;
            CMD_WRITE_LOOP:      later = 1'b1;
            CMD_GET_TEST_STATUS: later = 1'b1;
            CMD_STOP_TEST:       later = 1'b1;
            CMD_GET_TEST_ERRORS: later = 1'b1;
            CMD_PIN_SHORT_TEST:  later = 1'b1;
            CMD_SIG_CONFIG:      later = 1'b1;
            CMD_GET_SIGNATURE:   later = 1'b1;
            default: begin
            end
        endcase

        if (!known) begin
            d_err      = 1'b1;
            d_err_code = later ? ERR_NOT_IMPL : ERR_UNKNOWN_CMD;
        end else if (!any_len && (code == CMD_WRITE ? (len < exp_len) : (len != exp_len))) begin
            d_err      = 1'b1;
            d_err_code = ERR_BAD_LENGTH;
        end else if (is_bus && (o_mode != MODE_TEST)) begin
            d_err      = 1'b1;
            d_err_code = ERR_WRONG_MODE;
        end else if (is_bus && ((space == 2'd3) || (code != CMD_READ && space == SPACE_M1))) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd0;
        end else if (is_bus && ((n_req == '0) || (code == CMD_FILL && p1[31:17] != '0) ||
                                (code != CMD_FILL && n_req > 17'(pMAX_RW_BYTES)) ||
                                (code == CMD_FILL && n_req > 17'h1_0000))) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd1;
        end else if (code == CMD_WRITE && len != wr_len) begin
            d_err      = 1'b1;
            d_err_code = ERR_BAD_LENGTH;
        end else if (code == CMD_SET_MODE && p0[3:0] == MODE_RUN) begin
            d_err      = 1'b1;
            d_err_code = ERR_NOT_IMPL;
        end else
            if (is_set && (code == CMD_SET_MODE ? (p0[3:0] > MODE_STOP) : (p0[1:0] == 2'd3))) begin
            d_err        = 1'b1;
            d_err_code   = ERR_BAD_PARAM;
            d_err_detail = 8'd0;
        end
    end

    // ────────────────────────────────────────────────
    // Bus command execution
    // ────────────────────────────────────────────────
    logic      [ 7:0] cur_code;
    logic      [16:0] n_bytes;
    logic             dq_is_bus;  // registered decode: bus command
    logic      [16:0] left;  // bus cycles still to complete
    logic             last_one;  // the next completion is the last
    logic      [16:0] issued;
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
    assign o_bus_req_valid = (state == S_BUS) && (issued != n_bytes) &&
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

    always_comb begin
        rsp_word = '0;
        if (rsp_err) begin
            rsp_word = {16'd0, err_detail, 8'(err_code)};
        end else begin
            case (cur_code)
                CMD_GET_STATUS: begin
                    case (widx)
                        8'd0:
                        rsp_word = {
                            i_fw_version[7:0],
                            i_fw_version[15:8],
                            i_fw_version[23:16],
                            pPOD_TYPE_Z80
                        };
                        8'd1: rsp_word = i_git_hash;
                        8'd2:
                        rsp_word = {
                            16'd0, 4'd0, 1'b0, 1'b0, i_src_internal, i_tgt_present, 4'd0, 4'(o_mode)
                        };
                        default:
                        rsp_word = {8'd0, i_rsp_error_count, i_cmd_error_count, i_rx_error_count};
                    endcase
                end
                CMD_GET_MODE, CMD_SET_MODE: rsp_word = {28'd0, 4'(o_mode)};
                CMD_GET_CLOCK: begin
                    case (widx)
                        8'd0:
                        rsp_word = {
                            i_glitch_count,
                            i_loss_count,
                            5'd0,
                            i_src_internal,
                            i_meas_valid,
                            i_tgt_present
                        };
                        8'd1: rsp_word = {8'd0, i_period_avg};
                        8'd2: rsp_word = {8'd0, i_high_avg};
                        8'd3: rsp_word = {8'd0, i_low_avg};
                        8'd4: rsp_word = {8'd0, i_period_min};
                        8'd5: rsp_word = {8'd0, i_period_max};
                        default: rsp_word = 32'(pCLK_HZ);
                    endcase
                end
                CMD_GET_CLOCK_CFG: begin
                    case (widx)
                        8'd0:    rsp_word = {30'd0, 2'(o_clk_src)};
                        8'd1:    rsp_word = o_nco_step;
                        default: rsp_word = {8'd0, o_loss_timeout};
                    endcase
                end
                CMD_GET_BUS: rsp_word = {8'd0, o_ireg, o_max_waits};
                default: rsp_word = {bs_waits, 13'd0, bs_int, bs_lost, bs_wto};  // bus status
            endcase
        end
    end

    // ────────────────────────────────────────────────
    // Main FSM
    // ────────────────────────────────────────────────
    logic [6:0] cidx;  // ECHO copy index

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state          <= S_IDLE;
            hdr            <= '0;
            p0             <= '0;
            p1             <= '0;
            p2             <= '0;
            fcnt           <= '0;
            rd_addr        <= '0;
            cur_code       <= '0;
            n_bytes        <= '0;
            dq_is_bus      <= 1'b0;
            left           <= '0;
            last_one       <= 1'b0;
            issued         <= '0;
            done_cnt       <= '0;
            base_addr      <= '0;
            bus_space      <= '0;
            fixed          <= 1'b0;
            fill_val       <= '0;
            rd_ok          <= 1'b0;
            bs_wto         <= 1'b0;
            bs_lost        <= 1'b0;
            bs_int         <= 1'b0;
            bs_waits       <= '0;
            acc            <= '0;
            rsp_len        <= '0;
            wr_n           <= '0;
            widx           <= '0;
            rsp_err        <= 1'b0;
            err_code       <= ERR_UNKNOWN_CMD;
            err_detail     <= '0;
            cidx           <= '0;
            o_cmd_complete <= 1'b0;
            o_rsp_wr_en    <= 1'b0;
            o_rsp_wr_addr  <= '0;
            o_rsp_wr_data  <= '0;
            o_rsp_hdr      <= '0;
            o_rsp_ready    <= 1'b0;
            o_clk_src      <= CLK_SRC_AUTO;
            o_nco_step     <= lpNCO_STEP_4MHZ;
            o_loss_timeout <= lpLOSS_TIMEOUT_DEF;
            o_clk_clear    <= 1'b0;
            o_max_waits    <= lpMAX_WAITS_DEF;
            o_ireg         <= '0;
            o_mode         <= MODE_TEST;
        end else begin
            o_cmd_complete <= 1'b0;
            o_rsp_wr_en    <= 1'b0;
            o_rsp_ready    <= 1'b0;
            o_clk_clear    <= 1'b0;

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
                        2'd1: p0 <= i_cmd_rd_data;
                        2'd2: p1 <= i_cmd_rd_data;
                        2'd3: begin
                            p2    <= i_cmd_rd_data;
                            state <= S_DECODE;
                        end
                        default: begin
                        end
                    endcase
                end

                S_DECODE: begin
                    // register the decode result; act on it in S_EXEC (timing)
                    cur_code   <= code;
                    rsp_err    <= d_err;
                    err_code   <= d_err_code;
                    err_detail <= d_err_detail;
                    rsp_len    <= d_err ? 8'd1 : d_rsp_len;
                    wr_n       <= (d_err || is_bus) ? 8'd1 : d_rsp_len;
                    dq_is_bus  <= is_bus;
                    n_bytes    <= n_req;
                    bus_space  <= space;
                    widx       <= '0;
                    state      <= S_EXEC;
                end

                S_EXEC: begin
                    if (rsp_err) begin
                        state <= S_RSP;
                    end else begin
                        case (code)
                            CMD_SET_MODE: o_mode <= pod_mode_t'(p0[3:0]);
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
                            default: begin
                            end
                        endcase
                        if (dq_is_bus) begin
                            issued    <= '0;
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
                        end else if (code == CMD_ECHO) begin
                            rd_addr <= '0;
                            cidx    <= '0;
                            state   <= S_COPY;
                        end else if (code == CMD_SET_CLOCK_CFG || code == CMD_SET_BUS) begin
                            state <= S_SEND;  // no response payload
                        end else begin
                            state <= S_RSP;
                        end
                    end
                end

                S_BUS: begin
                    rd_ok <= 1'b1;
                    if (o_bus_req_valid && i_bus_req_ready) begin
                        issued  <= issued + 1'b1;
                        rd_addr <= lpAW'(17'd2 + ((issued + 17'd1) >> 2));
                        rd_ok   <= 1'b0;  // new word: valid two cycles after the address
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
                        o_rsp_wr_en   <= 1'b1;
                        o_rsp_wr_addr <= lpAW'(cidx - 1'b1);
                        o_rsp_wr_data <= i_cmd_rd_data;
                    end
                    if (cidx == 7'(len)) begin
                        state <= S_SEND;
                    end
                end

                S_RSP: begin
                    o_rsp_wr_en   <= 1'b1;
                    o_rsp_wr_addr <= lpAW'(widx);
                    o_rsp_wr_data <= rsp_word;
                    widx          <= widx + 1'b1;
                    if (widx == wr_n - 1'b1) begin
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
                        state <= S_IDLE;
                    end
                end
            endcase
        end
    end

endmodule

`default_nettype wire
