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
    parameter int pMAX_PAYLOAD_DW = 64;  // 256 B: 128-byte READ/WRITE data + control words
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

    // Clock-enable source for the Z80 core and bus engine (tgt_clock, pod/docs/clocking.md §5)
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

    // ────────────────────────────────────────────────
    // Command set (protocol/pod-commands.md). Mirrored in protocol/pod_link.h.
    // ────────────────────────────────────────────────
    typedef enum logic [7:0] {
        CMD_GET_STATUS       = 8'h01,
        CMD_GET_MODE         = 8'h02,
        CMD_SET_MODE         = 8'h03,
        CMD_GET_IDLE         = 8'h04,
        CMD_SET_IDLE         = 8'h05,
        CMD_GET_PINS         = 8'h06,
        CMD_GET_CLOCK        = 8'h08,
        CMD_GET_CLOCK_CFG    = 8'h09,
        CMD_SET_CLOCK_CFG    = 8'h0A,
        CMD_GET_BUS          = 8'h0B,
        CMD_SET_BUS          = 8'h0C,
        CMD_READ             = 8'h10,
        CMD_WRITE            = 8'h11,
        CMD_FILL             = 8'h12,
        CMD_RAM_TEST         = 8'h20,
        CMD_ROM_CRC          = 8'h21,
        CMD_READ_LOOP        = 8'h22,
        CMD_WRITE_LOOP       = 8'h23,
        CMD_GET_TEST_STATUS  = 8'h28,
        CMD_STOP_TEST        = 8'h29,
        CMD_GET_TEST_ERRORS  = 8'h2A,
        CMD_PIN_SHORT_TEST   = 8'h30,
        CMD_SIG_CONFIG       = 8'h38,
        CMD_GET_SIGNATURE    = 8'h39,
        CMD_GET_RUN_STATUS   = 8'h40,
        CMD_GET_CPU_REGS     = 8'h41,
        // field firmware update (pod/docs/fw-update.md); all but FW_ENTER_UPDATER in the updater
        CMD_FW_ENTER_UPDATER = 8'h50,
        CMD_FW_INFO          = 8'h51,
        CMD_FW_ERASE         = 8'h52,
        CMD_FW_WRITE         = 8'h53,
        CMD_FW_READ          = 8'h54,
        CMD_FW_CRC           = 8'h55,
        CMD_FW_COMMIT        = 8'h56,
        CMD_FW_BOOT          = 8'h57,
        CMD_ECHO             = 8'h7F
    } cmd_code_t;

    parameter logic [7:0] pRSP_ERROR_FLAG = 8'h80;  // response cmd_rsp = command code | flag

    typedef enum logic [7:0] {
        ERR_UNKNOWN_CMD = 8'd1,
        ERR_BAD_LENGTH  = 8'd2,
        ERR_BAD_PARAM   = 8'd3,
        ERR_WRONG_MODE  = 8'd4,
        ERR_BUSY        = 8'd5,
        ERR_NOT_IMPL    = 8'd6,
        ERR_NO_POWER    = 8'd7,  // target supply not good (PIN_SHORT_TEST, SET_MODE RUN)
        ERR_FLASH       = 8'd8   // updater: flash timeout, CRC mismatch or no valid image
    } err_code_t;

    typedef enum logic [3:0] {
        MODE_TEST   = 4'd0,
        MODE_RUN    = 4'd1,
        MODE_STOP   = 4'd2,
        MODE_UPDATE = 4'd3   // the updater (golden image) is running; not settable
    } pod_mode_t;

    // bus address word space field
    typedef enum logic [1:0] {
        SPACE_MEM = 2'd0,
        SPACE_IO  = 2'd1,
        SPACE_M1  = 2'd2
    } bus_space_t;

    // background test / loop kinds (GET_TEST_STATUS word 0 [3:0])
    typedef enum logic [3:0] {
        TEST_NONE       = 4'd0,
        TEST_RAM        = 4'd1,
        TEST_ROM_CRC    = 4'd2,
        TEST_READ_LOOP  = 4'd3,
        TEST_WRITE_LOOP = 4'd4
    } test_kind_t;

    parameter int pTEST_LOG_DEPTH = 32;  // errors kept for GET_TEST_ERRORS

    parameter int pMAX_RW_BYTES = 128;  // READ/WRITE byte count limit
    parameter logic [7:0] pPOD_TYPE_Z80 = 8'd1;

    // GET_STATUS word 2 [7:4]: which configuration image is running
    parameter logic [3:0] pIMAGE_APP = 4'd0;
    parameter logic [3:0] pIMAGE_UPDATER = 4'd1;

    // Field update flash map (W25Q16JV, 2 MB; pod/docs/fw-update.md). The golden (updater) image
    // is at 0, the application at the slot base, which the image merger writes into every image's
    // header (efinix/make_flash_image.py). The last 4 KB sector holds the commit record:
    // bytes 0-3 magic, 4-7 image length, 8-11 image CRC, 12-15 ~CRC, each LSB first.
    parameter logic [23:0] pFW_SLOT_BASE = 24'h10_0000;
    parameter logic [23:0] pFW_REC_ADDR = 24'h1F_F000;  // slot ends here
    parameter logic [31:0] pFW_REC_MAGIC = 32'h4944_4F50;  // "PODI"
    parameter logic [7:0] pFW_ERR_CRC = 8'd1;  // ERR_FLASH details
    parameter logic [7:0] pFW_ERR_TIMEOUT = 8'd2;
    parameter logic [7:0] pFW_ERR_NO_IMAGE = 8'd3;

endpackage

`default_nettype wire
