`default_nettype none
`timescale 1ns / 1ps

// Handheld <-> pod message layer.
//
// A message is a header word, payload_length payload words, then a CRC word. Words are 32 bits
// and go on the wire least-significant byte first (the STM32's native byte order, so the handheld
// can DMA a uint32_t array). Message boundaries are recovered from the header length; a line idle
// gap (uart_phy o_rx_idle) aborts a partial message and re-aligns the byte stream.
package protocol_pkg;

    parameter int pMSG_DATA_WIDTH = 32;
    typedef logic [pMSG_DATA_WIDTH-1:0] msg_data_t;

    parameter int pMARKER_WIDTH         = 8;
    parameter int pPAYLOAD_LENGTH_WIDTH = 8;
    parameter int pTAG_WIDTH            = 8;
    parameter int pCMD_RSP_WIDTH        = 8;

    typedef struct packed {
        logic [pMARKER_WIDTH-1:0]         marker;
        logic [pPAYLOAD_LENGTH_WIDTH-1:0] payload_length;  // in 32-bit words
        logic [pTAG_WIDTH-1:0]            tag;
        logic [pCMD_RSP_WIDTH-1:0]        cmd_rsp;
    } header_t;

    parameter logic [pMARKER_WIDTH-1:0] pHEADER_MARKER_VALID =
        'hA5;  // marker value to indicate valid header

    parameter int pMSG_CRC_WIDTH = 32;
    typedef logic [pMSG_CRC_WIDTH-1:0] crc_t;

    // Payload buffer size (words). Buffers are block RAM, so this can grow (up to 255 words with
    // an 8-bit payload_length) without costing logic.
    parameter int pMAX_PAYLOAD_DW = 32;  // 128 B
    parameter int pPAYLOAD_ADDR_WIDTH = $clog2(pMAX_PAYLOAD_DW);

    // Whole message as one packed value: testbench convenience only (the RTL streams words
    // through block RAM)
    typedef struct packed {
        header_t                         hdr;
        msg_data_t [pMAX_PAYLOAD_DW-1:0] payload;
        crc_t                            crc;
    } cmd_rsp_t;

    parameter crc_t pCRC_POLY = 'h04C11DB7;
    parameter crc_t pCRC_INIT = 'hFFFFFFFF;

    // CRC-32 over the header word and each payload word, in message order.
    // Non-reflected, MSB-first, init 0xFFFFFFFF, no final XOR (CRC-32/MPEG-2): the same as
    // writing each word to the STM32 F4 CRC unit. A word is fed as its 4 bytes MSB-byte first
    // (independent of the LSB-first wire order).
    function automatic crc_t crc32_update_byte(crc_t crc, logic [7:0] data);
        crc_t c = crc;
        for (int i = 7; i >= 0; i--) begin
            if (c[pMSG_CRC_WIDTH-1] ^ data[i]) begin
                c = (c << 1) ^ pCRC_POLY;
            end else begin
                c = c << 1;
            end
        end
        return c;
    endfunction

    function automatic crc_t crc32_update(crc_t crc, msg_data_t data);
        crc_t c = crc;
        for (int b = pMSG_DATA_WIDTH / 8 - 1; b >= 0; b--) begin
            c = crc32_update_byte(c, data[b*8+:8]);
        end
        return c;
    endfunction

    // Clock-enable source for the Z80 core and bus engine (tgt_clock, docs/clocking.md §5)
    typedef enum logic [1:0] {
        CLK_SRC_AUTO     = 2'd0,  // target clock; internal NCO while the target clock is lost
        CLK_SRC_TARGET   = 2'd1,  // target clock only; stops when it stops
        CLK_SRC_INTERNAL = 2'd2   // internal NCO only
    } clk_src_t;

    // Test-mode Z80 bus cycles (z80_bus)
    typedef enum logic [2:0] {
        BUS_M1     = 3'd0,  // opcode fetch + refresh (4 T)
        BUS_MEM_RD = 3'd1,  // memory read (3 T)
        BUS_MEM_WR = 3'd2,  // memory write (3 T)
        BUS_IO_RD  = 3'd3,  // I/O read (4 T incl. the automatic wait state)
        BUS_IO_WR  = 3'd4   // I/O write (4 T incl. the automatic wait state)
    } bus_op_t;

    typedef enum logic [2:0] {
        TS_IDLE = 3'd0,
        TS_T1   = 3'd1,
        TS_T2   = 3'd2,
        TS_TW   = 3'd3,
        TS_T3   = 3'd4,
        TS_T4   = 3'd5
    } bus_tstate_t;

endpackage

`default_nettype wire
