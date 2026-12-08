`timescale 1ns / 1ps
`default_nettype none

import protocol_pkg::*;

// Out-bound message encoder: response header + payload in block RAM -> byte stream (uart_phy).
//
// The system writes the response payload through the RAM write port (i_rsp_wr_*), then pulses
// i_rsp_ready for one cycle with i_rsp_hdr valid in that cycle (the header is latched; its marker
// field is ignored and replaced with pHEADER_MARKER_VALID). The payload RAM must not be written
// again until o_rsp_sent pulses. A response whose payload_length exceeds pMAX_PAYLOAD_DW is not
// sent at all: o_rsp_sent still pulses and the error counter increments.
//
// The message is sent header, payload, CRC, each word LSB byte first, with no gaps (the
// handheld's receiver uses line idle as the end of a message). Each word is registered for the
// CRC and its bytes added over the next 4 cycles (final 5 cycles after the word is loaded);
// sending a word takes far longer, so the CRC is final when it is sent.
module msg_encoder (
    input wire i_clk,
    input wire i_rst_n,

    // response payload RAM write port
    input     wire                                 i_rsp_wr_en,
    input     wire       [pPAYLOAD_ADDR_WIDTH-1:0] i_rsp_wr_addr,
    input var msg_data_t                           i_rsp_wr_data,

    // response request
    input var header_t i_rsp_hdr,
    input     wire     i_rsp_ready,
    output    logic    o_rsp_sent,

    // bytes to send (uart_phy, valid/ready)
    output logic [7:0] o_tx_data,
    output logic       o_tx_valid,
    input  wire        i_tx_ready,

    // status
    output logic [7:0] o_error_count
);

    typedef enum logic [1:0] {
        stIDLE,
        stSEND,  // header and payload words
        stCRC
    } state_t;
    state_t                                state;

    msg_data_t                             cur_word;  // word being sent
    logic      [                      1:0] byte_idx;
    logic      [pPAYLOAD_LENGTH_WIDTH-1:0] words_left;  // payload words still to load
    logic      [pPAYLOAD_LENGTH_WIDTH-1:0] rd_addr;
    msg_data_t                             rd_data;
    header_t                               hdr_out;
    logic                                  word_done;
    logic                                  crc_start;
    logic                                  crc_from_init;
    msg_data_t                             crc_word;  // word fed to the CRC on crc_start
    crc_t                                  crc_calc;
    logic      [                      7:0] error_cntr;

    assign hdr_out = {
        pHEADER_MARKER_VALID, i_rsp_hdr.payload_length, i_rsp_hdr.tag, i_rsp_hdr.cmd_rsp
    };

    assign o_tx_valid = (state != stIDLE);
    assign o_tx_data = cur_word[byte_idx*8+:8];
    assign word_done = o_tx_valid && i_tx_ready && byte_idx == 2'd3;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state      <= stIDLE;
            byte_idx   <= '0;
            words_left <= '0;
            rd_addr    <= '0;
            o_rsp_sent <= 1'b0;
            error_cntr <= '0;
        end else begin
            o_rsp_sent <= 1'b0;
            if (o_tx_valid && i_tx_ready) begin
                byte_idx <= byte_idx + 2'd1;
            end
            case (state)
                stIDLE: begin
                    byte_idx <= '0;
                    if (i_rsp_ready) begin
                        if (i_rsp_hdr.payload_length >
                            pPAYLOAD_LENGTH_WIDTH'(pMAX_PAYLOAD_DW)) begin
                            error_cntr <= error_cntr + 8'd1;
                            o_rsp_sent <= 1'b1;
                        end else begin
                            cur_word   <= hdr_out;
                            words_left <= i_rsp_hdr.payload_length;
                            rd_addr    <= '0;  // payload[0] is read while the header is sent
                            state      <= stSEND;
                        end
                    end
                end
                stSEND: begin
                    if (word_done) begin
                        if (words_left != '0) begin
                            cur_word   <= rd_data;
                            words_left <= words_left - 1'b1;
                            rd_addr    <= rd_addr + 1'b1;
                        end else begin
                            cur_word <= crc_calc;
                            state    <= stCRC;
                        end
                    end
                end
                stCRC: begin
                    if (word_done) begin
                        o_rsp_sent <= 1'b1;
                        state      <= stIDLE;
                    end
                end
                default: begin
                    state <= stIDLE;
                end
            endcase
        end
    end

    assign o_error_count = error_cntr;

    // ────────────────────────────────────────────────
    // CRC: header + payload words, one byte per clock (MSB byte first)
    // ────────────────────────────────────────────────
    assign crc_from_init = (state == stIDLE) && i_rsp_ready &&
        (i_rsp_hdr.payload_length <= pPAYLOAD_LENGTH_WIDTH'(pMAX_PAYLOAD_DW));
    assign crc_start = crc_from_init || (state == stSEND && word_done && words_left != '0);
    assign crc_word = crc_from_init ? msg_data_t'(hdr_out) : rd_data;

    // The word is registered first and its 4 bytes go through the CRC over the next 4 clocks, so
    // the CRC is final 5 clocks after crc_start (words are far more than 5 clocks apart).
    logic [31:0] crc_bytes;  // bytes of the word still to add, MSB first
    logic [ 2:0] crc_left;
    logic        crc_init;  // the next byte starts a new CRC

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            crc_calc  <= pCRC_INIT;
            crc_bytes <= '0;
            crc_left  <= '0;
            crc_init  <= 1'b0;
        end else if (crc_start) begin
            crc_bytes <= crc_word;
            crc_left  <= 3'd4;
            crc_init  <= crc_from_init;
        end else if (crc_left != '0) begin
            crc_calc  <= crc32_update_byte(crc_init ? pCRC_INIT : crc_calc, crc_bytes[31:24]);
            crc_init  <= 1'b0;
            crc_bytes <= {crc_bytes[23:0], 8'h00};
            crc_left  <= crc_left - 3'd1;
        end
    end

    // ────────────────────────────────────────────────
    // Payload buffer (M9K): written by the system, read while sending
    // ────────────────────────────────────────────────
    (* ramstyle = "M9K" *) msg_data_t rsp_ram[pMAX_PAYLOAD_DW];

    always_ff @(posedge i_clk) begin
        if (i_rsp_wr_en) begin
            rsp_ram[i_rsp_wr_addr] <= i_rsp_wr_data;
        end
        rd_data <= rsp_ram[rd_addr[pPAYLOAD_ADDR_WIDTH-1:0]];
    end

endmodule

`default_nettype wire
