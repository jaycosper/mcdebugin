`timescale 1ns / 1ps
`default_nettype none

// ---------------------------------------------------------------------------
// SIMULATION-ONLY behavioral model of an Altera dcfifo_mixed_widths
// (show-ahead, overflow/underflow checking ON). Not synthesizable.
//
// Data is tracked at bit granularity so either side can be the wide one:
//   * wide read  (e.g. 8w -> 32r): the FIRST-written word lands in the q LSBs
//   * narrow read (e.g. 32w -> 8r): the LSBs of a written word are read FIRST
// This matches the documented dcfifo_mixed_widths ordering as best we know;
// it has not been checked against altera_mf.v (not available here).
//
// Cross-clock flag latency is approximated by passing the write/read pointers
// through pSYNC_STAGES flops in the opposite clock domain, so rdempty/wrfull
// are pessimistic for a few cycles like the real part.
// ---------------------------------------------------------------------------
module sim_dcfifo_mixed #(
    parameter int pWR_WIDTH    = 8,
    parameter int pRD_WIDTH    = 32,
    parameter int pWR_DEPTH    = 1024,  // in write words
    parameter int pSYNC_STAGES = 3
) (
    input  wire                  wrclk,
    input  wire                  wrreq,
    input  wire  [pWR_WIDTH-1:0] data,
    output logic                 wrfull,
    input  wire                  rdclk,
    input  wire                  rdreq,
    output logic [pRD_WIDTH-1:0] q,
    output logic                 rdempty
);

    localparam int lpBITS = pWR_WIDTH * pWR_DEPTH;
    localparam longint lpBITS_L = longint'(lpBITS);
    localparam longint lpWR_L = longint'(pWR_WIDTH);
    localparam longint lpRD_L = longint'(pRD_WIDTH);

    logic mem[lpBITS];
    longint wr_ptr = 0;  // total bits written
    longint rd_ptr = 0;  // total bits read
    longint wr_ptr_sync[pSYNC_STAGES];  // wr_ptr as seen by the read side
    longint rd_ptr_sync[pSYNC_STAGES];  // rd_ptr as seen by the write side

    initial begin
        for (int i = 0; i < pSYNC_STAGES; i++) begin
            wr_ptr_sync[i] = 0;
            rd_ptr_sync[i] = 0;
        end
    end

    // write side
    assign wrfull = (wr_ptr - rd_ptr_sync[pSYNC_STAGES-1]) > (lpBITS_L - lpWR_L);

    always @(posedge wrclk) begin
        if (wrreq && !wrfull) begin
            for (int i = 0; i < pWR_WIDTH; i++) begin
                mem[int'((wr_ptr + longint'(i)) % lpBITS_L)] = data[i];
            end
            wr_ptr <= wr_ptr + lpWR_L;
        end
        rd_ptr_sync[0] <= rd_ptr;
        for (int i = 1; i < pSYNC_STAGES; i++) rd_ptr_sync[i] <= rd_ptr_sync[i-1];
    end

    // read side (show-ahead: q presents the head word whenever !rdempty)
    assign rdempty = (wr_ptr_sync[pSYNC_STAGES-1] - rd_ptr) < lpRD_L;

    always_comb begin
        for (int i = 0; i < pRD_WIDTH; i++) begin
            q[i] = rdempty ? 1'bx : mem[int'((rd_ptr + longint'(i)) % lpBITS_L)];
        end
    end

    always @(posedge rdclk) begin
        if (rdreq && !rdempty) begin
            rd_ptr <= rd_ptr + lpRD_L;
        end
        wr_ptr_sync[0] <= wr_ptr;
        for (int i = 1; i < pSYNC_STAGES; i++) wr_ptr_sync[i] <= wr_ptr_sync[i-1];
    end

endmodule

// Drop-in replacements for the Quartus-generated FIFOs in ip/ (same ports/parameters)

module ib_xclk_fifo (
    input  wire  [ 7:0] data,
    input  wire         rdclk,
    input  wire         rdreq,
    input  wire         wrclk,
    input  wire         wrreq,
    output logic [31:0] q,
    output logic        rdempty,
    output logic        wrfull
);
    sim_dcfifo_mixed #(
        .pWR_WIDTH(8),
        .pRD_WIDTH(32),
        .pWR_DEPTH(1024)
    ) u_fifo (
        .*
    );
endmodule

module ob_xclk_fifo (
    input  wire  [31:0] data,
    input  wire         rdclk,
    input  wire         rdreq,
    input  wire         wrclk,
    input  wire         wrreq,
    output logic [ 7:0] q,
    output logic        rdempty,
    output logic        wrfull
);
    sim_dcfifo_mixed #(
        .pWR_WIDTH(32),
        .pRD_WIDTH(8),
        .pWR_DEPTH(256)
    ) u_fifo (
        .*
    );
endmodule

`default_nettype wire
