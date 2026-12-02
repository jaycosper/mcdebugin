`timescale 1ns / 1ps
`default_nettype none

import protocol_pkg::*;

// In-bound message decoder: byte stream (uart_phy) -> command header + payload in block RAM.
//
// Bytes are assembled into words LSB-first. The header's payload_length says where the message
// ends, so messages may follow each other with no gap. A line idle pulse (i_rx_idle) aborts a
// partial message and re-aligns the byte stream; after a bad header (wrong marker, oversize
// length) everything is discarded until the next idle, since the length can't be trusted.
//
// A good command (CRC match) raises o_cmd_valid. o_cmd_hdr and the payload RAM (read port:
// i_cmd_rd_addr -> o_cmd_rd_data, one cycle latency) hold still until i_cmd_complete. A command
// that arrives while o_cmd_valid is still set is skipped (by its length) and counted as an error:
// the handheld sends one command at a time and retries after a time-out.
//
// Each word is registered for the CRC and its bytes added over the next 4 cycles (final 5 cycles
// after the word). Words are at least 5 clocks apart (the UART delivers a byte per ~125 clocks),
// so the CRC is always final when the CRC word arrives.
module msg_decoder (
    input wire i_clk,
    input wire i_rst_n,

    // received bytes (uart_phy)
    input wire [7:0] i_rx_data,
    input wire       i_rx_valid,
    input wire       i_rx_idle,

    // command output
    output header_t                             o_cmd_hdr,
    output logic                                o_cmd_valid,
    input  wire                                 i_cmd_complete,
    input  wire       [pPAYLOAD_ADDR_WIDTH-1:0] i_cmd_rd_addr,
    output msg_data_t                           o_cmd_rd_data,

    // status
    output logic [7:0] o_error_count
);

    // ────────────────────────────────────────────────
    // Byte -> word assembly (first byte ends up in [7:0])
    // ────────────────────────────────────────────────
    logic      [1:0] byte_idx;
    msg_data_t       word;
    logic            word_valid;
    header_t         word_hdr;

    assign word_hdr = header_t'(word);

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            byte_idx   <= '0;
            word_valid <= 1'b0;
        end else begin
            word_valid <= 1'b0;
            if (i_rx_idle) begin
                byte_idx <= '0;
            end else if (i_rx_valid) begin
                byte_idx <= byte_idx + 2'd1;
                if (byte_idx == 2'd3) begin
                    word_valid <= 1'b1;
                end
            end
        end
        if (i_rx_valid) begin
            word <= {i_rx_data, word[pMSG_DATA_WIDTH-1:8]};
        end
    end

    // ────────────────────────────────────────────────
    // Message state machine
    // ────────────────────────────────────────────────
    typedef enum logic [2:0] {
        stHEADER,
        stPAYLOAD,
        stCRC,
        stSKIP,     // well-formed message while busy: skip payload + CRC by length
        stDISCARD   // bad header: drop bytes until the line goes idle
    } state_t;
    state_t                              state;

    header_t                             hdr;
    logic    [pPAYLOAD_LENGTH_WIDTH-1:0] word_cntr;
    logic                                cmd_valid;
    logic    [                      7:0] error_cntr;
    logic                                busy;
    logic                                hdr_ok;
    logic                                crc_start;
    logic                                crc_from_init;
    crc_t                                crc_calc;

    assign busy = cmd_valid && !i_cmd_complete;
    assign hdr_ok = (word_hdr.marker == pHEADER_MARKER_VALID) &&
        (word_hdr.payload_length <= pPAYLOAD_LENGTH_WIDTH'(pMAX_PAYLOAD_DW));

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state      <= stHEADER;
            hdr        <= '0;
            word_cntr  <= '0;
            cmd_valid  <= 1'b0;
            error_cntr <= '0;
        end else begin
            if (i_cmd_complete) begin
                cmd_valid <= 1'b0;
            end
            if (i_rx_idle) begin
                // a message cut short by a line idle gap
                if ((state != stHEADER && state != stDISCARD) || byte_idx != 2'd0) begin
                    error_cntr <= error_cntr + 8'd1;
                end
                state <= stHEADER;
            end else if (word_valid) begin
                case (state)
                    stHEADER: begin
                        word_cntr <= '0;
                        if (!hdr_ok) begin
                            error_cntr <= error_cntr + 8'd1;
                            state      <= stDISCARD;
                        end else if (busy) begin
                            error_cntr <= error_cntr + 8'd1;
                            word_cntr  <= word_hdr.payload_length;
                            state      <= stSKIP;
                        end else begin
                            hdr   <= word_hdr;
                            state <= (word_hdr.payload_length == '0) ? stCRC : stPAYLOAD;
                        end
                    end
                    stPAYLOAD: begin
                        word_cntr <= word_cntr + 1'b1;
                        if (word_cntr == hdr.payload_length - 1'b1) begin
                            state <= stCRC;
                        end
                    end
                    stCRC: begin
                        if (word == crc_calc) begin
                            cmd_valid <= 1'b1;
                        end else begin
                            error_cntr <= error_cntr + 8'd1;
                        end
                        state <= stHEADER;
                    end
                    stSKIP: begin
                        // word_cntr payload words left, then the CRC word
                        if (word_cntr == '0) begin
                            state <= stHEADER;
                        end else begin
                            word_cntr <= word_cntr - 1'b1;
                        end
                    end
                    stDISCARD: begin
                    end
                    default: begin
                        state <= stHEADER;
                    end
                endcase
            end
        end
    end

    assign o_cmd_hdr     = hdr;
    assign o_cmd_valid   = cmd_valid;
    assign o_error_count = error_cntr;

    // ────────────────────────────────────────────────
    // CRC: header + payload words, one byte per clock (MSB byte first)
    // ────────────────────────────────────────────────
    assign crc_from_init = word_valid && state == stHEADER && hdr_ok && !busy;
    assign crc_start     = crc_from_init || (word_valid && state == stPAYLOAD);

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
            crc_bytes <= word;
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
    // Payload buffer (M9K): written while receiving, read by the system
    // ────────────────────────────────────────────────
    (* ramstyle = "M9K" *) msg_data_t cmd_ram[pMAX_PAYLOAD_DW];

    always_ff @(posedge i_clk) begin
        if (word_valid && state == stPAYLOAD && !i_rx_idle) begin
            cmd_ram[word_cntr[pPAYLOAD_ADDR_WIDTH-1:0]] <= word;
        end
        o_cmd_rd_data <= cmd_ram[i_cmd_rd_addr];
    end

endmodule

`default_nettype wire
