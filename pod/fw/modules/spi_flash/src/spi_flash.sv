`timescale 1ns / 1ps
`default_nettype none

// SPI NOR flash master for the golden updater (W25Q16JV, x1 SPI mode 0, 3-byte addresses;
// pod/docs/fw-update.md). One operation at a time:
//
//   FL_ID        9F, three bytes in (manufacturer, type, capacity) on o_rd_*
//   FL_READ      03 + address, i_len bytes in on o_rd_*
//   FL_PROG      06; 02 + address, i_len bytes (1..256, inside one 256-byte page) out; poll 05
//   FL_ERASE_4K  06; 20 + address; poll 05
//   FL_ERASE_64K 06; D8 + address; poll 05
//
// Program data: i_wr_data holds byte k after k o_wr_next pulses and must follow a pulse within
// 16 clocks (one byte takes 8 * pDIV clocks on the wire). Status polling reads the status
// register continuously until WIP (bit 0) clears; after pTIMEOUT clocks the operation ends with
// o_timeout. SCK = i_clk / pDIV; MOSI changes and MISO is sampled on SCK falling edges.
module spi_flash #(
    parameter int pDIV     = 4,           // clocks per SCK period, even, >= 4
    parameter int pTIMEOUT = 375_000_000  // status poll limit, clocks (3 s at 125 MHz)
) (
    input wire i_clk,
    input wire i_rst_n,

    input  wire         i_start,
    input  wire  [ 2:0] i_op,
    input  wire  [23:0] i_addr,
    input  wire  [21:0] i_len,     // FL_READ / FL_PROG byte count
    output logic        o_busy,
    output logic        o_done,    // pulse: operation finished
    output logic        o_timeout, // with o_done: WIP never cleared

    output logic       o_rd_valid,
    output logic [7:0] o_rd_data,
    output logic       o_wr_next,
    input  wire  [7:0] i_wr_data,

    output logic o_ss_n,
    output logic o_sck,
    output logic o_mosi,
    input  wire  i_miso
);

    localparam logic [2:0] lpFL_ID = 3'd0;
    localparam logic [2:0] lpFL_READ = 3'd1;
    localparam logic [2:0] lpFL_PROG = 3'd2;
    localparam logic [2:0] lpFL_ERASE_4K = 3'd3;
    localparam logic [2:0] lpFL_ERASE_64K = 3'd4;
    localparam int lpPH_W = $clog2(pDIV);
    localparam int lpHALF = pDIV / 2;
    localparam int lpTO_W = $clog2(pTIMEOUT) + 1;

    typedef enum logic [1:0] {
        D_NONE,
        D_IN,
        D_OUT,
        D_POLL
    } dmode_t;

    typedef enum logic [1:0] {
        S_IDLE,
        S_GAP,    // SS_N high between frames
        S_SHIFT,
        S_END
    } state_t;
    state_t              state;

    logic   [       2:0] op;
    logic   [      23:0] addr;
    logic   [      21:0] len;
    logic                wr_op;  // write enable, then poll after the main frame
    logic   [       1:0] step;  // 0 WREN, 1 main frame, 2 status poll
    logic   [       2:0] hn;  // header bytes in this frame
    logic   [       2:0] hi;  // header byte index
    dmode_t              dmode;
    logic   [      21:0] left;  // data bytes still to move
    logic   [       7:0] sh_out;
    logic   [       7:0] sh_in;
    logic   [       2:0] bitn;
    logic   [lpPH_W-1:0] ph;
    logic   [       3:0] gap;
    logic   [lpTO_W-1:0] to_cnt;
    logic                in_hdr;  // the byte on the wire is a header byte

    logic   [       7:0] cmd;
    always_comb begin
        case (op)
            lpFL_ID:       cmd = 8'h9F;
            lpFL_READ:     cmd = 8'h03;
            lpFL_PROG:     cmd = 8'h02;
            lpFL_ERASE_4K: cmd = 8'h20;
            default:       cmd = 8'hD8;
        endcase
    end

    logic [7:0] first;  // first byte of the frame for `step`
    assign first = (step == 2'd0) ? 8'h06 : (step == 2'd2) ? 8'h05 : cmd;

    logic frame_end;  // no data byte follows the byte just finished
    assign frame_end = (dmode == D_NONE) || (!in_hdr && left == 22'd1) || (left == '0);

    logic [7:0] sh_in_next;
    assign sh_in_next = {sh_in[6:0], i_miso};
    assign o_busy     = (state != S_IDLE);

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state      <= S_IDLE;
            op         <= '0;
            addr       <= '0;
            len        <= '0;
            wr_op      <= 1'b0;
            step       <= '0;
            hn         <= '0;
            hi         <= '0;
            dmode      <= D_NONE;
            left       <= '0;
            sh_out     <= '0;
            sh_in      <= '0;
            bitn       <= '0;
            ph         <= '0;
            gap        <= '0;
            to_cnt     <= '0;
            in_hdr     <= 1'b0;
            o_done     <= 1'b0;
            o_timeout  <= 1'b0;
            o_rd_valid <= 1'b0;
            o_rd_data  <= '0;
            o_wr_next  <= 1'b0;
            o_ss_n     <= 1'b1;
            o_sck      <= 1'b0;
            o_mosi     <= 1'b0;
        end else begin
            o_done     <= 1'b0;
            o_rd_valid <= 1'b0;
            o_wr_next  <= 1'b0;
            case (state)
                S_IDLE: begin
                    o_ss_n <= 1'b1;
                    o_sck  <= 1'b0;
                    if (i_start) begin
                        op <= i_op;
                        addr <= i_addr;
                        len <= i_len;
                        wr_op <= (i_op == lpFL_PROG) || (i_op == lpFL_ERASE_4K) ||
                            (i_op == lpFL_ERASE_64K);
                        step <= (i_op == lpFL_ID || i_op == lpFL_READ) ? 2'd1 : 2'd0;
                        o_timeout <= 1'b0;
                        gap <= '0;
                        state <= S_GAP;
                    end
                end

                S_GAP: begin
                    // >= 8 clocks with SS_N high, then set up the frame for `step`
                    o_ss_n <= 1'b1;
                    gap    <= gap + 1'b1;
                    if (gap == 4'd7) begin
                        // first byte of the frame on MOSI a clock before SS_N falls
                        sh_out <= first;
                        o_mosi <= first[7];
                        hi     <= '0;
                        bitn   <= '0;
                        ph     <= '0;
                        to_cnt <= '0;
                        in_hdr <= 1'b1;
                        case (step)
                            2'd0: begin
                                hn    <= 3'd1;
                                dmode <= D_NONE;
                            end
                            2'd2: begin
                                hn    <= 3'd1;
                                dmode <= D_POLL;
                            end
                            default: begin
                                hn <= (op == lpFL_ID) ? 3'd1 : 3'd4;
                                dmode <= (op == lpFL_ID || op == lpFL_READ) ?
                                    D_IN : (op == lpFL_PROG) ? D_OUT : D_NONE;
                            end
                        endcase
                        left  <= (op == lpFL_ID) ? 22'd3 : len;
                        state <= S_SHIFT;
                    end
                end

                S_SHIFT: begin
                    o_ss_n <= 1'b0;
                    ph     <= ph + 1'b1;
                    if (ph == lpPH_W'(lpHALF - 1)) begin
                        o_sck <= 1'b1;
                    end
                    if (dmode == D_POLL) begin
                        to_cnt <= to_cnt + 1'b1;
                    end
                    if (ph == lpPH_W'(pDIV - 1)) begin
                        // falling edge: sample MISO, next bit out
                        o_sck <= 1'b0;
                        ph    <= '0;
                        sh_in <= sh_in_next;
                        bitn  <= bitn + 1'b1;
                        if (bitn != 3'd7) begin
                            sh_out <= {sh_out[6:0], 1'b0};
                            o_mosi <= sh_out[6];
                        end else begin
                            // byte done: what follows?
                            if (!in_hdr && dmode == D_IN) begin
                                o_rd_valid <= 1'b1;
                                o_rd_data  <= sh_in_next;
                            end
                            if (in_hdr && hi != hn - 1'b1) begin
                                // next header byte
                                hi <= hi + 1'b1;
                                sh_out <= (hi == 3'd0) ?
                                    addr[23:16] : (hi == 3'd1) ? addr[15:8] : addr[7:0];
                                o_mosi <= (hi == 3'd0) ?
                                    addr[23] : (hi == 3'd1) ? addr[15] : addr[7];
                            end else if (dmode == D_POLL) begin
                                in_hdr <= 1'b0;
                                sh_out <= '0;
                                o_mosi <= 1'b0;
                                if (!in_hdr && !sh_in_next[0]) begin
                                    state <= S_END;  // WIP clear
                                end else if (32'(to_cnt) >= pTIMEOUT) begin
                                    o_timeout <= 1'b1;
                                    state     <= S_END;
                                end
                            end else if (frame_end) begin
                                state <= S_END;
                            end else begin
                                // data byte
                                if (!in_hdr) begin
                                    left <= left - 1'b1;
                                end
                                in_hdr <= 1'b0;
                                if (dmode == D_OUT) begin
                                    sh_out    <= i_wr_data;
                                    o_mosi    <= i_wr_data[7];
                                    o_wr_next <= 1'b1;
                                end else begin
                                    sh_out <= '0;
                                    o_mosi <= 1'b0;
                                end
                            end
                        end
                    end
                end

                default: begin  // S_END: SS_N high, next frame or done
                    o_ss_n <= 1'b1;
                    o_sck  <= 1'b0;
                    gap    <= '0;
                    if (wr_op && step != 2'd2 && !o_timeout) begin
                        step  <= step + 1'b1;
                        state <= S_GAP;
                    end else begin
                        o_done <= 1'b1;
                        state  <= S_IDLE;
                    end
                end
            endcase
        end
    end

endmodule

`default_nettype wire
