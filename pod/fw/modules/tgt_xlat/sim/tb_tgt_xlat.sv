`timescale 1ns / 1ps
`default_nettype none

// Testbench for tgt_xlat: random direction requests and enable drops on every group, for
// pGAP = 1 and pGAP = 3. Checkers run on every clock:
//   - the FPGA never drives a group whose translator is enabled toward the FPGA (DIR = 0);
//   - DIR changes only after OE_n has been high for >= pGAP clocks;
//   - OE_n falls only after DIR has been stable for >= pGAP clocks;
//   - the pad OE rises only after OE_n has been high for >= pGAP clocks;
//   - one clock after i_enable is low, every group is off (OE_n high, pad OE low);
//   - liveness: a request is complete 2 * pGAP clocks after the edge that first sees it, ending with the group on in that
//     direction, o_ready set and pad OE = DIR.
module tb_tgt_xlat;

    localparam int lpGROUPS = 5;

    logic clk = 0;
    logic rst_n = 0;
    always #4 clk = ~clk;  // 125 MHz

    localparam longint lpTB_TEST_TIMEOUT_NS = 5_000_000;
    initial begin
        #(lpTB_TEST_TIMEOUT_NS);
        $display("%0t: ERROR! Testbench timeout reached. Ending simulation.", $time);
        $display("│       FAIL ─ timeout         │");
        $finish;
    end

    int test_errors = 0;

    logic enable = 1'b0;
    logic [lpGROUPS-1:0] drive = '0;

    // ────────────────────────────────────────────────
    // DUTs: pGAP = 1 and pGAP = 3, same stimulus
    // ────────────────────────────────────────────────
    logic [lpGROUPS-1:0] dir1, oe_n1, pad1, rdy1;
    logic [lpGROUPS-1:0] dir3, oe_n3, pad3, rdy3;

    tgt_xlat #(
        .pGROUPS(lpGROUPS),
        .pGAP   (1)
    ) u_dut1 (
        .i_clk   (clk),
        .i_rst_n (rst_n),
        .i_enable(enable),
        .i_drive (drive),
        .o_dir   (dir1),
        .o_oe_n  (oe_n1),
        .o_pad_oe(pad1),
        .o_ready (rdy1)
    );

    tgt_xlat #(
        .pGROUPS(lpGROUPS),
        .pGAP   (3)
    ) u_dut3 (
        .i_clk   (clk),
        .i_rst_n (rst_n),
        .i_enable(enable),
        .i_drive (drive),
        .o_dir   (dir3),
        .o_oe_n  (oe_n3),
        .o_pad_oe(pad3),
        .o_ready (rdy3)
    );

    // ────────────────────────────────────────────────
    // Checkers
    // ────────────────────────────────────────────────
    // ages in clocks since the last change, per DUT and group
    int oe_hi_age1[lpGROUPS], dir_age1[lpGROUPS], oe_hi_age3[lpGROUPS], dir_age3[lpGROUPS];
    int stable_age;  // clocks since enable/drive last changed
    logic enable_d;
    logic [lpGROUPS-1:0] drive_d, dir1_d, oe_n1_d, pad1_d, dir3_d, oe_n3_d, pad3_d;

    task automatic check_one(input string name, input int gap, input logic [lpGROUPS-1:0] dir,
                             input logic [lpGROUPS-1:0] oe_n, input logic [lpGROUPS-1:0] pad,
                             input logic [lpGROUPS-1:0] rdy, input logic [lpGROUPS-1:0] dir_d,
                             input logic [lpGROUPS-1:0] oe_n_d, input logic [lpGROUPS-1:0] pad_d,
                             ref int oe_hi_age[lpGROUPS], ref int dir_age[lpGROUPS]);
        for (int g = 0; g < lpGROUPS; g++) begin
            if (pad[g] && !oe_n[g] && !dir[g]) begin
                $display("%0t: ERROR %s g%0d: FPGA drives into an enabled B->A translator", $time,
                         name, g);
                test_errors++;
            end
            if (pad[g] && !dir[g]) begin
                $display("%0t: ERROR %s g%0d: pad OE with DIR = B->A", $time, name, g);
                test_errors++;
            end
            if (dir[g] != dir_d[g] && !(oe_n_d[g] && oe_hi_age[g] >= gap)) begin
                $display("%0t: ERROR %s g%0d: DIR changed with OE_n high only %0d clocks", $time,
                         name, g, oe_hi_age[g]);
                test_errors++;
            end
            if (!oe_n[g] && oe_n_d[g] && dir_age[g] < gap) begin
                $display("%0t: ERROR %s g%0d: OE_n fell %0d clocks after DIR changed", $time,
                         name, g, dir_age[g]);
                test_errors++;
            end
            if (pad[g] && !pad_d[g] && !(oe_n_d[g] && oe_hi_age[g] >= gap)) begin
                $display("%0t: ERROR %s g%0d: pad OE rose with OE_n high only %0d clocks", $time,
                         name, g, oe_hi_age[g]);
                test_errors++;
            end
            if (rst_n && !enable_d && (!oe_n[g] || pad[g])) begin
                $display("%0t: ERROR %s g%0d: not off one clock after enable dropped", $time,
                         name, g);
                test_errors++;
            end
            if (enable && stable_age >= 2 * gap) begin
                if (oe_n[g] || dir[g] != drive[g] || !rdy[g] || pad[g] != dir[g]) begin
                    $display("%0t: ERROR %s g%0d: not settled after %0d clocks", $time, name, g,
                             stable_age);
                    test_errors++;
                end
            end
            // ages, including this clock's values
            oe_hi_age[g] = oe_n[g] ? (oe_n_d[g] ? oe_hi_age[g] + 1 : 1) : 0;
            dir_age[g]   = (dir[g] == dir_d[g]) ? dir_age[g] + 1 : 1;
        end
    endtask

    always @(posedge clk) begin
        #1;  // after the DUT registers update
        // clocks for which the DUT has seen the current request (it changes at negedges)
        stable_age = (enable == enable_d && drive == drive_d) ? stable_age + 1 : 0;
        check_one("gap1", 1, dir1, oe_n1, pad1, rdy1, dir1_d, oe_n1_d, pad1_d, oe_hi_age1,
                  dir_age1);
        check_one("gap3", 3, dir3, oe_n3, pad3, rdy3, dir3_d, oe_n3_d, pad3_d, oe_hi_age3,
                  dir_age3);
        enable_d   = enable;
        drive_d    = drive;
        dir1_d     = dir1;
        oe_n1_d    = oe_n1;
        pad1_d     = pad1;
        dir3_d     = dir3;
        oe_n3_d    = oe_n3;
        pad3_d     = pad3;
    end

    // ────────────────────────────────────────────────
    // Stimulus
    // ────────────────────────────────────────────────
    int n_settled = 0;

    initial begin
        $display("Starting tgt_xlat testbench");
        for (int g = 0; g < lpGROUPS; g++) begin
            oe_hi_age1[g] = 100;
            dir_age1[g]   = 100;
            oe_hi_age3[g] = 100;
            dir_age3[g]   = 100;
        end
        stable_age = 0;
        enable_d = 1'b0;
        drive_d = '0;
        {dir1_d, dir3_d, pad1_d, pad3_d} = '0;
        oe_n1_d = '1;
        oe_n3_d = '1;

        repeat (5) @(negedge clk);
        rst_n = 1'b1;

        $display("Test 1: enable with the board's normal directions");
        drive = 5'b01110;  // D read, A0-7/A8-15/CPU outputs driven, CPU inputs read
        enable = 1'b1;
        repeat (20) @(negedge clk);
        if (!(&rdy1) || !(&rdy3) || dir1 != drive || oe_n1 != '0) begin
            $display("%0t: ERROR not all groups ready after enable", $time);
            test_errors++;
        end

        $display("Test 2: data group write/read turnarounds at every spacing");
        for (int sp = 1; sp < 12; sp++) begin
            drive[0] = 1'b1;
            repeat (sp) @(negedge clk);
            drive[0] = 1'b0;
            repeat (sp) @(negedge clk);
        end
        repeat (20) @(negedge clk);

        $display("Test 3: random requests and enable drops");
        for (int k = 0; k < 20000; k++) begin
            if ($urandom_range(0, 99) < 3) enable = !enable;
            else if ($urandom_range(0, 99) < 30) drive = lpGROUPS'($urandom);
            if (stable_age >= 8 && enable) n_settled++;
            repeat ($urandom_range(1, 12)) @(negedge clk);
        end
        enable = 1'b1;
        repeat (20) @(negedge clk);
        $display("    %0d settled checkpoints", n_settled);

        $display("Test 4: disable turns everything off on the next clock");
        enable = 1'b0;
        @(negedge clk);
        if (oe_n1 != '1 || pad1 != '0 || oe_n3 != '1 || pad3 != '0) begin
            $display("%0t: ERROR groups still on after disable", $time);
            test_errors++;
        end
        repeat (5) @(negedge clk);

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
