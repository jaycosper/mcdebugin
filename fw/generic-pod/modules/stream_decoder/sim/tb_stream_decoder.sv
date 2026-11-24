`timescale 1ns / 1ps
`default_nettype none

module tb_stream_decoder;

    // ────────────────────────────────────────────────
    // Signals
    // ────────────────────────────────────────────────
    logic clk   = 0;
    logic rst_n = 0;

    protocol_pkg::rxtx_data_t data;
    logic wren;
    logic [7:0] wr_data;
    logic [7:0] error_count;
    logic link_locked = 1'b1;
    logic fifo_full = 1'b0;

    // ────────────────────────────────────────────────
    // DUT
    // ────────────────────────────────────────────────
    stream_decoder dut (
        .i_clk  (clk),
        .i_rst_n(rst_n),
        .i_link_locked (link_locked),
        .i_data (data),
        .i_fifo_full (fifo_full),
        .o_wren (wren),
        .o_wr_data (wr_data),
        .o_error_count (error_count)
    );

    // 100 MHz clock (just for style — not required for this DUT)
    localparam int CLK_FREQ_MHZ = 25;
    localparam int CLK_PERIOD_NS = 1000 / CLK_FREQ_MHZ;
    always #CLK_PERIOD_NS clk = ~clk;

    // ────────────────────────────────────────────────
    // Reset & stimulus
    // ────────────────────────────────────────────────
    protocol_pkg::rxtx_data_t test_data;

    initial begin
        $dumpfile("tb_stream_decoder.vcd");
        $dumpvars(0, tb_stream_decoder);

        // Reset phase
        rst_n = 0;
        repeat (4) @(negedge clk);
        rst_n = 1;
        repeat (4) @(negedge clk);

        $display("┌──────────────────────────────┐");
        $display("│   Starting self-check test   │");
        $display("└──────────────────────────────┘");

        // Test 1: all IDLE control characters (K28.5)
        $display("Test 1: all IDLE control characters (K28.5)");
        // load queue
        test_data = '{default:0, valid: 1'b1, is_k: 1'b1, data: 8'hBC}; // K28.5
        for (int i=0; i<8; i++) begin
            queue_in.push_back(test_data);
        end
        // clock DUT and check output
        repeat (16) @(negedge clk);
        if (queue_in.size() != 0) begin
            $display("ERROR: Expected input data to be read out but found %0d items remaining", queue_in.size());
            errors += queue_in.size();
        end
        if (queue_out.size() != 0) begin
            $display("ERROR: Expected no output for IDLE control characters, but found %0d items", queue_out.size());
            errors += queue_out.size();
        end

        repeat (10) @(negedge clk);
        // Test 2: all IDLE control characters (K28.5)
        $display("Test 2: Simple message stream (K28.1 followed by data bytes) and then IDLE characters");
        // load queue
        test_data = '{default:0, valid: 1'b1, is_k: 1'b1, data: 8'hBC}; // K28.5
        for (int i=0; i<2; i++) begin
            queue_in.push_back(test_data);
        end
        test_data = '{default:0, valid: 1'b1, is_k: 1'b1, data: 8'h3C}; // K28.1
        queue_in.push_back(test_data);
        for (int i=0; i<8; i++) begin
            test_data = '{default:0, valid: 1'b1, is_k: 1'b0, data: 8'(i+1)}; // data bytes
            queue_in.push_back(test_data);
        end
        test_data = '{default:0, valid: 1'b1, is_k: 1'b1, data: 8'hBC}; // K28.5
        for (int i=0; i<2; i++) begin
            queue_in.push_back(test_data);
        end
        // clock DUT and check output
        repeat (100) @(negedge clk);
        if (queue_in.size() != 0) begin
            $display("ERROR: Expected input data to be read out but found %0d items remaining", queue_in.size());
            errors += queue_in.size();
        end
        if (queue_out.size() != 8) begin
            $display("ERROR: Expected 8 items in output, but found %0d items", queue_out.size());
            errors += queue_out.size();
        end

        // Test 3: burst truncated mid-word -> padded to a word boundary
        repeat (10) @(negedge clk);
        $display("Test 3: Truncated burst (6 bytes) is padded with zeros to 8 bytes");
        queue_out.delete();
        err0 = error_count;
        push_idle(2);
        push_start();
        for (int i = 0; i < 6; i++) push_byte(8'(8'h10 + i));
        push_idle(4);
        repeat (40) @(negedge clk);
        expect_bytes('{8'h10, 8'h11, 8'h12, 8'h13, 8'h14, 8'h15, 8'h00, 8'h00});
        if (error_count == err0) begin
            $display("ERROR: truncated burst was not counted in o_error_count");
            errors++;
        end

        // Test 4: symbol with an 8b10b error inside a burst is still written (keeps the length)
        repeat (10) @(negedge clk);
        $display("Test 4: Errored symbol inside a burst keeps the message length");
        queue_out.delete();
        push_start();
        for (int i = 0; i < 4; i++) begin
            test_data = '{default:0, valid: 1'b1, is_k: 1'b0, data: 8'(8'h20 + i)};
            if (i == 2) test_data.code_err = 1'b1;
            queue_in.push_back(test_data);
        end
        push_idle(4);
        repeat (40) @(negedge clk);
        expect_bytes('{8'h20, 8'h21, 8'h22, 8'h23});

        // Test 5: nothing is written while unlocked; losing lock mid-burst pads the word
        repeat (10) @(negedge clk);
        $display("Test 5: Ignored while unlocked; lock lost mid-burst is padded");
        queue_out.delete();
        link_locked = 1'b0;
        push_start();
        for (int i = 0; i < 4; i++) push_byte(8'(8'h30 + i));
        push_idle(2);
        repeat (20) @(negedge clk);
        expect_bytes('{});
        link_locked = 1'b1;
        push_start();
        for (int i = 0; i < 3; i++) push_byte(8'(8'h40 + i));
        while (queue_in.size() != 0) @(negedge clk);
        link_locked = 1'b0;  // lock drops while the burst is still going
        for (int i = 0; i < 4; i++) push_byte(8'(8'h50 + i));
        repeat (20) @(negedge clk);
        link_locked = 1'b1;
        push_idle(4);
        repeat (20) @(negedge clk);
        expect_bytes('{8'h40, 8'h41, 8'h42, 8'h00});

        // Test 6: a write dropped because the FIFO is full does not shift later words
        repeat (10) @(negedge clk);
        $display("Test 6: Write dropped on FIFO full is re-padded to a word boundary");
        queue_out.delete();
        push_start();
        for (int i = 0; i < 8; i++) push_byte(8'(8'h60 + i));
        push_idle(6);
        while (!wren) @(negedge clk);
        repeat (2) @(negedge clk);
        fifo_full = 1'b1;  // exactly one write lands while full
        @(negedge clk);
        fifo_full = 1'b0;
        repeat (40) @(negedge clk);
        if (queue_out.size() != 8) begin
            $display("ERROR: Expected 8 accepted bytes (7 data + 1 pad), found %0d", queue_out.size());
            errors++;
        end

        // repeat (8) begin
        //     i_in = #1 ~i_in;
        //     @(posedge clk);
        //     check_output();
        // end

        // // Test pattern 2: random-like sequence
        // $display("Test 2: pseudo-random sequence");
        // for (int i = 0; i < 32; i++) begin
        //     i_in = #1 1'($random & 32'h1);     // LSB of random
        //     @(posedge clk);
        //     check_output();
        // end

        // // Test pattern 3: long stable periods
        // $display("Test 3: long stable values");
        // i_in = #1 0; repeat (20) @(posedge clk); check_output();
        // i_in = #1 1; repeat (20) @(posedge clk); check_output();
        // i_in = #1 0; repeat (10) @(posedge clk); check_output();

        // Final report
        $display("");
        $display("┌──────────────────────────────┐");
        if (errors == 0)
            $display("│       PASS ─ All checks OK   │");
        else
            $display("│       FAIL ─ %0d errors      │", errors);
        $display("└──────────────────────────────┘");

        #100;
        $finish;
    end

    // ────────────────────────────────────────────────
    // Self-checking logic
    // ────────────────────────────────────────────────
    int errors = 0;
    protocol_pkg::rxtx_data_t queue_in [$];
    logic [7:0] queue_out [$];

    always_ff @(negedge clk) begin
        if (queue_in.size() > 0) begin
            data <= queue_in.pop_front();
        end
    end

    // models the FIFO: a write presented while full is not accepted
    always_ff @(posedge clk) begin
        if (wren && !fifo_full) begin
            queue_out.push_back(wr_data);
        end
    end

    logic [7:0] err0;

    function automatic void push_idle(int n);
        for (int i = 0; i < n; i++) queue_in.push_back('{default:0, valid: 1'b1, is_k: 1'b1, data: 8'hBC});
    endfunction

    function automatic void push_start();
        queue_in.push_back('{default:0, valid: 1'b1, is_k: 1'b1, data: 8'h3C});
    endfunction

    function automatic void push_byte(logic [7:0] b);
        queue_in.push_back('{default:0, valid: 1'b1, is_k: 1'b0, data: b});
    endfunction

    function automatic void expect_bytes(logic [7:0] exp[]);
        if (queue_out.size() != exp.size()) begin
            $display("ERROR: Expected %0d output bytes, found %0d", exp.size(), queue_out.size());
            errors++;
            return;
        end
        foreach (exp[i]) begin
            if (queue_out[i] !== exp[i]) begin
                $display("ERROR: Output byte %0d: expected %h, got %h", i, exp[i], queue_out[i]);
                errors++;
            end
        end
    endfunction

    // protocol_pkg::rxtx_data_t test_data_2 [0:7] = '{
    //     '{valid: 1'b1, is_k: 1'b1, data: 8'hBC}, // MESSAGE_START
    //     '{valid: 1'b1, is_k: 1'b0, data: 8'h55}, // data byte 1
    //     '{valid: 1'b1, is_k: 1'b0, data: 8'hAA}, // data byte 2
    //     '{valid: 1'b1, is_k: 1'b0, data: 8'hFF}, // data byte 3
    //     '{valid: 1'b1, is_k: 1'b0, data: 8'h00}, // data byte 4
    //     '{valid: 1'b1, is_k: 1'b0, data: 8'h7E}, // data byte 5
    //     '{valid: 1'b1, is_k: 1'b0, data: 8'h81}, // data byte 6
    //     '{valid: 1'b1, is_k: 1'b0, data: 8'h42}  // data byte 7
    // };


    // task automatic check_output();
    //     @(negedge clk);  // check just before next edge (combinational delay model)
    //     if (o_wr_data !== i_data.data) begin
    //         $display("ERROR at time %0t:\ti_data.data=%b  o_wr_data=%b  (expected %b)",
    //                  $time, i_data.data, o_wr_data, i_data.data);
    //         errors++;
    //     end
    // endtask

    // // Optional: concurrent assertion (modern simulators)
    // assert property (@(posedge clk) disable iff (!rst_n)
    //     o_out == i_in)
    //     else $error("Combinational path failed: o_out != i_in");

endmodule
