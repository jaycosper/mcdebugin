`timescale 1ns / 1ps
`default_nettype none

import protocol_pkg::*;

module msg_decoder #(
    // sys_clk cycles to wait for the next word of a message before dropping it
    parameter int pWORD_TIMEOUT = 256
) (
    input wire i_clk,
    input wire i_rst_n,

    // Input message interface
    input  wire                        i_msg_rdy,
    input  wire  [pMSG_DATA_WIDTH-1:0] i_msg,
    output logic                       o_msg_ack,

    // command output
    output cmd_rsp_t o_cmd,
    output logic     o_cmd_valid,
    input  wire      i_cmd_complete
);

    // State machine for decoding incoming messages
    // Once locked, data transmission is expected to be stable
    typedef enum logic [2:0] {
        stIDLE,
        stHEADER,
        stPAYLOAD,
        stCRC,
        stCHECKCRC
    } state_t;
    state_t nstate, cstate;

    cmd_rsp_t cmd;
    logic latch_hdr, latch_payload, latch_crc;
    logic set_cmd_in_progress, clear_cmd_in_progress, cmd_in_progress;
    crc_t crc_calc;  // running CRC over header + payload words

    // Each accepted word is registered with what it is (header/payload slot/CRC) and applied to
    // cmd and crc_calc on the following cycle, keeping the FIFO RAM output off the CRC and
    // payload write-enable paths (125 MHz timing)
    localparam int lpIDX_W = $clog2(pMAX_PAYLOAD_DW);
    msg_data_t msg_q;
    header_t   msg_q_hdr;
    logic latch_hdr_q, latch_payload_q, latch_crc_q;
    logic [lpIDX_W-1:0] payload_idx_q;
    assign msg_q_hdr = header_t'(msg_q);

    // State transition logic
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            cstate <= stIDLE;
        end else begin
            cstate <= nstate;
        end
    end

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            cmd.hdr         <= '0;
            cmd.crc         <= '0;
            cmd_in_progress <= 1'b0;
            crc_calc        <= pCRC_INIT;
        end else begin
            if (latch_hdr_q) begin
                cmd.hdr  <= msg_q;  // latch header
                crc_calc <= crc32_update(pCRC_INIT, msg_q);
            end
            if (latch_payload_q) begin
                cmd.payload[payload_idx_q] <= msg_q;  // latch payload data
                crc_calc                   <= crc32_update(crc_calc, msg_q);
            end
            if (latch_crc_q) begin
                cmd.crc <= msg_q;  // latch CRC
            end
            if (set_cmd_in_progress) begin
                cmd_in_progress <= 1'b1;  // set command ready after CRC check
            end
            if (clear_cmd_in_progress) begin
                cmd_in_progress <= 1'b0;  // clear command ready after processing
            end
        end
    end
    // Counter logic for counting payload data words
    logic reset_cntr, inc_cntr;
    logic [pPAYLOAD_LENGTH_WIDTH-1:0] payload_cntr;

    // Input word register (see above)
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            latch_hdr_q     <= 1'b0;
            latch_payload_q <= 1'b0;
            latch_crc_q     <= 1'b0;
        end else begin
            latch_hdr_q     <= latch_hdr;
            latch_payload_q <= latch_payload;
            latch_crc_q     <= latch_crc;
        end
        if (o_msg_ack && i_msg_rdy) begin
            msg_q <= i_msg;
        end
        payload_idx_q <= payload_cntr[lpIDX_W-1:0];
    end

    always_ff @(posedge i_clk) begin
        if (reset_cntr) begin
            payload_cntr <= 'h0;
        end else if (inc_cntr) begin
            payload_cntr <= payload_cntr + 1'b1;
        end
    end

    // Inter-word timeout. A message's words arrive back to back (about one per 20 sys_clk at the
    // line rate), so a long gap mid-message means the rest was lost upstream (truncated burst).
    // Drop it instead of taking the next message's words as its remainder.
    localparam int lpWAIT_W = $clog2(pWORD_TIMEOUT + 1);
    logic [lpWAIT_W-1:0] wait_cntr;
    logic                word_timeout;

    assign word_timeout = (wait_cntr == lpWAIT_W'(pWORD_TIMEOUT));

    always_ff @(posedge i_clk) begin
        if (!i_rst_n || cstate == stIDLE || cstate == stCHECKCRC || (o_msg_ack && i_msg_rdy)) begin
            wait_cntr <= '0;
        end else if (!word_timeout) begin
            wait_cntr <= wait_cntr + 1'b1;
        end
    end

    // Counter logic for logging errors (e.g. CRC mismatch, invalid header, etc.)
    logic reset_error, inc_error;
    logic [7:0] error_cntr;

    always_ff @(posedge i_clk) begin
        if (reset_error) begin
            error_cntr <= 'h0;
        end else if (inc_error) begin
            error_cntr <= error_cntr + 1'b1;
        end
    end

    // State transition logic
    always_comb begin
        nstate              = cstate;
        reset_error         = 1'b0;
        reset_cntr          = 1'b0;
        inc_cntr            = 1'b0;
        o_msg_ack           = 1'b0;
        latch_hdr           = 1'b0;
        latch_payload       = 1'b0;
        latch_crc           = 1'b0;
        inc_error           = 1'b0;
        set_cmd_in_progress = 1'b0;
        case (cstate)
            stIDLE: begin
                nstate = stIDLE;
                if (i_msg_rdy && !cmd_in_progress) begin
                    nstate    = stHEADER;
                    o_msg_ack = 1'b1;  // ack header
                    latch_hdr = 1'b1;  // latch header
                end
            end
            stHEADER: begin
                // wait for time before checking data
                reset_cntr = 1'b1;
                // header word is in msg_q (cmd.hdr is written from it at the end of this cycle)
                if (msg_q_hdr.marker == pHEADER_MARKER_VALID) begin
                    if (i_msg_rdy) begin
                        if (msg_q_hdr.payload_length >
                            pPAYLOAD_LENGTH_WIDTH'(pMAX_PAYLOAD_DW)) begin
                            inc_error = 1'b1;
                            nstate    = stIDLE;
                        end else if (msg_q_hdr.payload_length == 0) begin
                            // no playload, skip to CRC check
                            o_msg_ack = 1'b1;  // keep acking data while available
                            nstate    = stCHECKCRC;
                            latch_crc = 1'b1;  // latch CRC data
                        end else begin
                            nstate = stPAYLOAD;
                        end
                    end
                end else begin
                    // invalid header, go back to idle
                    inc_error = 1'b1;
                    nstate    = stIDLE;
                end
            end
            stPAYLOAD: begin
                nstate    = stPAYLOAD;
                o_msg_ack = i_msg_rdy;  // ack data while available
                if (i_msg_rdy && o_msg_ack) begin
                    inc_cntr      = 1'b1;
                    latch_payload = 1'b1;  // latch payload data
                    if (payload_cntr == cmd.hdr.payload_length - 1) begin
                        nstate = stCRC;
                    end
                end
            end
            stCRC: begin
                nstate    = stCRC;
                o_msg_ack = i_msg_rdy;  // ack data while available
                if (i_msg_rdy && o_msg_ack) begin
                    latch_crc = 1'b1;  // latch CRC data
                    nstate    = stCHECKCRC;
                end
            end
            stCHECKCRC: begin
                // Compare received CRC (in msg_q; cmd.crc is written from it at the end of this
                // cycle) with CRC calculated over header + payload (last update landed this cycle)
                nstate = stIDLE;  // go back to idle after CRC check
                if (msg_q != crc_calc) begin
                    inc_error = 1'b1;  // increment error counter on CRC mismatch
                end else begin
                    set_cmd_in_progress = 1'b1;
                end
            end
            default: begin
                nstate    = stIDLE;
                inc_error = 1'b1;
            end
        endcase
        // mid-message with no word for too long: drop the partial message
        if ((cstate == stHEADER || cstate == stPAYLOAD || cstate == stCRC) && word_timeout &&
            !i_msg_rdy) begin
            nstate    = stIDLE;
            inc_error = 1'b1;
        end
    end

    assign o_cmd                 = cmd;
    assign o_cmd_valid           = cmd_in_progress;
    assign clear_cmd_in_progress = i_cmd_complete;

endmodule

`default_nettype wire
