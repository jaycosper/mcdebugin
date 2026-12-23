`timescale 1ns / 1ps
`default_nettype none

// Command handler of the golden (updater) image: the FW_* commands of protocol/pod-commands.md
// section 10 and the boot policy of pod/docs/fw-update.md. Talks to pod_protocol like pod_cmd,
// to the configuration flash through spi_flash and to the FPGA's reconfiguration block through
// reconfig_ctl (o_boot).
//
// Power-up: read the JEDEC ID and the commit record; if the record is valid, CRC the application
// slot over the recorded length (0.17 s for a T20 image). Commands are answered from then on.
// pAUTOBOOT clocks after the checks (the window: the updater always answers for that long, also
// after the FPGA fell back from a rejected image), boot the application if its CRC matched, unless
// an FW_* command arrived first (FW_ENTER_UPDATER is the "stay here" command; one that arrived
// during the checks is held by pod_protocol and handled before the boot decision). Only one
// command at a time; each answers when its flash work is complete.
module fw_updater
    import protocol_pkg::*;
#(
    parameter int pAUTOBOOT = 12_500_000  // boot window after the checks: 100 ms at 125 MHz
) (
    input wire i_clk,
    input wire i_rst_n,

    // identity
    input wire [23:0] i_fw_version,  // {major, minor, patch}
    input wire [31:0] i_git_hash,    // [31:4] short hash, [3:0] 0 clean / F dirty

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

    // flash (spi_flash)
    output logic        o_fl_start,
    output logic [ 2:0] o_fl_op,
    output logic [23:0] o_fl_addr,
    output logic [21:0] o_fl_len,
    input  wire         i_fl_done,
    input  wire         i_fl_timeout,
    input  wire         i_fl_rd_valid,
    input  wire  [ 7:0] i_fl_rd_data,
    input  wire         i_fl_wr_next,
    output logic [ 7:0] o_fl_wr_data,

    // reconfiguration (reconfig_ctl)
    input wire i_reconfig_error,  // the FPGA's last reconfiguration failed (FW_INFO)
    output logic o_boot,  // pulse: automatic boot: load the application (reconfig_ctl)
    output logic o_restart,  // pulse: FW_BOOT: restart the pod (pod_golden: /MR, else o_boot)

    output logic o_ready,  // power-up checks done
    output logic o_stay    // an FW_* command arrived: no automatic boot
);

    localparam int lpAW = pPAYLOAD_ADDR_WIDTH;
    localparam logic [2:0] lpFL_ID = 3'd0;
    localparam logic [2:0] lpFL_READ = 3'd1;
    localparam logic [2:0] lpFL_PROG = 3'd2;
    localparam logic [2:0] lpFL_ERASE_4K = 3'd3;
    localparam logic [2:0] lpFL_ERASE_64K = 3'd4;
    localparam logic [24:0] lpFLASH_END = 25'h20_0000;  // 2 MB
    localparam logic [31:0] lpSLOT_SIZE = 32'(pFW_REC_ADDR - pFW_SLOT_BASE);
    localparam int lpAB_W = $clog2(pAUTOBOOT + 1);

    typedef enum logic [4:0] {
        S_INIT_ID,
        S_INIT_REC,
        S_INIT_CHECK,
        S_INIT_CRC,
        S_IDLE,
        S_FETCH,
        S_DECODE,
        S_EXEC,
        S_FL,          // run one flash operation, then go to `ret`
        S_INVAL,       // erase the commit record if it is not blank, then `after_inval`
        S_INVAL_DONE,
        S_MAIN,        // ERASE / WRITE operation
        S_FL_DONE,     // ERASE / WRITE finished
        S_RD_DONE,
        S_CRC_DONE,
        S_CM_CRC,
        S_CM_CHK,      // compare registered (timing: 32-bit compare into the next-state logic)
        S_CM_ERASED,
        S_CM_DONE,
        S_COPY,
        S_RSPW,
        S_SEND,
        S_WAIT,
        S_HALT
    } state_t;
    state_t state, ret;

    typedef enum logic [1:0] {
        SK_ID,
        SK_REC,
        SK_CRC,
        SK_RSP
    } sink_t;

    // ────────────────────────────────────────────────
    // State
    // ────────────────────────────────────────────────
    logic      [      23:0]       jedec;
    logic      [     127:0]       rec;  // commit record, byte 0 in [7:0]
    logic                         rec_blank;  // record sector reads all ones
    logic                         rec_valid;
    logic                         img_ok;  // record valid and the slot CRC matches it
    logic      [      31:0]       crc_acc;
    logic      [lpAB_W-1:0]       ab_cnt;
    logic                         ab_done;
    logic                         boot_pend;

    header_t                      hdr;
    msg_data_t                    p0;
    msg_data_t                    p1;
    logic      [       1:0]       fcnt;
    logic      [  lpAW-1:0]       rd_addr;
    logic      [       7:0]       code;
    logic      [       7:0]       len;
    logic      [       7:0]       rsp_len;
    logic                         rsp_err;
    logic      [       7:0]       widx;
    logic      [       7:0][31:0] rw;  // response words for S_RSPW

    sink_t                        sink;
    logic                         src_rec;  // program data from `rec`, else payload word 2 on
    logic      [      21:0]       bcnt;  // bytes received from the flash
    logic      [       7:0]       pidx;  // program byte index
    msg_data_t                    acc;
    logic                         fl_go;
    logic                         fl_to;  // the last flash operation timed out
    logic      [       2:0]       m_op;  // ERASE / WRITE operation for S_MAIN
    logic      [       7:0]       n;  // FW_WRITE / FW_READ byte count

    assign code          = hdr.cmd_rsp;
    assign len           = hdr.payload_length;
    assign o_cmd_rd_addr = rd_addr;
    assign o_fl_wr_data  = src_rec ? rec[pidx[3:0]*8+:8] : i_cmd_rd_data[pidx[1:0]*8+:8];

    // ────────────────────────────────────────────────
    // Parameter checks, registered in S_DECODE, used in S_EXEC
    // ────────────────────────────────────────────────
    logic [ 7:0] wr_len;  // FW_WRITE payload words: 2 + ceil(n/4)
    logic [32:0] p0_end;  // p0 + p1
    logic [32:0] p0_n;  // p0 + n
    assign wr_len = 8'(32'd2 + ((32'(p1[7:0]) + 32'd3) >> 2));
    assign p0_end = 33'(p0) + 33'(p1);
    assign p0_n   = 33'(p0) + 33'(p1[7:0]);

    logic q_len_bad, q_n_bad, q_er_size_bad, q_er_addr_bad, q_wr_addr_bad, q_rd_addr_bad;
    logic q_crc_len_bad, q_crc_addr_bad, q_cm_len_bad, q_boot_bad;
    logic cm_match;  // COMMIT: slot CRC == p1

    logic t_len_bad;
    always_comb begin
        case (code)
            CMD_GET_STATUS, CMD_GET_MODE, CMD_FW_ENTER_UPDATER, CMD_FW_INFO: t_len_bad = len != 0;
            CMD_FW_ERASE, CMD_FW_READ, CMD_FW_CRC, CMD_FW_COMMIT: t_len_bad = len != 8'd2;
            CMD_FW_WRITE: t_len_bad = len < 8'd2;
            CMD_FW_BOOT: t_len_bad = len != 8'd1;
            default: t_len_bad = 1'b0;
        endcase
    end

    // ────────────────────────────────────────────────
    // Automatic boot timer: starts when the power-up checks are done
    // ────────────────────────────────────────────────
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            ab_cnt  <= '0;
            ab_done <= 1'b0;
        end else if (!ab_done && o_ready) begin
            ab_cnt  <= ab_cnt + 1'b1;
            ab_done <= ab_cnt == lpAB_W'(pAUTOBOOT);
        end
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state          <= S_INIT_ID;
            ret            <= S_IDLE;
            jedec          <= '0;
            rec            <= '1;
            rec_blank      <= 1'b0;
            rec_valid      <= 1'b0;
            img_ok         <= 1'b0;
            crc_acc        <= '1;
            boot_pend      <= 1'b0;
            hdr            <= '0;
            p0             <= '0;
            p1             <= '0;
            fcnt           <= '0;
            rd_addr        <= '0;
            rsp_len        <= '0;
            rsp_err        <= 1'b0;
            widx           <= '0;
            rw             <= '0;
            sink           <= SK_ID;
            src_rec        <= 1'b0;
            bcnt           <= '0;
            pidx           <= '0;
            acc            <= '0;
            fl_go          <= 1'b0;
            fl_to          <= 1'b0;
            m_op           <= lpFL_ERASE_4K;
            n              <= '0;
            q_len_bad      <= 1'b0;
            q_n_bad        <= 1'b0;
            q_er_size_bad  <= 1'b0;
            q_er_addr_bad  <= 1'b0;
            q_wr_addr_bad  <= 1'b0;
            q_rd_addr_bad  <= 1'b0;
            q_crc_len_bad  <= 1'b0;
            q_crc_addr_bad <= 1'b0;
            q_cm_len_bad   <= 1'b0;
            q_boot_bad     <= 1'b0;
            cm_match       <= 1'b0;
            o_stay         <= 1'b0;
            o_ready        <= 1'b0;
            o_boot         <= 1'b0;
            o_restart      <= 1'b0;
            o_fl_start     <= 1'b0;
            o_fl_op        <= '0;
            o_fl_addr      <= '0;
            o_fl_len       <= '0;
            o_cmd_complete <= 1'b0;
            o_rsp_wr_en    <= 1'b0;
            o_rsp_wr_addr  <= '0;
            o_rsp_wr_data  <= '0;
            o_rsp_hdr      <= '0;
            o_rsp_ready    <= 1'b0;
        end else begin
            o_fl_start     <= 1'b0;
            o_boot         <= 1'b0;
            o_restart      <= 1'b0;
            o_cmd_complete <= 1'b0;
            o_rsp_wr_en    <= 1'b0;
            o_rsp_ready    <= 1'b0;

            // flash read data sinks
            if (i_fl_rd_valid) begin
                bcnt <= bcnt + 1'b1;
                case (sink)
                    SK_ID:  jedec <= {jedec[15:0], i_fl_rd_data};
                    SK_REC: rec <= {i_fl_rd_data, rec[127:8]};
                    SK_CRC: crc_acc <= crc32_update_byte(crc_acc, i_fl_rd_data);
                    default: begin  // SK_RSP: pack LSB first, write each word when complete
                        acc[bcnt[1:0]*8+:8] <= i_fl_rd_data;
                        if (bcnt[1:0] == 2'd3 || bcnt == 22'(n) - 1'b1) begin
                            o_rsp_wr_en                   <= 1'b1;
                            o_rsp_wr_addr                 <= lpAW'(bcnt >> 2);
                            o_rsp_wr_data                 <= acc;
                            o_rsp_wr_data[bcnt[1:0]*8+:8] <= i_fl_rd_data;
                            acc                           <= '0;
                        end
                    end
                endcase
            end
            // program data source: next byte, and the payload word that holds it
            if (i_fl_wr_next) begin
                pidx    <= pidx + 1'b1;
                rd_addr <= lpAW'(8'd2 + ((pidx + 8'd1) >> 2));
            end

            case (state)
                // ── power-up checks ──
                S_INIT_ID: begin
                    o_fl_op   <= lpFL_ID;
                    o_fl_addr <= '0;
                    o_fl_len  <= 22'd3;
                    sink      <= SK_ID;
                    ret       <= S_INIT_REC;
                    fl_go     <= 1'b0;
                    state     <= S_FL;
                end
                S_INIT_REC: begin
                    o_fl_op   <= lpFL_READ;
                    o_fl_addr <= pFW_REC_ADDR;
                    o_fl_len  <= 22'd16;
                    sink      <= SK_REC;
                    ret       <= S_INIT_CHECK;
                    fl_go     <= 1'b0;
                    state     <= S_FL;
                end
                S_INIT_CHECK: begin
                    rec_blank <= &rec;
                    if (rec[31:0] == pFW_REC_MAGIC && rec[95:64] == ~rec[127:96] &&
                        rec[63:32] != '0 && rec[63:32] <= lpSLOT_SIZE) begin
                        rec_valid <= 1'b1;
                        crc_acc   <= '1;
                        o_fl_op   <= lpFL_READ;
                        o_fl_addr <= pFW_SLOT_BASE;
                        o_fl_len  <= rec[53:32];
                        sink      <= SK_CRC;
                        ret       <= S_INIT_CRC;
                        fl_go     <= 1'b0;
                        state     <= S_FL;
                    end else begin
                        o_ready <= 1'b1;
                        state   <= S_IDLE;
                    end
                end
                S_INIT_CRC: begin
                    img_ok  <= crc_acc == rec[95:64];
                    o_ready <= 1'b1;
                    state   <= S_IDLE;
                end

                // ── flash operation call ──
                S_FL: begin
                    if (!fl_go) begin
                        o_fl_start <= 1'b1;
                        fl_go      <= 1'b1;
                        bcnt       <= '0;
                        pidx       <= '0;
                        acc        <= '0;
                        rd_addr    <= lpAW'(2);
                    end else if (i_fl_done) begin
                        fl_to <= i_fl_timeout;
                        state <= ret;
                    end
                end

                // ── commands ──
                S_IDLE: begin
                    rd_addr <= '0;
                    fcnt    <= '0;
                    if (i_cmd_valid) begin
                        hdr   <= i_cmd_hdr;
                        state <= S_FETCH;
                    end else if (ab_done && !o_stay && img_ok) begin
                        o_boot <= 1'b1;  // automatic boot
                        state  <= S_HALT;
                    end
                end

                S_FETCH: begin
                    // word k is requested with rd_addr = k and captured two cycles later
                    rd_addr <= rd_addr + 1'b1;
                    fcnt    <= fcnt + 1'b1;
                    if (fcnt == 2'd1) begin
                        p0 <= i_cmd_rd_data;
                    end
                    if (fcnt == 2'd2) begin
                        p1    <= i_cmd_rd_data;
                        state <= S_DECODE;
                    end
                end

                S_DECODE: begin
                    n <= p1[7:0];
                    q_len_bad <= t_len_bad;
                    q_n_bad <= p1 == '0 || p1 > 32'(pMAX_RW_BYTES);
                    q_er_size_bad <= p1 != 32'h1000 && p1 != 32'h1_0000;
                    q_er_addr_bad <= (p0 & (p1 - 1'b1)) != '0 || p0 < 32'(pFW_SLOT_BASE) ||
                        p0_end > 33'(pFW_REC_ADDR);
                    q_wr_addr_bad <= p0 < 32'(pFW_SLOT_BASE) || p0_n > 33'(pFW_REC_ADDR) ||
                        (9'(p0[7:0]) + 9'(p1[7:0])) > 9'd256;
                    q_rd_addr_bad <= p0_n > 33'(lpFLASH_END);
                    q_crc_len_bad <= p1 == '0 || p1 > 32'(lpFLASH_END);
                    q_crc_addr_bad <= p0_end > 33'(lpFLASH_END);
                    q_cm_len_bad <= p0 == '0 || p0 > lpSLOT_SIZE;
                    q_boot_bad <= p0 != 32'd1;
                    state <= S_EXEC;
                end

                S_EXEC: begin
                    rsp_err <= 1'b0;
                    rsp_len <= '0;
                    widx    <= '0;
                    if (code[7:4] == 4'h5) begin
                        o_stay <= 1'b1;  // any FW_* command stops the automatic boot
                    end
                    // error word: {detail, code} in rw[0]
                    if (q_len_bad) begin
                        rsp_err <= 1'b1;
                        rw[0]   <= 32'(ERR_BAD_LENGTH);
                    end else begin
                        case (code)
                            CMD_GET_STATUS: begin
                                rw[0] <= {
                                    i_fw_version[7:0],
                                    i_fw_version[15:8],
                                    i_fw_version[23:16],
                                    pPOD_TYPE_Z80
                                };
                                rw[1] <= i_git_hash;
                                rw[2] <= {24'd0, pIMAGE_UPDATER, 4'(MODE_UPDATE)};
                                rw[3] <= {
                                    8'd0, i_rsp_error_count, i_cmd_error_count, i_rx_error_count
                                };
                                rsp_len <= 8'd4;
                            end
                            CMD_GET_MODE: begin
                                rw[0]   <= 32'(MODE_UPDATE);
                                rsp_len <= 8'd1;
                            end
                            CMD_FW_ENTER_UPDATER: begin
                            end
                            CMD_FW_INFO: begin
                                rw[0]   <= {8'd0, jedec};
                                rw[1]   <= 32'(pFW_SLOT_BASE);
                                rw[2]   <= lpSLOT_SIZE;
                                rw[3]   <= {28'd0, rec_blank, i_reconfig_error, img_ok, rec_valid};
                                rw[4]   <= rec_valid ? rec[63:32] : '0;
                                rw[5]   <= rec_valid ? rec[95:64] : '0;
                                rsp_len <= 8'd6;
                            end
                            CMD_FW_ERASE: begin
                                if (q_er_size_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd1, 8'(ERR_BAD_PARAM)};
                                end else if (q_er_addr_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd0, 8'(ERR_BAD_PARAM)};
                                end else begin
                                    m_op <= (p1 == 32'h1000) ? lpFL_ERASE_4K : lpFL_ERASE_64K;
                                end
                            end
                            CMD_FW_WRITE: begin
                                if (q_n_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd1, 8'(ERR_BAD_PARAM)};
                                end else if (len != wr_len) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= 32'(ERR_BAD_LENGTH);
                                end else if (q_wr_addr_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd0, 8'(ERR_BAD_PARAM)};
                                end else begin
                                    m_op <= lpFL_PROG;
                                end
                            end
                            CMD_FW_READ: begin
                                if (q_n_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd1, 8'(ERR_BAD_PARAM)};
                                end else if (q_rd_addr_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd0, 8'(ERR_BAD_PARAM)};
                                end
                            end
                            CMD_FW_CRC: begin
                                if (q_crc_len_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd1, 8'(ERR_BAD_PARAM)};
                                end else if (q_crc_addr_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd0, 8'(ERR_BAD_PARAM)};
                                end
                            end
                            CMD_FW_COMMIT: begin
                                if (q_cm_len_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd0, 8'(ERR_BAD_PARAM)};
                                end
                            end
                            CMD_FW_BOOT: begin
                                if (q_boot_bad) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, 8'd0, 8'(ERR_BAD_PARAM)};
                                end else if (!img_ok) begin
                                    rsp_err <= 1'b1;
                                    rw[0]   <= {16'd0, pFW_ERR_NO_IMAGE, 8'(ERR_FLASH)};
                                end
                            end
                            CMD_ECHO: rsp_len <= len;
                            default: begin
                                rsp_err <= 1'b1;  // application commands
                                rw[0]   <= 32'(ERR_WRONG_MODE);
                            end
                        endcase
                    end
                    state <= S_RSPW;  // error or done here; the cases below go elsewhere
                    if (!q_len_bad) begin
                        case (code)
                            CMD_FW_ERASE: begin
                                if (!q_er_size_bad && !q_er_addr_bad) begin
                                    state <= S_INVAL;
                                end
                            end
                            CMD_FW_WRITE: begin
                                if (!q_n_bad && len == wr_len && !q_wr_addr_bad) begin
                                    state <= S_INVAL;
                                end
                            end
                            CMD_FW_READ: begin
                                if (!q_n_bad && !q_rd_addr_bad) begin
                                    o_fl_op   <= lpFL_READ;
                                    o_fl_addr <= p0[23:0];
                                    o_fl_len  <= 22'(p1[7:0]);
                                    sink      <= SK_RSP;
                                    ret       <= S_RD_DONE;
                                    fl_go     <= 1'b0;
                                    state     <= S_FL;
                                end
                            end
                            CMD_FW_CRC: begin
                                if (!q_crc_len_bad && !q_crc_addr_bad) begin
                                    crc_acc   <= '1;
                                    o_fl_op   <= lpFL_READ;
                                    o_fl_addr <= p0[23:0];
                                    o_fl_len  <= p1[21:0];
                                    sink      <= SK_CRC;
                                    ret       <= S_CRC_DONE;
                                    fl_go     <= 1'b0;
                                    state     <= S_FL;
                                end
                            end
                            CMD_FW_COMMIT: begin
                                if (!q_cm_len_bad) begin
                                    crc_acc   <= '1;
                                    o_fl_op   <= lpFL_READ;
                                    o_fl_addr <= pFW_SLOT_BASE;
                                    o_fl_len  <= p0[21:0];
                                    sink      <= SK_CRC;
                                    ret       <= S_CM_CRC;
                                    fl_go     <= 1'b0;
                                    state     <= S_FL;
                                end
                            end
                            CMD_FW_BOOT: boot_pend <= !q_boot_bad && img_ok;
                            CMD_ECHO: begin
                                rd_addr <= '0;
                                widx    <= '0;
                                state   <= S_COPY;
                            end
                            default: begin
                            end
                        endcase
                    end
                end

                // ── ERASE / WRITE: drop the commit record first, then the operation ──
                S_INVAL: begin
                    if (rec_blank) begin
                        state <= S_MAIN;
                    end else begin
                        o_fl_op   <= lpFL_ERASE_4K;
                        o_fl_addr <= pFW_REC_ADDR;
                        ret       <= S_INVAL_DONE;
                        fl_go     <= 1'b0;
                        state     <= S_FL;
                    end
                end
                S_INVAL_DONE: begin
                    rec_valid <= 1'b0;
                    img_ok    <= 1'b0;
                    if (fl_to) begin
                        state <= S_FL_DONE;
                    end else begin
                        rec_blank <= 1'b1;
                        state     <= S_MAIN;
                    end
                end
                S_MAIN: begin
                    o_fl_op   <= m_op;
                    o_fl_addr <= p0[23:0];
                    o_fl_len  <= 22'(p1[7:0]);
                    src_rec   <= 1'b0;
                    ret       <= S_FL_DONE;
                    fl_go     <= 1'b0;
                    state     <= S_FL;
                end
                S_FL_DONE: begin
                    if (fl_to) begin
                        rsp_err <= 1'b1;
                        rw[0]   <= {16'd0, pFW_ERR_TIMEOUT, 8'(ERR_FLASH)};
                    end
                    state <= S_RSPW;
                end

                S_RD_DONE: begin
                    rsp_len <= 8'((32'(n) + 32'd3) >> 2);  // words already written
                    state   <= S_SEND;
                end
                S_CRC_DONE: begin
                    rw[0]   <= crc_acc;
                    rsp_len <= 8'd1;
                    state   <= S_RSPW;
                end

                // ── COMMIT: CRC the slot, then write the record ──
                S_CM_CRC: begin
                    cm_match <= crc_acc == p1;
                    state    <= S_CM_CHK;
                end
                S_CM_CHK: begin
                    if (!cm_match) begin
                        rsp_err <= 1'b1;
                        rw[0]   <= {16'd0, pFW_ERR_CRC, 8'(ERR_FLASH)};
                        state   <= S_RSPW;
                    end else begin
                        rec       <= {~p1, p1, p0, pFW_REC_MAGIC};
                        rec_valid <= 1'b0;
                        img_ok    <= 1'b0;
                        o_fl_op   <= lpFL_ERASE_4K;
                        o_fl_addr <= pFW_REC_ADDR;
                        ret       <= S_CM_ERASED;
                        fl_go     <= 1'b0;
                        state     <= S_FL;
                    end
                end
                S_CM_ERASED: begin
                    if (fl_to) begin
                        state <= S_FL_DONE;
                    end else begin
                        rec_blank <= 1'b1;
                        o_fl_op   <= lpFL_PROG;
                        o_fl_addr <= pFW_REC_ADDR;
                        o_fl_len  <= 22'd16;
                        src_rec   <= 1'b1;
                        ret       <= S_CM_DONE;
                        fl_go     <= 1'b0;
                        state     <= S_FL;
                    end
                end
                S_CM_DONE: begin
                    src_rec <= 1'b0;
                    if (!fl_to) begin
                        rec_blank <= 1'b0;
                        rec_valid <= 1'b1;
                        img_ok    <= 1'b1;
                    end
                    state <= S_FL_DONE;
                end

                // ── response ──
                S_COPY: begin
                    // ECHO: word k is read with rd_addr = k and written one cycle later
                    rd_addr <= rd_addr + 1'b1;
                    widx    <= widx + 1'b1;
                    if (widx != '0) begin
                        o_rsp_wr_en   <= 1'b1;
                        o_rsp_wr_addr <= lpAW'(widx - 8'd1);
                        o_rsp_wr_data <= i_cmd_rd_data;
                    end
                    if (widx == rsp_len) begin
                        state <= S_SEND;
                    end
                end
                S_RSPW: begin
                    if (rsp_err) begin
                        rsp_len <= 8'd1;
                    end
                    if (widx < (rsp_err ? 8'd1 : rsp_len)) begin
                        o_rsp_wr_en   <= 1'b1;
                        o_rsp_wr_addr <= lpAW'(widx);
                        o_rsp_wr_data <= rw[widx[2:0]];
                        widx          <= widx + 1'b1;
                    end else begin
                        state <= S_SEND;
                    end
                end
                S_SEND: begin
                    o_rsp_hdr.marker         <= pHEADER_MARKER_VALID;
                    o_rsp_hdr.payload_length <= rsp_len;
                    o_rsp_hdr.tag            <= hdr.tag;
                    o_rsp_hdr.cmd_rsp        <= rsp_err ? (code | pRSP_ERROR_FLAG) : code;
                    o_rsp_ready              <= 1'b1;
                    o_cmd_complete           <= 1'b1;
                    state                    <= S_WAIT;
                end
                S_WAIT: begin
                    if (i_rsp_sent) begin
                        if (boot_pend && !rsp_err) begin
                            o_restart <= 1'b1;
                            state     <= S_HALT;
                        end else begin
                            boot_pend <= 1'b0;
                            state     <= S_IDLE;
                        end
                    end
                end
                default: begin  // S_HALT: reconfiguration under way
                end
            endcase
        end
    end

endmodule

`default_nettype wire
