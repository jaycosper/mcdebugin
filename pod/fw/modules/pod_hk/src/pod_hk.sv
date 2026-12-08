`timescale 1ns / 1ps
`default_nettype none

// Pod housekeeping over I2C (pod/docs/pod-hardware.md, T20F169 pod): the slow pod-board signals
// sit on an 8-bit I/O expander and the target supply is measured by an I2C ADC, to save FPGA pins.
//
//   expander  TCA6408A (register map of the PCA9554/TCA9554: 1 = output port, 3 = configuration,
//             1 = input), 7-bit address pEXP_ADDR
//   ADC       ADS1015 (or ADS1115: same registers; the code is taken from bits 15:4 either way),
//             7-bit address pADC_ADDR, configured continuous with pADC_CFG
//
// Programs, run every 1/pPOLL_HZ (a poll that comes due while one runs waits for it):
//   init  expander output port = i_exp_out, configuration = ~pEXP_OUT_MASK (those pins outputs);
//         ADC config register = pADC_CFG, then pointer = conversion register
//   poll  expander output port = i_exp_out; read the ADC's 2-byte conversion register
// Init runs after reset, after any NACK, and every 2**pREINIT_L2 polls (a device reset by a supply
// glitch comes back configured). A device that NACKs is skipped for the rest of the program, so a
// missing ADC doesn't stop the expander updates and the other way round.
//
// Bus: open drain, 4 phases of 1/(4 * pI2C_HZ) per bit, SDA changes in the middle of SCL low and is
// sampled in the middle of SCL high. No clock stretching (neither device stretches). At the
// default 300 kHz, SCL low/high = 1.67 us (Fast-mode needs >= 1.3 / 0.6 us).
module pod_hk #(
    parameter int          pCLK_HZ       = 125_000_000,
    parameter int          pI2C_HZ       = 300_000,
    parameter int          pPOLL_HZ      = 1_000,
    parameter int          pREINIT_L2    = 8,
    parameter logic [ 6:0] pEXP_ADDR     = 7'h20,
    parameter logic [ 7:0] pEXP_OUT_MASK = 8'hFF,
    parameter logic [ 6:0] pADC_ADDR     = 7'h48,
    // AIN0 vs GND, +/-2.048 V, continuous, fastest rate, comparator off
    parameter logic [15:0] pADC_CFG      = 16'h44E3
) (
    input wire i_clk,
    input wire i_rst_n,

    input wire [7:0] i_exp_out,  // expander output port value

    // I2C pads: *_oe = 1 pulls the line low, 0 releases it (board pull-ups)
    output logic o_scl_oe,
    output logic o_sda_oe,
    input  wire  i_sda,     // asynchronous

    output logic        o_adc_valid,  // pulse: new o_adc_data
    output logic [11:0] o_adc_data,   // conversion code, negative clamped to 0
    output logic        o_exp_ok,     // the expander acknowledged its last transaction
    output logic        o_adc_ok,     // the ADC acknowledged its last transaction
    output logic [ 7:0] o_exp_err,    // NACKs from the expander (wraps)
    output logic [ 7:0] o_adc_err     // NACKs from the ADC (wraps)
);

    localparam int lpQ = pCLK_HZ / (4 * pI2C_HZ);  // clocks per phase
    localparam int lpQ_W = $clog2(lpQ);
    localparam int lpPOLL = pCLK_HZ / pPOLL_HZ;
    localparam int lpPOLL_W = $clog2(lpPOLL);

    // ────────────────────────────────────────────────
    // Program table
    // ────────────────────────────────────────────────
    typedef enum logic [2:0] {
        K_START,
        K_WR,       // write the step's byte
        K_WR_OUT,   // write i_exp_out
        K_RD_ACK,   // read a byte, ACK it (more follow)
        K_RD_NACK,  // read the last byte, NACK it
        K_STOP,
        K_END
    } kind_t;

    typedef struct packed {
        kind_t      kind;
        logic       dev;   // 0 = expander, 1 = ADC
        logic [7:0] data;
    } step_t;

    localparam logic [4:0] lpP_INIT = 5'd0;
    localparam logic [4:0] lpP_POLL = 5'd21;
    localparam logic [7:0] lpEXP_WADDR = {pEXP_ADDR, 1'b0};
    localparam logic [7:0] lpADC_WADDR = {pADC_ADDR, 1'b0};
    localparam logic [7:0] lpADC_RADDR = {pADC_ADDR, 1'b1};

    function automatic step_t prog(input logic [4:0] pc);
        case (pc)
            // init: expander output port, configuration
            5'd0:    return '{K_START, 1'b0, 8'h00};
            5'd1:    return '{K_WR, 1'b0, lpEXP_WADDR};
            5'd2:    return '{K_WR, 1'b0, 8'h01};
            5'd3:    return '{K_WR_OUT, 1'b0, 8'h00};
            5'd4:    return '{K_STOP, 1'b0, 8'h00};
            5'd5:    return '{K_START, 1'b0, 8'h00};
            5'd6:    return '{K_WR, 1'b0, lpEXP_WADDR};
            5'd7:    return '{K_WR, 1'b0, 8'h03};
            5'd8:    return '{K_WR, 1'b0, ~pEXP_OUT_MASK};
            5'd9:    return '{K_STOP, 1'b0, 8'h00};
            // init: ADC config register, then pointer to the conversion register
            5'd10:   return '{K_START, 1'b1, 8'h00};
            5'd11:   return '{K_WR, 1'b1, lpADC_WADDR};
            5'd12:   return '{K_WR, 1'b1, 8'h01};
            5'd13:   return '{K_WR, 1'b1, pADC_CFG[15:8]};
            5'd14:   return '{K_WR, 1'b1, pADC_CFG[7:0]};
            5'd15:   return '{K_STOP, 1'b1, 8'h00};
            5'd16:   return '{K_START, 1'b1, 8'h00};
            5'd17:   return '{K_WR, 1'b1, lpADC_WADDR};
            5'd18:   return '{K_WR, 1'b1, 8'h00};
            5'd19:   return '{K_STOP, 1'b1, 8'h00};
            5'd20:   return '{K_END, 1'b1, 8'h00};
            // poll: expander output port, ADC conversion register
            5'd21:   return '{K_START, 1'b0, 8'h00};
            5'd22:   return '{K_WR, 1'b0, lpEXP_WADDR};
            5'd23:   return '{K_WR, 1'b0, 8'h01};
            5'd24:   return '{K_WR_OUT, 1'b0, 8'h00};
            5'd25:   return '{K_STOP, 1'b0, 8'h00};
            5'd26:   return '{K_START, 1'b1, 8'h00};
            5'd27:   return '{K_WR, 1'b1, lpADC_RADDR};
            5'd28:   return '{K_RD_ACK, 1'b1, 8'h00};
            5'd29:   return '{K_RD_NACK, 1'b1, 8'h00};
            5'd30:   return '{K_STOP, 1'b1, 8'h00};
            default: return '{K_END, 1'b1, 8'h00};
        endcase
    endfunction

    // ────────────────────────────────────────────────
    // Timers
    // ────────────────────────────────────────────────
    logic [   lpQ_W-1:0] qcnt;
    logic                tick;
    logic [lpPOLL_W-1:0] pcnt;
    logic                poll_due;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            qcnt <= '0;
            tick <= 1'b0;
            pcnt <= '0;
        end else begin
            tick <= qcnt == '0;
            qcnt <= (qcnt == '0) ? lpQ_W'(lpQ - 1) : qcnt - 1'b1;
            pcnt <= (pcnt == '0) ? lpPOLL_W'(lpPOLL - 1) : pcnt - 1'b1;
        end
    end

    // SDA synchronizer
    logic [1:0] sda_sync;
    logic       sda_s;
    always_ff @(posedge i_clk) begin
        sda_sync <= {sda_sync[0], i_sda};
    end
    assign sda_s = sda_sync[1];

    // ────────────────────────────────────────────────
    // Sequencer and bit engine
    // ────────────────────────────────────────────────
    typedef enum logic [2:0] {
        S_IDLE,
        S_FETCH,
        S_START,
        S_BIT,
        S_STOP
    } state_t;

    state_t                  state;
    logic   [           4:0] pc;
    step_t                   st;
    kind_t                   cur;
    logic                    cur_dev;
    logic   [           1:0] ph;
    logic   [           3:0] bitn;
    logic   [           7:0] shreg;
    logic                    scl;
    logic                    sda;
    logic                    skipping;
    logic                    skip_dev;
    logic   [           1:0] nacked;  // per device, this program
    logic                    need_init;
    logic                    in_poll;
    logic   [pREINIT_L2-1:0] n_polls;
    logic   [           7:0] adc_hi;
    logic                    do_init;

    assign st       = prog(pc);
    assign do_init  = need_init && in_poll;
    assign o_scl_oe = !scl;
    assign o_sda_oe = !sda;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            state       <= S_IDLE;
            pc          <= lpP_INIT;
            cur         <= K_END;
            cur_dev     <= 1'b0;
            ph          <= '0;
            bitn        <= '0;
            shreg       <= '0;
            scl         <= 1'b1;
            sda         <= 1'b1;
            skipping    <= 1'b0;
            skip_dev    <= 1'b0;
            nacked      <= '0;
            need_init   <= 1'b1;
            in_poll     <= 1'b1;  // so the first program is an init
            n_polls     <= '0;
            poll_due    <= 1'b0;
            adc_hi      <= '0;
            o_adc_valid <= 1'b0;
            o_adc_data  <= '0;
            o_exp_ok    <= 1'b0;
            o_adc_ok    <= 1'b0;
            o_exp_err   <= '0;
            o_adc_err   <= '0;
        end else begin
            o_adc_valid <= 1'b0;
            if (pcnt == '0) begin
                poll_due <= 1'b1;
            end

            case (state)
                S_IDLE: begin
                    scl <= 1'b1;
                    sda <= 1'b1;
                    if (poll_due) begin
                        poll_due <= 1'b0;
                        nacked   <= '0;
                        skipping <= 1'b0;
                        // an init is always followed by a poll, so a device that keeps
                        // NACKing its init doesn't stop the other one being polled
                        in_poll  <= !do_init;
                        pc       <= do_init ? lpP_INIT : lpP_POLL;
                        if (do_init) begin
                            need_init <= 1'b0;
                        end else begin
                            n_polls <= n_polls + 1'b1;
                            if (n_polls == '1) begin
                                need_init <= 1'b1;
                            end
                        end
                        state <= S_FETCH;
                    end
                end

                S_FETCH: begin
                    ph      <= '0;
                    bitn    <= '0;
                    cur     <= st.kind;
                    cur_dev <= st.dev;
                    if (st.kind == K_END) begin
                        o_exp_ok <= !nacked[0];
                        o_adc_ok <= !nacked[1];
                        if (in_poll && !nacked[1]) begin
                            o_adc_valid <= 1'b1;
                            o_adc_data  <= adc_hi[7] ? 12'd0 : {adc_hi, shreg[7:4]};
                        end
                        state <= S_IDLE;
                    end else if (skipping && st.dev == skip_dev) begin
                        pc <= pc + 1'b1;
                    end else begin
                        skipping <= 1'b0;
                        case (st.kind)
                            K_START: state <= S_START;
                            K_STOP:  state <= S_STOP;
                            K_WR: begin
                                shreg <= st.data;
                                state <= S_BIT;
                            end
                            K_WR_OUT: begin
                                shreg <= i_exp_out;
                                state <= S_BIT;
                            end
                            default: begin  // reads
                                shreg <= '0;
                                state <= S_BIT;
                            end
                        endcase
                    end
                end

                // START: both released, SDA low, SCL low
                S_START: begin
                    if (tick) begin
                        ph <= ph + 1'b1;
                        case (ph)
                            2'd0: begin
                                scl <= 1'b1;
                                sda <= 1'b1;
                            end
                            2'd1: sda <= 1'b0;
                            2'd2: scl <= 1'b0;
                            default: begin
                                pc    <= pc + 1'b1;
                                state <= S_FETCH;
                            end
                        endcase
                    end
                end

                // one bit: SCL low, set SDA, SCL high, sample; bit 8 is the acknowledge
                S_BIT: begin
                    if (tick) begin
                        ph <= ph + 1'b1;
                        case (ph)
                            2'd0: scl <= 1'b0;
                            2'd1: begin
                                if (bitn != 4'd8) begin
                                    sda <= (cur == K_RD_ACK || cur == K_RD_NACK) ? 1'b1 : shreg[7];
                                end else begin
                                    // read: ACK (low) unless last byte; write: release
                                    sda <= (cur == K_RD_ACK) ? 1'b0 : 1'b1;
                                end
                            end
                            2'd2: scl <= 1'b1;
                            default: begin
                                if (bitn != 4'd8) begin
                                    shreg <= {shreg[6:0], sda_s};
                                    bitn  <= bitn + 1'b1;
                                end else begin
                                    if (cur == K_RD_ACK) begin
                                        adc_hi <= shreg;
                                    end
                                    if ((cur == K_WR || cur == K_WR_OUT) && sda_s) begin
                                        // NACK: give up on this device for the rest of the program
                                        nacked[cur_dev] <= 1'b1;
                                        need_init       <= 1'b1;
                                        skipping        <= 1'b1;
                                        skip_dev        <= cur_dev;
                                        if (cur_dev) begin
                                            o_adc_err <= o_adc_err + 1'b1;
                                        end else begin
                                            o_exp_err <= o_exp_err + 1'b1;
                                        end
                                        state <= S_STOP;
                                    end else begin
                                        pc    <= pc + 1'b1;
                                        state <= S_FETCH;
                                    end
                                end
                            end
                        endcase
                    end
                end

                // STOP: SCL low, SDA low, SCL high, SDA high
                S_STOP: begin
                    if (tick) begin
                        ph <= ph + 1'b1;
                        case (ph)
                            2'd0: scl <= 1'b0;
                            2'd1: sda <= 1'b0;
                            2'd2: scl <= 1'b1;
                            default: begin
                                sda   <= 1'b1;
                                pc    <= pc + 1'b1;
                                state <= S_FETCH;
                            end
                        endcase
                    end
                end

                default: state <= S_IDLE;
            endcase
        end
    end

endmodule

`default_nettype wire
