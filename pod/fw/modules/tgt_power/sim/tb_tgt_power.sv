`timescale 1ns / 1ps
`default_nettype none

// Testbench for tgt_power. A behavioral ADC (Modular ADC control-core streams) converts every
// 1 us while the command is valid: code = V_target / 3 / 3.3 V * 4096, +/- 2 LSB noise. Checks:
//   - conversion accuracy at several voltages (within 15 mV);
//   - power good only after pSETTLE_CYCLES above pON_MV, never before;
//   - a dip below pON_MV while settling restarts the settle time;
//   - hysteresis: stays on between the thresholds, drops at the first average below pOFF_MV,
//     does not come on between the thresholds.
module tb_tgt_power;

    localparam int lpSETTLE = 20_000;  // 160 us

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 20_000_000;
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    int test_errors = 0;

    // ────────────────────────────────────────────────
    // ADC model
    // ────────────────────────────────────────────────
    real         v_tgt = 0.0;  // target supply, V
    logic        cmd_valid, cmd_sop, cmd_eop;
    logic [ 4:0] cmd_channel;
    logic        cmd_ready = 1'b0;
    logic        rsp_valid = 1'b0;
    logic [ 4:0] rsp_channel = '0;
    logic [11:0] rsp_data = '0;

    function automatic logic [11:0] adc_code(real v);
        real code;
        code = v / 3.0 / 3.3 * 4096.0 + real'($urandom_range(0, 4)) - 2.0;
        if (code < 0.0) return 12'd0;
        if (code > 4095.0) return 12'd4095;
        return 12'($rtoi(code + 0.5));
    endfunction

    int conv_cnt = 0;  // clocks into the current conversion; 0 = idle
    always @(posedge clk) begin
        rsp_valid <= 1'b0;
        cmd_ready <= 1'b0;
        if (conv_cnt == 0) begin
            if (cmd_valid) begin
                cmd_ready <= 1'b1;  // accepted; result 1 us later
                conv_cnt  <= 1;
            end
        end else if (conv_cnt == 124) begin
            rsp_valid   <= 1'b1;
            rsp_channel <= cmd_channel;
            rsp_data    <= adc_code(v_tgt);
            conv_cnt    <= 0;
        end else begin
            conv_cnt <= conv_cnt + 1;
        end
    end

    // ────────────────────────────────────────────────
    // DUT
    // ────────────────────────────────────────────────
    logic        valid, pwr_ok, update;
    logic [15:0] mv;

    tgt_power #(
        .pSETTLE_CYCLES(lpSETTLE)
    ) u_dut (
        .i_clk        (clk),
        .i_rst_n      (rst_n),
        .o_cmd_valid  (cmd_valid),
        .o_cmd_channel(cmd_channel),
        .o_cmd_sop    (cmd_sop),
        .o_cmd_eop    (cmd_eop),
        .i_cmd_ready  (cmd_ready),
        .i_rsp_valid  (rsp_valid),
        .i_rsp_channel(rsp_channel),
        .i_rsp_data   (rsp_data),
        .o_valid      (valid),
        .o_mv         (mv),
        .o_pwr_ok     (pwr_ok),
        .o_update     (update)
    );

    // ────────────────────────────────────────────────
    // Helpers
    // ────────────────────────────────────────────────
    task automatic wait_updates(input int k);
        repeat (k) @(posedge update);
        @(negedge clk);
    endtask

    task automatic check(input logic cond, input string msg);
        if (!cond) begin
            $display("%0t: ERROR %s (mv = %0d, ok = %0b)", $time, msg, mv, pwr_ok);
            test_errors++;
        end
    endtask

    task automatic check_mv(input real v);
        int exp_mv;
        exp_mv = $rtoi(v * 1000.0);
        check(int'(mv) >= exp_mv - 15 && int'(mv) <= exp_mv + 15, $sformatf("%0.3f V reads", v));
    endtask

    // time power good is first seen after the voltage rose
    longint t_rise, t_ok;
    real volts[8] = '{0.5, 1.0, 2.5, 3.3, 4.75, 5.0, 5.25, 5.5};

    initial begin
        $display("Starting tgt_power testbench");
        repeat (5) @(negedge clk);
        rst_n = 1'b1;

        $display("Test 1: target off");
        check(!valid, "valid before any average");
        wait_updates(2);
        check(valid, "not valid after an average");
        check_mv(0.0);
        check(!pwr_ok, "power good with the target off");

        $display("Test 2: accuracy");
        foreach (volts[i]) begin
            v_tgt = volts[i];
            wait_updates(3);
            check_mv(v_tgt);
            $display("    %0.2f V -> %0d mV", v_tgt, mv);
        end

        $display("Test 3: power good after the settle time");
        v_tgt = 0.0;
        wait_updates(3);
        check(!pwr_ok, "power good stuck on");
        v_tgt = 5.0;
        t_rise = $time;
        @(posedge pwr_ok);
        t_ok = $time;
        $display("    power good %0d ns after the rise", t_ok - t_rise);
        check(t_ok - t_rise >= longint'(lpSETTLE) * 8, "power good before the settle time");
        check(t_ok - t_rise <= longint'(lpSETTLE) * 8 + 40_000, "power good late");

        $display("Test 4: hysteresis while on");
        v_tgt = 4.4;
        wait_updates(5);
        check(pwr_ok, "dropped between the thresholds");
        v_tgt = 4.0;
        wait_updates(2);
        check(!pwr_ok, "still on below the off threshold");

        $display("Test 5: no turn-on between the thresholds");
        v_tgt = 4.4;
        repeat (lpSETTLE * 2) @(negedge clk);
        check(!pwr_ok, "came on between the thresholds");

        $display("Test 6: a dip while settling restarts the settle time");
        v_tgt = 5.0;
        repeat (lpSETTLE * 3 / 4) @(negedge clk);
        check(!pwr_ok, "on before the settle time");
        v_tgt = 4.4;
        wait_updates(2);
        v_tgt = 5.0;
        t_rise = $time;
        @(posedge pwr_ok);
        t_ok = $time;
        check(t_ok - t_rise >= longint'(lpSETTLE) * 8 - 40_000, "settle time not restarted");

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
