`timescale 1ns / 1ps
`default_nettype none

// UART physical layer for the handheld link: 8N1, LSB first, line idle high.
//
// Bit timing uses a fixed-point phase accumulator (lpFRAC_BITS fractional bits), so the clock
// does not have to be an integer multiple of the baud rate: 125 MHz / 10 Mbit/s = 12.5 clocks per
// bit is sent as alternating 12- and 13-clock bits.
//
// Receive: the line is synchronized (2 flops), a falling edge starts a frame, the start bit is
// re-checked at mid-bit (shorter low pulses are ignored as glitches), and data/stop bits are
// sampled at mid-bit. The receiver re-arms at mid-stop-bit, so every frame re-synchronizes on its
// own start edge and back-to-back frames tolerate a few percent of baud mismatch.
//
// o_rx_idle pulses once when the line has been idle (high, no frame) for pIDLE_BITS bit times.
// The message layer uses it as a message boundary, so the sender must not pause that long inside
// a message.
module uart_phy #(
    parameter int pCLK_HZ    = 125_000_000,
    parameter int pBAUD      = 10_000_000,
    parameter int pIDLE_BITS = 40
) (
    input wire i_clk,
    input wire i_rst_n,

    // serial lines
    input  wire  i_rx,
    output logic o_tx,

    // received bytes
    output logic [7:0] o_rx_data,
    output logic       o_rx_valid,  // one-cycle pulse per received frame
    output logic       o_rx_err,    // with o_rx_valid: stop bit was low (framing error)
    output logic       o_rx_idle,   // one-cycle pulse when the line goes idle

    // bytes to send (valid/ready handshake)
    input  wire  [7:0] i_tx_data,
    input  wire        i_tx_valid,
    output logic       o_tx_ready
);

    localparam int lpFRAC_BITS = 8;
    localparam int lpONE = 2 ** lpFRAC_BITS;
    // clocks per bit and per half bit, fixed point
    localparam longint lpCLK = longint'(pCLK_HZ);
    localparam longint lpBD = longint'(pBAUD);
    localparam int lpBIT_FX = int'((lpCLK * lpONE + lpBD / 2) / lpBD);
    localparam int lpHALF_FX = lpBIT_FX / 2;
    localparam int lpFX_W = $clog2(lpBIT_FX + lpONE + 1);
    localparam int lpIDLE_CYCLES = int'((lpCLK * pIDLE_BITS) / lpBD);
    localparam int lpIDLE_W = $clog2(lpIDLE_CYCLES + 1);

    // ────────────────────────────────────────────────
    // Transmit
    // ────────────────────────────────────────────────
    logic [       9:0] tx_shift;  // {stop, data[7:0], start}, sent LSB first
    logic [       3:0] tx_bits;  // bits left in the current frame, 0 = idle
    logic [lpFX_W-1:0] tx_phase;
    logic              tx_tick;

    assign tx_tick    = ({1'b0, tx_phase} + (lpFX_W + 1)'(lpONE)) >= (lpFX_W + 1)'(lpBIT_FX);
    assign o_tx_ready = (tx_bits == 4'd0);

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            tx_shift <= '1;
            tx_bits  <= 4'd0;
            tx_phase <= '0;
            o_tx     <= 1'b1;
        end else if (tx_bits == 4'd0) begin
            o_tx <= 1'b1;
            if (i_tx_valid) begin
                tx_shift <= {1'b1, i_tx_data, 1'b0};
                tx_bits  <= 4'd10;
                tx_phase <= '0;
                o_tx     <= 1'b0;  // start bit
            end
        end else if (tx_tick) begin
            tx_phase <= tx_phase + lpFX_W'(lpONE) - lpFX_W'(lpBIT_FX);
            tx_bits  <= tx_bits - 4'd1;
            tx_shift <= {1'b1, tx_shift[9:1]};
            o_tx     <= tx_shift[1];  // next bit; 1 (idle) after the stop bit
        end else begin
            tx_phase <= tx_phase + lpFX_W'(lpONE);
        end
    end

    // ────────────────────────────────────────────────
    // Receive
    // ────────────────────────────────────────────────
    logic [2:0] rx_sync;  // [0] is the first synchronizer stage
    logic       rx_s;  // synchronized line
    logic       rx_fall;

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            rx_sync <= '1;
        end else begin
            rx_sync <= {rx_sync[1:0], i_rx};
        end
    end
    assign rx_s    = rx_sync[1];
    assign rx_fall = rx_sync[2] && !rx_sync[1];

    typedef enum logic [1:0] {
        stRX_IDLE,
        stRX_START,
        stRX_DATA,
        stRX_STOP
    } rx_state_t;
    rx_state_t                rx_state;

    logic      [  lpFX_W-1:0] rx_phase;
    logic      [  lpFX_W-1:0] rx_target;  // half a bit to mid-start, then a bit per sample
    logic                     rx_tick;
    logic      [         7:0] rx_shift;
    logic      [         2:0] rx_bit;
    logic      [lpIDLE_W-1:0] idle_cntr;

    assign rx_target = (rx_state == stRX_START) ? lpFX_W'(lpHALF_FX) : lpFX_W'(lpBIT_FX);
    assign rx_tick   = ({1'b0, rx_phase} + (lpFX_W + 1)'(lpONE)) >= {1'b0, rx_target};

    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            rx_state   <= stRX_IDLE;
            rx_phase   <= '0;
            rx_bit     <= '0;
            rx_shift   <= '0;
            o_rx_data  <= '0;
            o_rx_valid <= 1'b0;
            o_rx_err   <= 1'b0;
        end else begin
            o_rx_valid <= 1'b0;
            if (rx_state == stRX_IDLE) begin
                rx_phase <= '0;
                if (rx_fall) begin
                    rx_state <= stRX_START;
                end
            end else if (!rx_tick) begin
                rx_phase <= rx_phase + lpFX_W'(lpONE);
            end else begin
                rx_phase <= rx_phase + lpFX_W'(lpONE) - rx_target;
                case (rx_state)
                    stRX_START: begin
                        // still low at mid-bit: a real start bit; otherwise a glitch
                        rx_state <= rx_s ? stRX_IDLE : stRX_DATA;
                        rx_bit   <= '0;
                    end
                    stRX_DATA: begin
                        rx_shift <= {rx_s, rx_shift[7:1]};
                        rx_bit   <= rx_bit + 3'd1;
                        if (rx_bit == 3'd7) begin
                            rx_state <= stRX_STOP;
                        end
                    end
                    stRX_STOP: begin
                        o_rx_data  <= rx_shift;
                        o_rx_valid <= 1'b1;
                        o_rx_err   <= !rx_s;
                        rx_state   <= stRX_IDLE;
                    end
                    default: begin
                        rx_state <= stRX_IDLE;
                    end
                endcase
            end
        end
    end

    // Idle detection: line high with no frame in progress for lpIDLE_CYCLES
    always_ff @(posedge i_clk) begin
        if (!i_rst_n) begin
            idle_cntr <= '0;
            o_rx_idle <= 1'b0;
        end else begin
            o_rx_idle <= 1'b0;
            if (rx_state != stRX_IDLE || !rx_s) begin
                idle_cntr <= '0;
            end else if (idle_cntr != lpIDLE_W'(lpIDLE_CYCLES)) begin
                idle_cntr <= idle_cntr + 1'b1;
                if (idle_cntr == lpIDLE_W'(lpIDLE_CYCLES - 1)) begin
                    o_rx_idle <= 1'b1;
                end
            end
        end
    end

endmodule

`default_nettype wire
