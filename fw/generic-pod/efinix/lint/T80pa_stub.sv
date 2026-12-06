`default_nettype none
// Port stub of T80pa (MiSTer, VHDL) so Verilator can lint efinix/src/top_efx.sv. Not synthesized.
/* verilator lint_off UNUSEDSIGNAL */
/* verilator lint_off UNUSEDPARAM */
module T80pa #(
    parameter int Mode = 0
) (
    input  wire          RESET_n,
    input  wire          CLK,
    input  wire          CEN_p,
    input  wire          CEN_n,
    input  wire          WAIT_n,
    input  wire          INT_n,
    input  wire          NMI_n,
    input  wire          BUSRQ_n,
    output logic         M1_n,
    output logic         MREQ_n,
    output logic         IORQ_n,
    output logic         RD_n,
    output logic         WR_n,
    output logic         RFSH_n,
    output logic         HALT_n,
    output logic         BUSAK_n,
    input  wire          OUT0,
    output logic [ 15:0] A,
    input  wire  [  7:0] DI,
    output logic [  7:0] DO,
    output logic [211:0] REG,
    input  wire          DIRSet,
    input  wire  [211:0] DIR,
    output logic [ 15:0] SS_WZ_o,
    output logic         SS_NMI_o,
    input  wire  [ 15:0] SS_WZ_i,
    input  wire          SS_NMI_i,
    output logic [  2:0] SS_MC_o,
    output logic [  2:0] SS_TS_o
);

    assign {M1_n, MREQ_n, IORQ_n, RD_n, WR_n, RFSH_n, HALT_n, BUSAK_n} = '1;
    assign A                                                           = '0;
    assign DO                                                          = '0;
    assign REG                                                         = '0;
    assign SS_WZ_o                                                     = '0;
    assign SS_NMI_o                                                    = 1'b0;
    assign SS_MC_o                                                     = '0;
    assign SS_TS_o                                                     = '0;
endmodule
`default_nettype wire
