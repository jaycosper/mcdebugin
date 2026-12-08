`timescale 1ns / 1ps
`default_nettype none

// Z80 for RUN (emulation) mode: T80pa (MiSTer, VHDL; Verilog netlist from scripts/fetch_t80.sh)
// with the pod's bus glue (pod/docs/emulation.md sections 3-4).
//
//   - Enables: CEN_p = i_ce_rise (target CLK rising edge), CEN_n = i_ce_fall (falling edge). Both
//     are gated by run_ctl (reset, freeze at Stop), so the core only moves on target edges.
//   - Inputs: all from tgt_sample's edge tap (the last sample before the target edge), never from
//     a pad. T80pa takes the opcode at CEN_p of T3 (DInst) and other read data at CEN_n of T3, and
//     samples /WAIT at CEN_n of T2 and Tw; IOWait = 1 adds the automatic I/O wait state.
//   - Data direction: driven for write cycles (T80pa's Write flag, brought out by the fetch_t80.sh
//     patch) from the falling edge of T1 to the end of T3, as a Z80 and z80_bus do. T80 loads DO
//     at the rising edge that ends T1, so the value is valid from T2 on; /WR (and /IORQ for I/O)
//     goes low at or after that edge.
//   - Address: T80pa's A is a mux on decoded state (A_int or A_last by NoRead/Write), too deep for
//     one sys_clk. It settles within two, so addr_q loads it two clocks after each enable
//     (multicycle 2 in the SDC files) and holds it otherwise; the pins see the address 16 ns
//     later than the strobes' timing would allow, well ahead of /MREQ half a T-state on.
//   - Bus requests: when T80pa grants the bus, o_bus_float asks the top level to turn the bus
//     group (A0-A15, /MREQ /IORQ /RD /WR) to "read"; /BUSACK goes low at the pin only once
//     i_bus_released says the pod no longer drives it. On release, /BUSACK goes high and the bus
//     group is driven again together.
module cpu_z80 (
    input wire i_clk,
    input wire i_rst_n,      // pod reset
    input wire i_core_rst_n, // core reset (run_ctl); outputs idle while low

    input wire i_ce_rise,   // CEN_p: target CLK rising edge (gated)
    input wire i_ce_fall,   // CEN_n: target CLK falling edge (gated)
    input wire i_out0_cmos, // OUT (C),0 writes 0xFF (CMOS) instead of 0x00 (NMOS)

    // edge-tapped target inputs (tgt_sample)
    input wire [7:0] i_data_s,
    input wire       i_wait_n_s,
    input wire       i_int_n_s,
    input wire       i_nmi_n_s,
    input wire       i_busreq_n_s,

    // pin outputs (pod_core mux)
    output logic [15:0] o_addr,
    output logic [ 7:0] o_data,
    output logic        o_data_oe,
    output logic        o_m1_n,
    output logic        o_mreq_n,
    output logic        o_iorq_n,
    output logic        o_rd_n,
    output logic        o_wr_n,
    output logic        o_rfsh_n,
    output logic        o_halt_n,
    output logic        o_busak_n,      // at the pin: low only once the bus group is released
    output logic        o_bus_float,    // bus granted: release the bus group
    input  wire         i_bus_released, // bus group no longer driven by the pod

    // core state (run_ctl)
    output logic o_core_busak_n,  // T80pa's own BUSAK_n
    output logic [2:0] o_mcycle,
    output logic [2:0] o_tstate,
    output logic [211:0] o_reg  // IFF2, IFF1, IM, IY, HL', DE', BC', IX, HL, DE, BC, PC, SP, R, I,
                                // F', A', F, A (msb to lsb)
);

    logic busak_n, write, data_oe;
    logic [15:0] t80_addr, addr_q;
    logic [1:0] ce_d;  // an enable 1 / 2 clocks ago
    logic [2:0] mcycle, tstate;

    // Mode 0 (Z80): the VHDL default (Efinity), fixed in the GHDL netlist (Verilator, Quartus)
    T80pa u_t80 (
        .RESET_n (i_core_rst_n),
        .CLK     (i_clk),
        .CEN_p   (i_ce_rise),
        .CEN_n   (i_ce_fall),
        .WAIT_n  (i_wait_n_s),
        .INT_n   (i_int_n_s),
        .NMI_n   (i_nmi_n_s),
        .BUSRQ_n (i_busreq_n_s),
        .M1_n    (o_m1_n),
        .MREQ_n  (o_mreq_n),
        .IORQ_n  (o_iorq_n),
        .RD_n    (o_rd_n),
        .WR_n    (o_wr_n),
        .RFSH_n  (o_rfsh_n),
        .HALT_n  (o_halt_n),
        .BUSAK_n (busak_n),
        .OUT0    (i_out0_cmos),
        .A       (t80_addr),
        .DI      (i_data_s),
        .DO      (o_data),
        .REG     (o_reg),
        .DIRSet  (1'b0),
        .DIR     ('0),
        .SS_WZ_i (16'd0),
        .SS_NMI_i(1'b0),
        .SS_WZ_o (),
        .SS_NMI_o(),
        .SS_MC_o (mcycle),
        .SS_TS_o (tstate),
        .WRITE_o (write)
    );

    // Data bus direction. MCycle and TState are T80's registers, so on an enable clock they hold
    // the T-state that edge ends (rise) or is in the middle of (fall).
    always_ff @(posedge i_clk) begin
        if (!i_rst_n || !i_core_rst_n || !busak_n) begin
            data_oe <= 1'b0;
        end else if (i_ce_fall && tstate == 3'd1 && mcycle != 3'd1 && write) begin
            data_oe <= 1'b1;  // falling edge of T1 of a write cycle
        end else if (i_ce_rise && tstate == 3'd3) begin
            data_oe <= 1'b0;  // end of T3
        end
    end

    // Address: loaded 2 clocks after an enable (and every clock while the core is in reset)
    always_ff @(posedge i_clk) begin
        ce_d <= {ce_d[0], i_ce_rise || i_ce_fall};
        if (ce_d[1] || !i_core_rst_n) begin
            addr_q <= t80_addr;
        end
    end

    assign o_addr         = addr_q;
    assign o_data_oe      = data_oe;
    assign o_bus_float    = !busak_n;
    assign o_busak_n      = busak_n || !i_bus_released;
    assign o_core_busak_n = busak_n;
    assign o_mcycle       = mcycle;
    assign o_tstate       = tstate;

endmodule

`default_nettype wire
