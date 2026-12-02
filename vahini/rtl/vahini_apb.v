// Vahini register block: APB3 slave and the programmer-visible registers.
//
// Owns CTRL, STATUS (DONE/ERR/ERR_CODE), SRC, DST, LEN and DESC_PTR.
// BUSY and BYTES_DONE belong to the engine and are only read here.
// Spec: docs/VAHINI_SPEC.md (section numbers and clarifications Cn below).

`default_nettype none

module vahini_apb (
    input  wire        clk,
    input  wire        rst_n,        // synchronous, active low

    // APB3 slave (C1: zero wait states, never an error)
    input  wire        psel,
    input  wire        penable,
    input  wire        pwrite,
    input  wire [11:0] paddr,
    input  wire [31:0] pwdata,
    output reg  [31:0] prdata,
    output wire        pready,
    output wire        pslverr,

    // To the engine
    output wire        start_o,      // pulse: START accepted this cycle (C4)
    output wire        abort_o,      // pulse: ABORT written while busy (C7)
    output wire        start_mode_o, // MODE written together with START (valid with start_o)
    output wire [31:0] src_o,
    output wire [31:0] dst_o,
    output wire [31:0] len_o,
    output wire [31:0] desc_ptr_o,
    output wire        irq_o,

    // From the engine
    input  wire        busy_i,
    input  wire        done_set_i,   // pulse: set DONE
    input  wire        err_set_i,    // pulse: set ERR with err_code_i
    input  wire [3:0]  err_code_i,
    input  wire [31:0] bytes_done_i
);

    // ---- register offsets (spec section 2) ---------------------------------
    localparam [9:0] A_ID         = 10'h000;   // 0x00
    localparam [9:0] A_CTRL       = 10'h001;   // 0x04
    localparam [9:0] A_STATUS     = 10'h002;   // 0x08
    localparam [9:0] A_SRC        = 10'h003;   // 0x0C
    localparam [9:0] A_DST        = 10'h004;   // 0x10
    localparam [9:0] A_LEN        = 10'h005;   // 0x14
    localparam [9:0] A_DESC_PTR   = 10'h006;   // 0x18
    localparam [9:0] A_BYTES_DONE = 10'h007;   // 0x1C

    localparam [31:0] VAHINI_ID   = 32'h5648_4E31;   // "VHN1"

    // CTRL bit positions
    localparam CTRL_START  = 0;
    localparam CTRL_IRQ_EN = 1;
    localparam CTRL_MODE   = 2;
    localparam CTRL_ABORT  = 3;
    // STATUS bit positions
    localparam ST_DONE     = 1;
    localparam ST_ERR      = 2;

    // ---- APB decode ---------------------------------------------------------
    // An APB transfer completes in its access phase (psel & penable); with
    // pready tied high every access phase is the last cycle of a transfer.
    wire [9:0] word_addr = paddr[11:2];
    wire       apb_write = psel & penable & pwrite;
    wire       unused_paddr = ^paddr[1:0];   // registers are word-aligned

    assign pready  = 1'b1;
    assign pslverr = 1'b0;

    wire wr_ctrl   = apb_write && (word_addr == A_CTRL);
    wire wr_status = apb_write && (word_addr == A_STATUS);

    // ---- programmer-visible registers --------------------------------------
    reg        irq_en_q;      // CTRL.IRQ_EN: gate the interrupt output
    reg        mode_q;        // CTRL.MODE: 0 = single transfer, 1 = descriptor chain
    reg [31:0] src_q;         // SRC: single-transfer source (checked at START, C5)
    reg [31:0] dst_q;         // DST: single-transfer destination
    reg [31:0] len_q;         // LEN: single-transfer length in bytes
    reg [31:0] desc_ptr_q;    // DESC_PTR: first descriptor of a chain
    reg        done_q;        // STATUS.DONE: operation (or flagged descriptor) finished
    reg        err_q;         // STATUS.ERR: operation ended with an error
    reg [3:0]  err_code_q;    // STATUS.ERR_CODE: which error; cleared with ERR

    // START/ABORT are self-clearing: they exist only as pulses, never stored.
    // START is accepted only when idle and not combined with ABORT (C4).
    assign start_o = wr_ctrl & pwdata[CTRL_START] & ~pwdata[CTRL_ABORT] & ~busy_i;
    assign abort_o = wr_ctrl & pwdata[CTRL_ABORT] & busy_i;

    always @(posedge clk) begin
        if (!rst_n) begin
            irq_en_q   <= 1'b0;
            mode_q     <= 1'b0;
            src_q      <= 32'd0;
            dst_q      <= 32'd0;
            len_q      <= 32'd0;
            desc_ptr_q <= 32'd0;
        end else if (apb_write) begin
            case (word_addr)
                A_CTRL: begin
                    irq_en_q <= pwdata[CTRL_IRQ_EN];
                    mode_q   <= pwdata[CTRL_MODE];
                end
                A_SRC:      src_q      <= pwdata;
                A_DST:      dst_q      <= pwdata;
                A_LEN:      len_q      <= pwdata;
                A_DESC_PTR: desc_ptr_q <= pwdata;
                default: ;   // ID, STATUS (handled below), BYTES_DONE: read-only
            endcase
        end
    end

    // STATUS: clears first (START per C3, or software W1C), then hardware
    // sets, so a set in the same cycle as a clear wins (C10).
    always @(posedge clk) begin
        if (!rst_n) begin
            done_q     <= 1'b0;
            err_q      <= 1'b0;
            err_code_q <= 4'd0;
        end else begin
            if (start_o) begin
                done_q     <= 1'b0;
                err_q      <= 1'b0;
                err_code_q <= 4'd0;
            end else if (wr_status) begin
`ifndef NIKASHA_MUT_DONE_NO_W1C
                if (pwdata[ST_DONE])
                    done_q <= 1'b0;
`endif
                // (MUTANT 2, NIKASHA_MUT_DONE_NO_W1C: the DONE clear above is missing.)
                if (pwdata[ST_ERR]) begin
                    err_q      <= 1'b0;
                    err_code_q <= 4'd0;     // ERR_CODE is cleared together with ERR
                end
            end
            if (done_set_i)
                done_q <= 1'b1;
            if (err_set_i) begin
                err_q      <= 1'b1;
                err_code_q <= err_code_i;
            end
        end
    end

    // ---- read mux (C1: unmapped offsets read as zero) -----------------------
    always @(*) begin
        case (word_addr)
            A_ID:         prdata = VAHINI_ID;
            A_CTRL:       prdata = {28'd0, 1'b0, mode_q, irq_en_q, 1'b0};
            A_STATUS:     prdata = {24'd0, err_code_q, 1'b0, err_q, done_q, busy_i};
            A_SRC:        prdata = src_q;
            A_DST:        prdata = dst_q;
            A_LEN:        prdata = len_q;
            A_DESC_PTR:   prdata = desc_ptr_q;
            A_BYTES_DONE: prdata = bytes_done_i;
            default:      prdata = 32'd0;
        endcase
    end

    // ---- outputs ------------------------------------------------------------
    // The MODE that START must use is the one in the same CTRL write:
    // software writes START|MODE together, and mode_q only updates at the
    // end of that write. Using mode_q here would check a chain START as a
    // single transfer (found in review while writing Pratibimba).
    assign start_mode_o = pwdata[CTRL_MODE];
    assign src_o      = src_q;
    assign dst_o      = dst_q;
    assign len_o      = len_q;
    assign desc_ptr_o = desc_ptr_q;
    // Level interrupt: follows the registers combinationally (C11).
`ifdef NIKASHA_MUT_IRQ_WITHOUT_EN
    assign irq_o      = done_q | err_q;          // MUTANT 4: IRQ_EN ignored
    wire   unused_irq_en = irq_en_q;
`else
    assign irq_o      = irq_en_q & (done_q | err_q);
`endif

endmodule

`default_nettype wire
