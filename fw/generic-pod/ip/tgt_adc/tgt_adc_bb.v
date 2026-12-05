// Black box for tgt_adc (Modular ADC core, "ADC control core only"), for Verilator lint and
// simulation builds only: port list of the generated tgt_adc.v. The hard ADC block cannot be
// simulated by Verilator; tgt_power is verified against a behavioral model in its testbench.
// Regenerate tgt_adc.v with ip-generate (see ip/README.md); keep these ports in step.
`timescale 1 ps / 1 ps
module tgt_adc (
    input  wire        clock_clk,
    input  wire        reset_sink_reset_n,
    input  wire        adc_pll_clock_clk,
    input  wire        adc_pll_locked_export,
    input  wire        command_valid,
    input  wire [ 4:0] command_channel,
    input  wire        command_startofpacket,
    input  wire        command_endofpacket,
    output wire        command_ready,
    output wire        response_valid,
    output wire [ 4:0] response_channel,
    output wire [11:0] response_data,
    output wire        response_startofpacket,
    output wire        response_endofpacket
);
    assign command_ready          = 1'b0;
    assign response_valid         = 1'b0;
    assign response_channel       = 5'd0;
    assign response_data          = 12'd0;
    assign response_startofpacket = 1'b0;
    assign response_endofpacket   = 1'b0;
endmodule
