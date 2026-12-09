`timescale 1ns / 1ps
`default_nettype none

// Pod core: handheld link + command dispatcher + target clock front end + Z80 bus engine.
//
//   link -> pod_protocol -> pod_cmd -> z80_bus -> target bus pins
//                              |          ^
//                              v          | ce_rise / ce_fall
//                          tgt_clock <- target CLK
//
// Bus masters, in priority order: pod_test (background tests, while busy), pod_cmd (bus
// commands), pod_idle (watchdog kick / DRAM refresh, only with nothing else going on). An owner
// FIFO records the master of every accepted request, so each z80_bus o_done goes to the master
// whose cycle it was, and the cycle in flight is known (pod_sig samples only test cycles).
// pin_test takes over the target pins (through the top level) while the bus is idle.
//
// RUN mode (pod/docs/emulation.md): run_ctl hands the target pins from z80_bus to cpu_z80
// (T80pa) while the bus engine is idle, forces the Target clock source and gates the core's
// enables. Both bus masters read the target inputs through one tgt_sample history.
//
// All in the i_clk (sys_clk) domain. Target pins are as seen by the FPGA core: the top level adds
// the I/O cell registers, tri-state and level translation.
module pod_core
    import protocol_pkg::*;
#(
    parameter int pCLK_HZ             = 125_000_000,
    parameter int pBAUD               = 10_000_000,
    parameter int pACTIVE_HOLD_CYCLES = 2 ** 26,
    parameter int pPIN_ACT_CYCLES     = pCLK_HZ,      // GET_PINS activity window (1 s)
    parameter int pRUN_RESET_MS       = 100,          // RUN option: board /RESET pulse
    parameter bit pHAS_UPDATER        = 1'b0          // FW_ENTER_UPDATER implemented (Trion)
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire [23:0] i_fw_version,  // {major, minor, patch}
    input wire [31:0] i_git_hash,

    // target supply (tgt_power at the top level; tie to 0 when not measured)
    input wire        i_tgt_pwr_ok,
    input wire [15:0] i_tgt_mv,

    // handheld link
    input  wire  i_link_rx,
    output logic o_link_tx,

    // target
    input  wire         i_tgt_clk,
    output logic [15:0] o_addr,
    output logic [ 7:0] o_data,
    output logic        o_data_oe,
    output logic        o_m1_n,
    output logic        o_mreq_n,
    output logic        o_iorq_n,
    output logic        o_rd_n,
    output logic        o_wr_n,
    output logic        o_rfsh_n,
    output logic        o_halt_n,
    output logic        o_busak_n,
    output logic        o_bus_float,  // RUN, bus granted: release A0-A15 /MREQ /IORQ /RD /WR
    output logic        o_tgt_reset,  // RUN option: pull the target /RESET low
    input  wire  [ 7:0] i_data,
    input  wire         i_wait_n,

    // pin levels at the FPGA pads (GET_PINS, pin test); i_data and i_wait_n above are the others
    input wire [15:0] i_pad_addr,
    input wire [ 7:0] i_pad_ctrl,  // {/BUSACK, /HALT, /RFSH, /WR, /RD, /IORQ, /MREQ, /M1}
    input wire        i_int_n,
    input wire        i_nmi_n,
    input wire        i_reset_n,
    input wire        i_busreq_n,
    input wire        i_probe,     // probe level from the handheld (asynchronous)

    // pin test override of the target pins and translators (top level)
    output logic        o_pt_active,
    output logic        o_pt_drive,   // groups D, A lo, A hi, CPU out: 1 = drive, 0 = read
    output logic [31:0] o_pt_value,   // {ctrl, D, A}
    input  wire  [ 3:0] i_xlat_ready, // groups D, A lo, A hi, CPU out on in the requested direction

    // status
    output logic      o_link_active,
    output logic      o_tgt_present,
    output logic      o_src_internal,
    output pod_mode_t o_mode,

    // field update: pulse to reconfigure into the updater (golden) image, pod/docs/fw-update.md
    output logic o_enter_updater
);

    // ────────────────────────────────────────────────
    // Link
    // ────────────────────────────────────────────────
    logic cmd_valid, cmd_complete, rsp_wr_en, rsp_ready, rsp_sent;
    header_t cmd_hdr, rsp_hdr;
    logic [pPAYLOAD_ADDR_WIDTH-1:0] cmd_rd_addr, rsp_wr_addr;
    msg_data_t cmd_rd_data, rsp_wr_data;
    logic [7:0] rx_error_count, cmd_error_count, rsp_error_count;

    pod_protocol #(
        .pCLK_HZ            (pCLK_HZ),
        .pBAUD              (pBAUD),
        .pACTIVE_HOLD_CYCLES(pACTIVE_HOLD_CYCLES)
    ) u_pod_protocol (
        .i_clk            (i_clk),
        .i_rst_n          (i_rst_n),
        .i_link_rx        (i_link_rx),
        .o_link_tx        (o_link_tx),
        .o_cmd_valid      (cmd_valid),
        .o_cmd_hdr        (cmd_hdr),
        .i_cmd_complete   (cmd_complete),
        .i_cmd_rd_addr    (cmd_rd_addr),
        .o_cmd_rd_data    (cmd_rd_data),
        .i_rsp_wr_en      (rsp_wr_en),
        .i_rsp_wr_addr    (rsp_wr_addr),
        .i_rsp_wr_data    (rsp_wr_data),
        .i_rsp_hdr        (rsp_hdr),
        .i_rsp_ready      (rsp_ready),
        .o_rsp_sent       (rsp_sent),
        .o_link_active    (o_link_active),
        .o_rx_error_count (rx_error_count),
        .o_cmd_error_count(cmd_error_count),
        .o_rsp_error_count(rsp_error_count)
    );

    // ────────────────────────────────────────────────
    // Target clock
    // ────────────────────────────────────────────────
    clk_src_t        clk_src;
    logic     [31:0] nco_step;
    logic     [23:0] loss_timeout;
    logic clk_clear, ce_rise, ce_fall, tgt_lost, meas_valid, bus_busy, glitch;
    logic run_active;  // run_ctl not idle
    // RUN mode (run_ctl, cpu_z80)
    logic run_pulse_reset, run_out0_cmos, sel_cpu, core_rst_n, run_ce_rise, run_ce_fall;
    logic [ 7:0][31:0] run_w;
    logic [ 6:0][31:0] regs_w;
    logic [15:0]       c_addr;
    logic [ 7:0]       c_data;
    logic c_data_oe, c_m1_n, c_mreq_n, c_iorq_n, c_rd_n, c_wr_n, c_rfsh_n, c_halt_n, c_busak_n;
    logic c_bus_float, c_core_busak_n;
    logic [  2:0] c_tstate;
    logic [211:0] c_reg;
    logic [ 15:0] glitch_count;
    logic [  7:0] loss_count;
    logic [23:0] period_avg, high_avg, low_avg, period_min, period_max;

    tgt_clock #(
        .pCNT_W(24)
    ) u_tgt_clock (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_tgt_clk     (i_tgt_clk),
        .i_src_sel     (run_active ? CLK_SRC_TARGET : clk_src),
        .i_nco_step    (nco_step),
        .i_loss_timeout(loss_timeout),
        .i_bus_idle    (!bus_busy),
        .i_clear_counts(clk_clear),
        .o_ce_rise     (ce_rise),
        .o_ce_fall     (ce_fall),
        .o_src_internal(o_src_internal),
        .o_tgt_level   (tgt_level),
        .o_tgt_present (o_tgt_present),
        .o_tgt_lost    (tgt_lost),
        .o_glitch      (glitch),
        .o_glitch_count(glitch_count),
        .o_loss_count  (loss_count),
        .o_meas_valid  (meas_valid),
        .o_meas_update (),
        .o_period_avg  (period_avg),
        .o_high_avg    (high_avg),
        .o_low_avg     (low_avg),
        .o_period_min  (period_min),
        .o_period_max  (period_max)
    );

    // ────────────────────────────────────────────────
    // Bus engine
    // ────────────────────────────────────────────────
    logic req_valid, req_ready, req_ready_raw, done, wait_timeout, clk_lost;
    bus_op_t req_op;
    logic [15:0] req_addr, max_waits, waits;
    logic [7:0] req_wdata, ireg, rdata;
    // per-master requests
    logic c_req_valid, t_req_valid;
    bus_op_t c_req_op, t_req_op;
    logic [15:0] c_req_addr, t_req_addr;
    logic [7:0] c_req_wdata, t_req_wdata;
    // test control and status
    logic t_start, t_fixed, t_stop_on_err, t_walt, t_stop, test_busy;
    test_kind_t t_kind, ts_kind;
    logic [15:0] t_base, t_passes;
    logic [16:0] t_count;
    logic [ 1:0] t_space;
    logic [ 2:0] t_ram_tests;
    logic [31:0] t_seed;
    logic [ 7:0] t_wvalue;
    logic ts_done, ts_err_stopped, ts_crc_changed;
    logic [31:0] ts_passes, ts_err_count, ts_first_err, ts_last_err, ts_crc_last, ts_crc_first;
    logic [31:0] ts_bs, ts_log_rd_data;
    logic [5:0] ts_log_count;
    logic [4:0] ts_log_rd_addr;
    // bus arbitration (owner of each request)
    typedef enum logic [1:0] {
        OWN_CMD,
        OWN_TEST,
        OWN_IDLE
    } owner_t;
    owner_t sel;
    logic w_req_valid, w_req_ready;  // pod_idle
    bus_op_t        w_req_op;
    logic    [15:0] w_req_addr;
    logic    [ 7:0] w_req_wdata;
    logic cmd_active, pt_busy, idle_allow;
    owner_t own_q[4];
    logic [1:0] own_wp, own_rp;
    owner_t own_head;
    logic done_c, done_t, done_i;
    msg_data_t cfg_w0, cfg_w1, cfg_w2;
    logic idle_set, sig_set;
    logic [31:0] idle_w0, idle_w1, idle_w2, idle_w3;
    logic bus_sample, pass_end;
    logic [15:0] cyc_addr;
    logic [31:0] sig_w0, sig_w1, sig_w2, sig_w3;
    logic [31:0] pins_s1, pins_s;  // {ctrl, D, A}
    logic [5:0] in_s1, in_s;  // {probe, /BUSREQ, /RESET, /NMI, /INT, /WAIT}
    logic [38:0] pin_act;  // GET_PINS activity, bits as {w2[6:0], w1[7:0], w0[23:0]}
    logic        pins_snap;  // pod_cmd captures the GET_PINS words on this clock
    logic        tgt_level;
    logic pt_done, pt_aborted;
    logic [31:0] pt_low, pt_high, pt_first_read;
    logic [7:0] pt_nfail, pt_first_k;
    logic       pt_start;

    // Target inputs sampled just before each target edge (shared by the bus masters)
    logic [7:0] data_s;
    logic wait_n_s, int_n_s, nmi_n_s, reset_n_s, busreq_n_s;
    tgt_sample #(
        .pWIDTH(13)
    ) u_tgt_sample (
        .i_clk (i_clk),
        .i_pins({i_busreq_n, i_reset_n, i_nmi_n, i_int_n, i_wait_n, i_data}),
        .o_tap ({busreq_n_s, reset_n_s, nmi_n_s, int_n_s, wait_n_s, data_s})
    );

    // z80_bus pin outputs (muxed with the CPU core below)
    logic [15:0] b_addr;
    logic [ 7:0] b_data;
    logic b_data_oe, b_m1_n, b_mreq_n, b_iorq_n, b_rd_n, b_wr_n, b_rfsh_n;

    z80_bus u_z80_bus (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_ce_rise     (ce_rise),
        .i_ce_fall     (ce_fall),
        .i_clk_lost    (tgt_lost),
        .i_req_valid   (req_valid),
        .o_req_ready   (req_ready_raw),
        .i_req_op      (req_op),
        .i_req_addr    (req_addr),
        .i_req_wdata   (req_wdata),
        .i_max_waits   (max_waits),
        .i_ireg        (ireg),
        .o_done        (done),
        .o_rdata       (rdata),
        .o_waits       (waits),
        .o_wait_timeout(wait_timeout),
        .o_clk_lost    (clk_lost),
        .o_busy        (bus_busy),
        .o_tstate      (),
        .o_rreg        (),
        .o_sample      (bus_sample),
        .o_cyc_addr    (cyc_addr),
        .o_addr        (b_addr),
        .o_data        (b_data),
        .o_data_oe     (b_data_oe),
        .o_m1_n        (b_m1_n),
        .o_mreq_n      (b_mreq_n),
        .o_iorq_n      (b_iorq_n),
        .o_rd_n        (b_rd_n),
        .o_wr_n        (b_wr_n),
        .o_rfsh_n      (b_rfsh_n),
        .i_data_s      (data_s),
        .i_wait_n_s    (wait_n_s)
    );

    // ────────────────────────────────────────────────
    // Command dispatcher
    // ────────────────────────────────────────────────
    pod_cmd #(
        .pCLK_HZ     (pCLK_HZ),
        .pHAS_UPDATER(pHAS_UPDATER)
    ) u_pod_cmd (
        .i_clk             (i_clk),
        .i_rst_n           (i_rst_n),
        .i_fw_version      (i_fw_version),
        .i_git_hash        (i_git_hash),
        .i_tgt_pwr_ok      (i_tgt_pwr_ok),
        .i_tgt_mv          (i_tgt_mv),
        .i_cmd_valid       (cmd_valid),
        .i_cmd_hdr         (cmd_hdr),
        .o_cmd_complete    (cmd_complete),
        .o_cmd_rd_addr     (cmd_rd_addr),
        .i_cmd_rd_data     (cmd_rd_data),
        .o_rsp_wr_en       (rsp_wr_en),
        .o_rsp_wr_addr     (rsp_wr_addr),
        .o_rsp_wr_data     (rsp_wr_data),
        .o_rsp_hdr         (rsp_hdr),
        .o_rsp_ready       (rsp_ready),
        .i_rsp_sent        (rsp_sent),
        .i_rx_error_count  (rx_error_count),
        .i_cmd_error_count (cmd_error_count),
        .i_rsp_error_count (rsp_error_count),
        .o_clk_src         (clk_src),
        .o_nco_step        (nco_step),
        .o_loss_timeout    (loss_timeout),
        .o_clk_clear       (clk_clear),
        .i_tgt_present     (o_tgt_present),
        .i_src_internal    (o_src_internal),
        .i_glitch_count    (glitch_count),
        .i_loss_count      (loss_count),
        .i_meas_valid      (meas_valid),
        .i_period_avg      (period_avg),
        .i_high_avg        (high_avg),
        .i_low_avg         (low_avg),
        .i_period_min      (period_min),
        .i_period_max      (period_max),
        .o_max_waits       (max_waits),
        .o_ireg            (ireg),
        .o_bus_req_valid   (c_req_valid),
        .i_bus_req_ready   (req_ready && (sel == OWN_CMD)),
        .o_bus_req_op      (c_req_op),
        .o_bus_req_addr    (c_req_addr),
        .o_bus_req_wdata   (c_req_wdata),
        .i_bus_done        (done_c),
        .i_bus_rdata       (rdata),
        .i_bus_waits       (waits),
        .i_bus_wait_timeout(wait_timeout),
        .i_bus_clk_lost    (clk_lost),
        .o_test_start      (t_start),
        .o_test_kind       (t_kind),
        .o_test_base       (t_base),
        .o_test_count      (t_count),
        .o_test_space      (t_space),
        .o_test_fixed      (t_fixed),
        .o_test_passes     (t_passes),
        .o_test_ram_tests  (t_ram_tests),
        .o_test_stop_on_err(t_stop_on_err),
        .o_test_seed       (t_seed),
        .o_test_wvalue     (t_wvalue),
        .o_test_walt       (t_walt),
        .o_test_stop       (t_stop),
        .i_test_busy       (test_busy),
        .i_test_kind       (ts_kind),
        .i_test_done       (ts_done),
        .i_test_err_stopped(ts_err_stopped),
        .i_test_crc_changed(ts_crc_changed),
        .i_test_passes     (ts_passes),
        .i_test_err_count  (ts_err_count),
        .i_test_first_err  (ts_first_err),
        .i_test_last_err   (ts_last_err),
        .i_test_crc_last   (ts_crc_last),
        .i_test_crc_first  (ts_crc_first),
        .i_test_bs         (ts_bs),
        .i_test_log_count  (ts_log_count),
        .o_test_log_rd_addr(ts_log_rd_addr),
        .i_test_log_rd_data(ts_log_rd_data),
        .i_pins_w0         ({8'd0, pins_s[23:0]}),
        .i_pins_w1         ({24'd0, pins_s[31:24]}),
        .i_pins_w2         ({25'd0, in_s[5], tgt_level, in_s[4:0]}),
        .i_pins_w3         ({8'd0, pin_act[23:0]}),
        .i_pins_w4         ({24'd0, pin_act[31:24]}),
        .i_pins_w5         ({25'd0, pin_act[38:32]}),
        .o_pins_snap       (pins_snap),
        .o_cfg_w0          (cfg_w0),
        .o_cfg_w1          (cfg_w1),
        .o_cfg_w2          (cfg_w2),
        .o_idle_set        (idle_set),
        .i_idle_w0         (idle_w0),
        .i_idle_w1         (idle_w1),
        .i_idle_w2         (idle_w2),
        .i_idle_w3         (idle_w3),
        .o_sig_set         (sig_set),
        .i_sig_w0          (sig_w0),
        .i_sig_w1          (sig_w1),
        .i_sig_w2          (sig_w2),
        .i_sig_w3          (sig_w3),
        .o_pt_start        (pt_start),
        .i_pt_done         (pt_done),
        .i_pt_aborted      (pt_aborted),
        .i_pt_w0           (pt_low),
        .i_pt_w1           (pt_high),
        .i_pt_w2           ({16'd0, pt_first_k, pt_nfail}),
        .i_pt_w3           (pt_first_read),
        .i_bus_busy        (bus_busy),
        .o_run_pulse_reset (run_pulse_reset),
        .o_run_out0_cmos   (run_out0_cmos),
        .i_run_busy        (run_active),
        .i_run_w           (run_w),
        .i_regs_w          (regs_w),
        .o_enter_updater   (o_enter_updater),
        .o_active          (cmd_active),
        .o_mode            (o_mode)
    );

    // ────────────────────────────────────────────────
    // Background test engine; owns the bus while busy
    // ────────────────────────────────────────────────
    pod_test u_pod_test (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_start       (t_start),
        .i_kind        (t_kind),
        .i_base        (t_base),
        .i_count       (t_count),
        .i_space       (t_space),
        .i_fixed       (t_fixed),
        .i_passes      (t_passes),
        .i_ram_tests   (t_ram_tests),
        .i_stop_on_err (t_stop_on_err),
        .i_seed        (t_seed),
        .i_wvalue      (t_wvalue),
        .i_walt        (t_walt),
        .i_stop        (t_stop),
        .i_src_internal(o_src_internal),
        .o_busy        (test_busy),
        .o_kind        (ts_kind),
        .o_done        (ts_done),
        .o_err_stopped (ts_err_stopped),
        .o_crc_changed (ts_crc_changed),
        .o_passes      (ts_passes),
        .o_pass_end    (pass_end),
        .o_err_count   (ts_err_count),
        .o_first_err   (ts_first_err),
        .o_last_err    (ts_last_err),
        .o_crc_last    (ts_crc_last),
        .o_crc_first   (ts_crc_first),
        .o_bs          (ts_bs),
        .o_log_count   (ts_log_count),
        .i_log_rd_addr (ts_log_rd_addr),
        .o_log_rd_data (ts_log_rd_data),
        .o_req_valid   (t_req_valid),
        .i_req_ready   (req_ready && (sel == OWN_TEST)),
        .o_req_op      (t_req_op),
        .o_req_addr    (t_req_addr),
        .o_req_wdata   (t_req_wdata),
        .i_done        (done_t),
        .i_rdata       (rdata),
        .i_waits       (waits),
        .i_wait_timeout(wait_timeout),
        .i_clk_lost    (clk_lost)
    );

    // ────────────────────────────────────────────────
    // Bus arbitration
    // ────────────────────────────────────────────────
    // pod_cmd rejects bus commands (ERR_BUSY) while a test runs, and pod_idle only runs with no
    // command and no test, so the master is fixed while it issues requests.

    assign sel = test_busy ? OWN_TEST : cmd_active ? OWN_CMD : OWN_IDLE;

    // no new bus cycles while RUN owns the pins (pod_cmd answers bus commands WRONG_MODE / BUSY,
    // SET_MODE answers BUSY while a test runs; this covers the clocks around the mode change)
    logic req_valid_m;

    assign req_valid = req_valid_m && !run_active;
    assign req_ready = req_ready_raw && !run_active;

    always_comb begin
        case (sel)
            OWN_TEST: begin
                req_valid_m = t_req_valid;
                req_op      = t_req_op;
                req_addr    = t_req_addr;
                req_wdata   = t_req_wdata;
            end
            OWN_CMD: begin
                req_valid_m = c_req_valid;
                req_op      = c_req_op;
                req_addr    = c_req_addr;
                req_wdata   = c_req_wdata;
            end
            default: begin
                req_valid_m = w_req_valid;
                req_op      = w_req_op;
                req_addr    = w_req_addr;
                req_wdata   = w_req_wdata;
            end
        endcase
    end
    assign w_req_ready = req_ready && (sel == OWN_IDLE);

    // owner of each request in flight (z80_bus holds at most two: the active and a pending one)

    assign own_head    = own_q[own_rp];
    assign done_c      = done && (own_head == OWN_CMD);
    assign done_t      = done && (own_head == OWN_TEST);
    assign done_i      = done && (own_head == OWN_IDLE);

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            own_wp <= '0;
            own_rp <= '0;
        end else begin
            if (req_valid && req_ready) begin
                own_q[own_wp] <= sel;
                own_wp        <= own_wp + 1'b1;
            end
            if (done) begin
                own_rp <= own_rp + 1'b1;
            end
        end
    end

    // ────────────────────────────────────────────────
    // Idle behaviours
    // ────────────────────────────────────────────────

    assign
        idle_allow = (o_mode == MODE_TEST) && !cmd_active && !test_busy && !pt_busy && !run_active;

    pod_idle #(
        .pCLK_HZ(pCLK_HZ)
    ) u_pod_idle (
        .i_clk      (i_clk),
        .i_rst_n    (i_rst_n),
        .i_set      (idle_set),
        .i_w0       (cfg_w0),
        .i_w1       (cfg_w1),
        .i_w2       (cfg_w2),
        .o_w0       (idle_w0),
        .o_w1       (idle_w1),
        .o_w2       (idle_w2),
        .o_w3       (idle_w3),
        .i_allow    (idle_allow),
        .o_req_valid(w_req_valid),
        .i_req_ready(w_req_ready),
        .o_req_op   (w_req_op),
        .o_req_addr (w_req_addr),
        .o_req_wdata(w_req_wdata),
        .i_done     (done_i)
    );

    // ────────────────────────────────────────────────
    // Signature analysis
    // ────────────────────────────────────────────────

    pod_sig u_pod_sig (
        .i_clk       (i_clk),
        .i_rst_n     (i_rst_n),
        .i_set       (sig_set),
        .i_w0        (cfg_w0),
        .i_w1        (cfg_w1),
        .i_w2        (cfg_w2),
        .i_probe     (i_probe),
        .i_strobe    (bus_sample),
        .i_qual      (own_head == OWN_TEST),
        .i_addr      (cyc_addr),
        .i_test_start(t_start),
        .i_pass_end  (pass_end),
        .i_test_busy (test_busy),
        .o_w0        (sig_w0),
        .o_w1        (sig_w1),
        .o_w2        (sig_w2),
        .o_w3        (sig_w3)
    );

    // ────────────────────────────────────────────────
    // RUN mode: CPU core and its control
    // ────────────────────────────────────────────────

    run_ctl #(
        .pCLK_HZ        (pCLK_HZ),
        .pRESET_PULSE_MS(pRUN_RESET_MS)
    ) u_run_ctl (
        .i_clk        (i_clk),
        .i_rst_n      (i_rst_n),
        .i_run        (o_mode == MODE_RUN),
        .i_pulse_reset(run_pulse_reset),
        .i_bus_idle   (!bus_busy),
        .i_ce_rise    (ce_rise),
        .i_ce_fall    (ce_fall),
        .i_tgt_present(o_tgt_present),
        .i_tgt_lost   (tgt_lost),
        .i_glitch     (glitch),
        .i_max_waits  (max_waits),
        .i_reset_n_s  (reset_n_s),
        .i_wait_n_s   (wait_n_s),
        .i_nmi_n_s    (nmi_n_s),
        .i_addr       (c_addr),
        .i_m1_n       (c_m1_n),
        .i_mreq_n     (c_mreq_n),
        .i_iorq_n     (c_iorq_n),
        .i_rd_n       (c_rd_n),
        .i_wr_n       (c_wr_n),
        .i_rfsh_n     (c_rfsh_n),
        .i_halt_n     (c_halt_n),
        .i_busak_n    (c_core_busak_n),
        .i_tstate     (c_tstate),
        .i_reg        (c_reg),
        .o_active     (run_active),
        .o_sel_cpu    (sel_cpu),
        .o_core_rst_n (core_rst_n),
        .o_ce_rise    (run_ce_rise),
        .o_ce_fall    (run_ce_fall),
        .o_tgt_reset  (o_tgt_reset),
        .o_run_w      (run_w),
        .o_regs_w     (regs_w)
    );

    cpu_z80 u_cpu_z80 (
        .i_clk         (i_clk),
        .i_rst_n       (i_rst_n),
        .i_core_rst_n  (core_rst_n),
        .i_ce_rise     (run_ce_rise),
        .i_ce_fall     (run_ce_fall),
        .i_out0_cmos   (run_out0_cmos),
        .i_data_s      (data_s),
        .i_wait_n_s    (wait_n_s),
        .i_int_n_s     (int_n_s),
        .i_nmi_n_s     (nmi_n_s),
        .i_busreq_n_s  (busreq_n_s),
        .o_addr        (c_addr),
        .o_data        (c_data),
        .o_data_oe     (c_data_oe),
        .o_m1_n        (c_m1_n),
        .o_mreq_n      (c_mreq_n),
        .o_iorq_n      (c_iorq_n),
        .o_rd_n        (c_rd_n),
        .o_wr_n        (c_wr_n),
        .o_rfsh_n      (c_rfsh_n),
        .o_halt_n      (c_halt_n),
        .o_busak_n     (c_busak_n),
        .o_bus_float   (c_bus_float),
        .i_bus_released(c_bus_float && i_xlat_ready[1] && i_xlat_ready[2]),
        .o_core_busak_n(c_core_busak_n),
        .o_mcycle      (),
        .o_tstate      (c_tstate),
        .o_reg         (c_reg)
    );

    // Pin mux: run_ctl switches only while z80_bus is idle and at the end of a CPU machine cycle
    always_comb begin
        if (sel_cpu) begin
            o_addr      = c_addr;
            o_data      = c_data;
            o_data_oe   = c_data_oe;
            o_m1_n      = c_m1_n;
            o_mreq_n    = c_mreq_n;
            o_iorq_n    = c_iorq_n;
            o_rd_n      = c_rd_n;
            o_wr_n      = c_wr_n;
            o_rfsh_n    = c_rfsh_n;
            o_halt_n    = c_halt_n;
            o_busak_n   = c_busak_n;
            o_bus_float = c_bus_float;
        end else begin
            o_addr      = b_addr;
            o_data      = b_data;
            o_data_oe   = b_data_oe;
            o_m1_n      = b_m1_n;
            o_mreq_n    = b_mreq_n;
            o_iorq_n    = b_iorq_n;
            o_rd_n      = b_rd_n;
            o_wr_n      = b_wr_n;
            o_rfsh_n    = b_rfsh_n;
            o_halt_n    = 1'b1;
            o_busak_n   = 1'b1;
            o_bus_float = 1'b0;
        end
    end

    // ────────────────────────────────────────────────
    // Pin levels (GET_PINS) and pin test
    // ────────────────────────────────────────────────
    // 2-flop synchronizers; the pads are asynchronous to sys_clk whatever drives them

    always_ff @(posedge i_clk) begin
        pins_s1 <= {i_pad_ctrl, i_data, i_pad_addr};
        pins_s  <= pins_s1;
        in_s1   <= {i_probe, i_busreq_n, i_reset_n, i_nmi_n, i_int_n, i_wait_n};
        in_s    <= in_s1;
    end

    // Pin activity (GET_PINS w3-w5): a line is "toggling" when its synchronized level changed since
    // the previous GET_PINS, counting only changes in about the last pPIN_ACT_CYCLES. Two banks of
    // half a window each: act_new collects changes in the current half, act_old holds the previous
    // half. Every half window the banks shift, so a change is reported for between half and the
    // whole window after it happened. The clock that captures the response words starts afresh.
    localparam int lpACT_HALF = pPIN_ACT_CYCLES / 2;
    localparam int lpACT_TW   = $clog2(lpACT_HALF + 1);

    logic [38:0] lvl, lvl_d, chg, act_new, act_old;
    logic [lpACT_TW-1:0] act_tmr;

    assign lvl     = {in_s[5], tgt_level, in_s[4:0], pins_s};
    assign chg     = lvl ^ lvl_d;
    assign pin_act = act_new | act_old;

    always_ff @(posedge i_clk) begin
        lvl_d <= lvl;
        if (!i_rst_n) begin
            act_new <= '0;
            act_old <= '0;
            act_tmr <= lpACT_TW'(lpACT_HALF - 1);
        end else begin
            if (act_tmr == '0) begin
                act_tmr <= lpACT_TW'(lpACT_HALF - 1);
            end else begin
                act_tmr <= act_tmr - 1'b1;
            end
            if (pins_snap) begin
                act_new <= chg;
                act_old <= '0;
            end else if (act_tmr == '0) begin
                act_new <= chg;
                act_old <= act_new;
            end else begin
                act_new <= act_new | chg;
            end
        end
    end

    pin_test u_pin_test (
        .i_clk       (i_clk),
        .i_rst_n     (i_rst_n),
        .i_start     (pt_start),
        .i_enable    (i_tgt_pwr_ok),
        .o_busy      (pt_busy),
        .o_done      (pt_done),
        .o_aborted   (pt_aborted),
        .o_active    (o_pt_active),
        .o_drive     (o_pt_drive),
        .o_value     (o_pt_value),
        .i_ready     (i_xlat_ready),
        .i_pins      (pins_s),
        .o_low       (pt_low),
        .o_high      (pt_high),
        .o_nfail     (pt_nfail),
        .o_first_k   (pt_first_k),
        .o_first_read(pt_first_read)
    );

endmodule

`default_nettype wire
