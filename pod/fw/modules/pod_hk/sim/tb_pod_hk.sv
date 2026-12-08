`timescale 1ns / 1ps
`default_nettype none

// Testbench for pod_hk. Open-drain bus with pull-ups and a sampled I2C slave model that answers
// for a TCA6408A-style expander (registers 0-3) and an ADS1015-style ADC (pointer, 16-bit
// config and conversion registers). Either device can be made absent (no ACK). Checks:
//   1. init: expander output port and configuration, ADC config and pointer
//   2. ADC codes reach o_adc_data (bits 15:4, negative clamped to 0)
//   3. a change of i_exp_out reaches the expander within two polls
//   4. ADC absent: NACKs counted, o_adc_ok low, no o_adc_valid, expander still updated;
//      ADC back: configured again and sampled
//   5. expander absent: same the other way round
//   6. periodic re-init rewrites a lost expander configuration
//   7. SCL low/high times >= 1.3 / 0.6 us, SDA never changes while SCL is high except START/STOP
module tb_pod_hk;

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 60_000_000;
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    int test_errors = 0;
    task automatic check(input logic ok, input string what);
        if (!ok) begin
            $display("%0t: ERROR: %s", $time, what);
            test_errors++;
        end
    endtask

    // ────────────────────────────────────────────────
    // DUT
    // ────────────────────────────────────────────────
    localparam logic [7:0] lpMASK = 8'h87;
    logic [7:0] exp_out = 8'h01;
    logic scl_oe, sda_oe, adc_valid, exp_ok, adc_ok;
    logic [11:0] adc_data;
    logic [7:0] exp_err, adc_err;
    logic s_sda_oe = 1'b0;  // slave pulls SDA low
    wire  scl = !scl_oe;
    wire  sda = !(sda_oe || s_sda_oe);

    pod_hk #(
        .pPOLL_HZ     (2_000),  // 500 us
        .pREINIT_L2   (4),
        .pEXP_OUT_MASK(lpMASK)
    ) u_dut (
        .i_clk      (clk),
        .i_rst_n    (rst_n),
        .i_exp_out  (exp_out),
        .o_scl_oe   (scl_oe),
        .o_sda_oe   (sda_oe),
        .i_sda      (sda),
        .o_adc_valid(adc_valid),
        .o_adc_data (adc_data),
        .o_exp_ok   (exp_ok),
        .o_adc_ok   (adc_ok),
        .o_exp_err  (exp_err),
        .o_adc_err  (adc_err)
    );

    // ────────────────────────────────────────────────
    // Slave model (sampled on clk)
    // ────────────────────────────────────────────────
    logic        exp_present = 1'b1;
    logic        adc_present = 1'b1;
    logic [ 7:0] exp_reg     [4];
    logic [ 7:0] exp_ptr = '0;
    logic [ 7:0] adc_ptr = '0;
    logic [15:0] adc_cfg = 16'h8583;  // power-on default
    logic [15:0] adc_conv = '0;
    int          adc_cfg_writes = 0;

    typedef enum {
        M_IDLE,
        M_ADDR,
        M_WDATA,
        M_RDATA
    } mstate_t;
    mstate_t       mst = M_IDLE;
    logic          prev_scl = 1'b1;
    logic          prev_sda = 1'b1;
    logic    [7:0] shift = '0;
    int            wb = 0;
    int            rb = 0;
    logic          first_fall = 1'b0;
    logic          sel_adc = 1'b0;  // addressed device
    int            nbyte = 0;  // data bytes in this write
    logic          mack = 1'b0;
    logic    [7:0] obyte = '0;
    logic    [1:0] rd_idx = '0;

    function automatic logic [7:0] rd_byte(input logic is_adc, input logic [1:0] idx);
        logic [15:0] v;
        if (!is_adc) return exp_reg[exp_ptr[1:0]];
        v = (adc_ptr == 8'h01) ? adc_cfg : adc_conv;
        return idx == 0 ? v[15:8] : v[7:0];
    endfunction

    initial begin
        exp_reg[0] = 8'h00;
        exp_reg[1] = 8'hFF;  // TCA6408A power-on: outputs high, all pins inputs
        exp_reg[2] = 8'h00;
        exp_reg[3] = 8'hFF;
    end

    always @(posedge clk) begin
        prev_scl <= scl;
        prev_sda <= sda;
        if (prev_scl && scl && prev_sda && !sda) begin  // START
            // pod_hk never uses a repeated START: SDA falling with SCL high mid-transfer is a bug
            if (rst_n) check(mst == M_IDLE, "START inside a transfer");
            mst        <= M_ADDR;
            wb         <= 0;
            first_fall <= 1'b1;
            s_sda_oe   <= 1'b0;
        end else if (prev_scl && scl && !prev_sda && sda) begin  // STOP
            if (rst_n) check(mst == M_IDLE || (mst == M_WDATA && wb == 0), "STOP inside a byte");
            mst      <= M_IDLE;
            s_sda_oe <= 1'b0;
        end else if (!prev_scl && scl) begin  // rising: sample
            if ((mst == M_ADDR || mst == M_WDATA) && wb < 8) shift <= {shift[6:0], sda};
            if (mst == M_RDATA && rb == 8) mack <= !sda;
        end else if (prev_scl && !scl) begin  // falling
            if (first_fall) begin
                first_fall <= 1'b0;
            end else if (mst == M_ADDR || mst == M_WDATA) begin
                if (wb < 7) begin
                    wb <= wb + 1;
                end else if (wb == 7) begin
                    wb <= 8;
                    if (mst == M_ADDR) begin
                        sel_adc <= shift[7:1] == 7'h48;
                        nbyte   <= 0;
                        s_sda_oe <= (shift[7:1] == 7'h20 && exp_present) ||
                            (shift[7:1] == 7'h48 && adc_present);
                    end else begin
                        s_sda_oe <= 1'b1;
                        if (!sel_adc) begin
                            if (nbyte == 0) exp_ptr <= shift;
                            else exp_reg[exp_ptr[1:0]] <= shift;
                        end else begin
                            if (nbyte == 0) adc_ptr <= shift;
                            else if (adc_ptr == 8'h01 && nbyte == 1) adc_cfg[15:8] <= shift;
                            else if (adc_ptr == 8'h01 && nbyte == 2) begin
                                adc_cfg[7:0] <= shift;
                                adc_cfg_writes <= adc_cfg_writes + 1;
                            end
                        end
                        nbyte <= nbyte + 1;
                    end
                end else begin  // end of the ACK clock
                    wb <= 0;
                    if (mst == M_ADDR && !s_sda_oe) begin
                        mst      <= M_IDLE;  // not for us
                        s_sda_oe <= 1'b0;
                    end else if (mst == M_ADDR && shift[0]) begin
                        mst      <= M_RDATA;
                        rb       <= 0;
                        rd_idx   <= 2'd1;
                        obyte    <= rd_byte(sel_adc, 2'd0);
                        s_sda_oe <= !rd_byte(sel_adc, 2'd0)[7];
                    end else begin
                        mst      <= M_WDATA;
                        s_sda_oe <= 1'b0;
                    end
                end
            end else if (mst == M_RDATA) begin
                if (rb < 7) begin
                    rb       <= rb + 1;
                    s_sda_oe <= !obyte[6-rb];
                end else if (rb == 7) begin
                    rb       <= 8;
                    s_sda_oe <= 1'b0;  // master's ACK
                end else begin
                    rb <= 0;
                    if (mack) begin
                        obyte    <= rd_byte(sel_adc, rd_idx);
                        s_sda_oe <= !rd_byte(sel_adc, rd_idx)[7];
                        rd_idx   <= rd_idx + 1'b1;
                    end else begin
                        mst      <= M_IDLE;
                        s_sda_oe <= 1'b0;
                    end
                end
            end
        end
    end

    // ────────────────────────────────────────────────
    // Bus timing monitor
    // ────────────────────────────────────────────────
    longint t_edge = 0;
    always @(posedge scl or negedge scl) begin
        if (rst_n && t_edge != 0) begin
            if (scl) check($time - t_edge >= 1300, "SCL low < 1.3 us");
            else check($time - t_edge >= 600, "SCL high < 0.6 us");
        end
        t_edge = $time;
    end

    // ADC samples seen
    int n_valid = 0;
    always @(posedge clk) if (adc_valid) n_valid <= n_valid + 1;

    task automatic polls(input int n);
        repeat (n) #(500_000);
    endtask

    task automatic expect_adc(input logic [15:0] conv, input logic [11:0] code);
        adc_conv = conv;
        polls(3);
        check(adc_data == code, $sformatf("adc_data %0d, expected %0d", adc_data, code));
    endtask

    // ────────────────────────────────────────────────
    // Tests
    // ────────────────────────────────────────────────
    int n0, e0;
    initial begin
        repeat (10) @(posedge clk);
        rst_n = 1;

        $display("Test 1: init");
        polls(3);
        check(exp_reg[3] == ~lpMASK, $sformatf("expander config %02h", exp_reg[3]));
        check(exp_reg[1] == 8'h01, $sformatf("expander output %02h", exp_reg[1]));
        check(adc_cfg == 16'h44E3, $sformatf("ADC config %04h", adc_cfg));
        check(adc_ptr == 8'h00, "ADC pointer not on the conversion register");
        check(exp_ok && adc_ok, "ok flags");
        check(exp_err == 0 && adc_err == 0, "NACKs counted with both present");

        $display("Test 2: ADC codes");
        expect_adc(16'h5B30, 12'h5B3);  // 1.459 V at the pin
        expect_adc(16'h0000, 12'h000);
        expect_adc(16'h7FF0, 12'h7FF);
        expect_adc(16'hFFF0, 12'h000);  // slightly negative
        check(n_valid > 0, "no o_adc_valid");

        $display("Test 3: expander output follows i_exp_out");
        exp_out = 8'h84;
        polls(2);
        check(exp_reg[1] == 8'h84, $sformatf("expander output %02h", exp_reg[1]));

        $display("Test 4: ADC absent");
        adc_present = 1'b0;
        polls(2);
        n0 = n_valid;
        e0 = int'(adc_err);
        exp_out = 8'h03;
        polls(4);
        check(int'(adc_err) > e0, "ADC NACKs not counted");
        check(!adc_ok, "o_adc_ok still set");
        check(n_valid == n0, "o_adc_valid without an ADC");
        check(exp_ok, "expander not ok");
        check(exp_reg[1] == 8'h03, "expander not updated while the ADC is missing");
        adc_cfg = 16'h8583;  // as after a power cycle
        adc_present = 1'b1;
        polls(4);
        check(adc_ok, "ADC not back");
        check(adc_cfg == 16'h44E3, "ADC not configured again");
        expect_adc(16'h1230, 12'h123);

        $display("Test 5: expander absent");
        exp_present = 1'b0;
        exp_out = 8'h80;
        polls(4);
        check(!exp_ok, "o_exp_ok still set");
        check(exp_err > 0, "expander NACKs not counted");
        expect_adc(16'h4560, 12'h456);
        exp_reg[3] = 8'hFF;  // power-on state
        exp_present = 1'b1;
        polls(4);
        check(exp_ok, "expander not back");
        check(exp_reg[3] == ~lpMASK && exp_reg[1] == 8'h80, "expander not configured again");

        $display("Test 6: periodic re-init");
        exp_reg[3] = 8'hFF;  // configuration lost, device still answers
        polls(20);           // 2**4 polls + slack
        check(exp_reg[3] == ~lpMASK, "configuration not rewritten");

        $display("");
        $display("Tests completed at %0t", $time);
        $display("┌──────────────────────────────┐");
        if (test_errors == 0) $display("│       PASS ─ All checks OK   │");
        else $display("│       FAIL ─ %0d errors      │", test_errors);
        $display("└──────────────────────────────┘");
        #100;
        $finish;
    end

endmodule

`default_nettype wire
