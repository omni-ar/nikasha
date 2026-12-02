// Vahini v1: word-aligned DMA engine with an APB3 register interface and
// an Ibex-style request/grant memory master.
//
// Spec: docs/VAHINI_SPEC.md. Clarification numbers (Cn) refer to section 7.
//
// The engine is one FSM with at most one memory request outstanding (C9).
// Its result outputs (done_set, err_set) are combinational, so BUSY falls
// on the same clock edge that DONE or ERR rises: software never sees
// "idle but no result".

`default_nettype none

module vahini (
    input  wire        pclk,
    input  wire        presetn,      // synchronous, active low

    // APB3 slave
    input  wire        psel,
    input  wire        penable,
    input  wire        pwrite,
    input  wire [11:0] paddr,
    input  wire [31:0] pwdata,
    output wire [31:0] prdata,
    output wire        pready,
    output wire        pslverr,

    // Memory master (request/grant, Ibex LSU style)
    output wire        mem_req,
    input  wire        mem_gnt,
    output wire        mem_we,
    output wire [31:0] mem_addr,
    output wire [31:0] mem_wdata,
    output wire [3:0]  mem_be,
    input  wire        mem_rvalid,
    input  wire [31:0] mem_rdata,
    input  wire        mem_err,

    output wire        irq
);

    // ---- error codes (spec section 4) ---------------------------------------
    localparam [3:0] ERR_ALIGN = 4'd1;   // misaligned SRC or DST
    localparam [3:0] ERR_LEN   = 4'd2;   // LEN zero or not a multiple of 4
    localparam [3:0] ERR_BUS   = 4'd3;   // mem_err on a response
    localparam [3:0] ERR_DESC  = 4'd4;   // misaligned descriptor pointer
    localparam [3:0] ERR_ABORT = 4'd5;   // aborted

    // ---- FSM states ---------------------------------------------------------
    localparam [3:0] S_IDLE      = 4'd0;  // waiting for START; parameters checked on START
    localparam [3:0] S_DESC_REQ  = 4'd1;  // requesting descriptor word desc_idx
    localparam [3:0] S_DESC_WAIT = 4'd2;  // waiting for that word's response
    localparam [3:0] S_DESC_CHK  = 4'd3;  // all 4 words fetched: validate src/dst/len
    localparam [3:0] S_RD_REQ    = 4'd4;  // requesting the source word at cur_src
    localparam [3:0] S_RD_WAIT   = 4'd5;  // waiting for the source word
    localparam [3:0] S_WR_REQ    = 4'd6;  // requesting the write of that word to cur_dst
    localparam [3:0] S_WR_WAIT   = 4'd7;  // waiting for the write response
    localparam [3:0] S_SEG_END   = 4'd8;  // a transfer/descriptor finished: end or chain on

    // ---- register block -----------------------------------------------------
    wire        start, abort, start_mode;
    wire [31:0] src, dst, len, desc_ptr;
    reg         done_set, err_set;
    reg  [3:0]  err_code;
    reg  [31:0] bytes_done_q;     // BYTES_DONE: bytes whose write completed (C6, C7)
    reg  [3:0]  state_q, state_d;
    wire        busy = (state_q != S_IDLE);

    vahini_apb u_regs (
        .clk          (pclk),
        .rst_n        (presetn),
        .psel         (psel),
        .penable      (penable),
        .pwrite       (pwrite),
        .paddr        (paddr),
        .pwdata       (pwdata),
        .prdata       (prdata),
        .pready       (pready),
        .pslverr      (pslverr),
        .start_o      (start),
        .abort_o      (abort),
        .start_mode_o (start_mode),
        .src_o        (src),
        .dst_o        (dst),
        .len_o        (len),
        .desc_ptr_o   (desc_ptr),
        .irq_o        (irq),
        .busy_i       (busy),
        .done_set_i   (done_set),
        .err_set_i    (err_set),
        .err_code_i   (err_code),
        .bytes_done_i (bytes_done_q)
    );

    // ---- engine working registers -------------------------------------------
    reg        mode_w_q;      // MODE latched at START (C2)
    reg [31:0] cur_src_q;     // next source word address
    reg [31:0] cur_dst_q;     // next destination word address
    reg [31:0] remaining_q;   // bytes left in the current transfer/descriptor
    reg [31:0] data_q;        // word read, waiting to be written
    reg [31:0] desc_addr_q;   // address of the descriptor being fetched
    reg [1:0]  desc_idx_q;    // which descriptor word is being fetched (0..3)
    reg [31:0] d_src_q;       // fetched descriptor word 0
    reg [31:0] d_dst_q;       // fetched descriptor word 1
    reg [31:0] d_len_q;       // fetched descriptor word 2
    reg [31:0] d_next_q;      // fetched descriptor word 3: next address and flags
    reg        abort_q;       // ABORT requested; acted on at the next word boundary (C7)

    reg        rd_stalled_q;  // the current word's read waited for a grant (used by mutant 7 only)

    // ---- Planted bugs (Phase 3 mutation check) ------------------------------
    // Each NIKASHA_MUT_* define injects one deliberate bug; none is defined in
    // a normal build. The testbench must catch every one (vahini/mutants.md).
`ifdef NIKASHA_MUT_DESC_LAST_IGNORED
    wire d_last    = 1'b0;          // MUTANT 3: LAST bit ignored, chain runs on
`else
    wire d_last    = d_next_q[0];   // LAST: this descriptor ends the chain
`endif
    wire d_irq     = d_next_q[1];   // IRQ_ON_COMPLETE: set DONE mid-chain (C8)
    wire unused_desc_rsvd = ^d_next_q[3:2];   // reserved flag bits, ignored (spec section 3)
`ifdef NIKASHA_MUT_LEN_OFF_BY_ONE
    wire last_word = (remaining_q == 32'd0);  // MUTANT 1: copies one word too many
`else
    wire last_word = (remaining_q == 32'd4);
`endif

    // Parameter checks for an accepted START (C5).
    wire single_misaligned = (src[1:0] != 2'b00) || (dst[1:0] != 2'b00);
    wire chain_misaligned  = (desc_ptr[3:0] != 4'd0);
    // Checks on a fetched descriptor (C5).
    wire desc_misaligned   = (d_src_q[1:0] != 2'b00) || (d_dst_q[1:0] != 2'b00);
`ifdef NIKASHA_MUT_NO_ERR_LEN
    wire single_bad_len    = 1'b0;    // MUTANT 6: error code 2 never raised
    wire desc_bad_len      = 1'b0;
    wire unused_len_checks = ^{len[1:0], d_len_q[1:0]};
`else
    wire single_bad_len    = (len == 32'd0) || (len[1:0] != 2'b00);
    wire desc_bad_len      = (d_len_q == 32'd0) || (d_len_q[1:0] != 2'b00);
`endif

    // ---- next-state logic and result pulses --------------------------------
    always @(*) begin
        state_d  = state_q;
        done_set = 1'b0;
        err_set  = 1'b0;
        err_code = 4'd0;

        case (state_q)
            S_IDLE: begin
                // An error found at START is reported without ever going busy (C5).
                if (start) begin
                    if (!start_mode) begin
                        if (single_misaligned) begin
                            err_set = 1'b1; err_code = ERR_ALIGN;
                        end else if (single_bad_len) begin
                            err_set = 1'b1; err_code = ERR_LEN;
                        end else begin
                            state_d = S_RD_REQ;
                        end
                    end else begin
                        if (chain_misaligned) begin
                            err_set = 1'b1; err_code = ERR_DESC;
                        end else begin
                            state_d = S_DESC_REQ;
                        end
                    end
                end
            end

            S_DESC_REQ:
                if (mem_gnt) state_d = S_DESC_WAIT;

            S_DESC_WAIT:
                if (mem_rvalid) begin
                    if (mem_err) begin
                        err_set = 1'b1; err_code = ERR_BUS; state_d = S_IDLE;
                    end else if (desc_idx_q == 2'd3) begin
                        state_d = S_DESC_CHK;
                    end else if (abort_q) begin
                        // Stop between descriptor words: no new access (C7).
                        err_set = 1'b1; err_code = ERR_ABORT; state_d = S_IDLE;
                    end else begin
                        state_d = S_DESC_REQ;
                    end
                end

            S_DESC_CHK: begin
                // A bad descriptor is reported even if an abort is pending:
                // validation belongs to the fetch that already happened.
                if (desc_misaligned) begin
                    err_set = 1'b1; err_code = ERR_ALIGN; state_d = S_IDLE;
                end else if (desc_bad_len) begin
                    err_set = 1'b1; err_code = ERR_LEN; state_d = S_IDLE;
                end else if (abort_q) begin
                    err_set = 1'b1; err_code = ERR_ABORT; state_d = S_IDLE;
                end else begin
                    state_d = S_RD_REQ;
                end
            end

            S_RD_REQ:
                if (mem_gnt) state_d = S_RD_WAIT;

            S_RD_WAIT:
                if (mem_rvalid) begin
                    if (mem_err) begin
                        // The write is never issued for a word that failed to read (C6).
                        err_set = 1'b1; err_code = ERR_BUS; state_d = S_IDLE;
                    end else begin
                        // An abort here still finishes this word: the read is
                        // already done, so the write completes it (C7).
                        state_d = S_WR_REQ;
                    end
                end

            S_WR_REQ:
                if (mem_gnt) state_d = S_WR_WAIT;

            S_WR_WAIT:
                if (mem_rvalid) begin
                    if (mem_err) begin
                        err_set = 1'b1; err_code = ERR_BUS; state_d = S_IDLE;
                    end else if (last_word) begin
                        // Completion beats a pending abort on the final word:
                        // nothing is left to stop.
                        state_d = S_SEG_END;
                    end else if (abort_q) begin
                        err_set = 1'b1; err_code = ERR_ABORT; state_d = S_IDLE;
                    end else begin
                        state_d = S_RD_REQ;
                    end
                end

            S_SEG_END: begin
                if (!mode_w_q || d_last) begin
                    done_set = 1'b1; state_d = S_IDLE;
                end else begin
                    // Intermediate descriptor finished: flag it if asked (C8).
                    // The flag is reported even if an abort then stops the
                    // chain, because this descriptor really did complete.
                    done_set = d_irq;
                    if (abort_q) begin
                        err_set = 1'b1; err_code = ERR_ABORT; state_d = S_IDLE;
                    end else begin
                        state_d = S_DESC_REQ;
                    end
                end
            end

            default: state_d = S_IDLE;
        endcase
    end

    // ---- sequential state and datapath -------------------------------------
    always @(posedge pclk) begin
        if (!presetn) begin
            state_q      <= S_IDLE;
            mode_w_q     <= 1'b0;
            cur_src_q    <= 32'd0;
            cur_dst_q    <= 32'd0;
            remaining_q  <= 32'd0;
            data_q       <= 32'd0;
            desc_addr_q  <= 32'd0;
            desc_idx_q   <= 2'd0;
            d_src_q      <= 32'd0;
            d_dst_q      <= 32'd0;
            d_len_q      <= 32'd0;
            d_next_q     <= 32'd0;
            abort_q      <= 1'b0;
            bytes_done_q <= 32'd0;
            rd_stalled_q <= 1'b0;
        end else begin
            state_q <= state_d;

            // Did this word's read have to wait for its grant? Cleared once
            // the word's write completes. Only mutant 7 looks at it.
            if (state_q == S_RD_REQ && !mem_gnt)
                rd_stalled_q <= 1'b1;
            else if (state_q == S_WR_WAIT && mem_rvalid)
                rd_stalled_q <= 1'b0;

            // Abort request: recorded while busy, forgotten when idle again.
            if (start || state_d == S_IDLE)
                abort_q <= 1'b0;
            else if (abort)
                abort_q <= 1'b1;

            case (state_q)
                S_IDLE:
                    if (start) begin
                        // Any accepted START clears BYTES_DONE, even one that
                        // fails its parameter checks (C3).
                        bytes_done_q <= 32'd0;
                        mode_w_q     <= start_mode;
                        cur_src_q    <= src;
                        cur_dst_q    <= dst;
                        remaining_q  <= len;
                        desc_addr_q  <= desc_ptr;
                        desc_idx_q   <= 2'd0;
                        d_next_q     <= 32'd0;   // no stale LAST/IRQ flags in single mode
                    end

                S_DESC_WAIT:
                    if (mem_rvalid && !mem_err) begin
                        case (desc_idx_q)
                            2'd0: d_src_q  <= mem_rdata;
                            2'd1: d_dst_q  <= mem_rdata;
                            2'd2: d_len_q  <= mem_rdata;
                            default: d_next_q <= mem_rdata;
                        endcase
                        desc_idx_q <= desc_idx_q + 2'd1;
                    end

                S_DESC_CHK:
                    if (state_d == S_RD_REQ) begin
                        cur_src_q   <= d_src_q;
                        cur_dst_q   <= d_dst_q;
                        remaining_q <= d_len_q;
                    end

                S_RD_WAIT:
                    if (mem_rvalid && !mem_err)
                        data_q <= mem_rdata;

                S_WR_WAIT:
                    if (mem_rvalid && !mem_err) begin
                        bytes_done_q <= bytes_done_q + 32'd4;
                        remaining_q  <= remaining_q - 32'd4;
                        cur_src_q    <= cur_src_q + 32'd4;
                        cur_dst_q    <= cur_dst_q + 32'd4;
                    end

                S_SEG_END:
                    if (state_d == S_DESC_REQ) begin
                        desc_addr_q <= {d_next_q[31:4], 4'b0000};
                        desc_idx_q  <= 2'd0;
                    end

                default: ;
            endcase

`ifdef NIKASHA_MUT_ABORT_NO_BYTES
            // MUTANT 5: an abort loses the progress count.
            if (err_set && err_code == ERR_ABORT)
                bytes_done_q <= 32'd0;
`endif
        end
    end

    // ---- memory master outputs ----------------------------------------------
    // Request and address come straight from the state, which only changes on
    // mem_gnt, so they are stable until granted (C9).
    assign mem_req   = (state_q == S_DESC_REQ) || (state_q == S_RD_REQ) || (state_q == S_WR_REQ);
    assign mem_we    = (state_q == S_WR_REQ);
    assign mem_addr  = (state_q == S_DESC_REQ) ? (desc_addr_q + {28'd0, desc_idx_q, 2'b00}) :
                       (state_q == S_WR_REQ)   ? cur_dst_q : cur_src_q;
    assign mem_wdata = data_q;
`ifdef NIKASHA_MUT_LANE_LOST_UNDER_BACKPRESSURE
    // MUTANT 7: after a stalled read, the write drops byte lane 3. Only write
    // requests are affected and rd_stalled_q cannot change during one, so
    // the byte enables stay fixed for the whole request: the protocol stays
    // legal and only the data is wrong. It is the scoreboard's job to notice.
    assign mem_be    = (state_q == S_WR_REQ && rd_stalled_q) ? 4'b0111 : 4'b1111;
`else
    assign mem_be    = 4'b1111;
    wire   unused_rd_stalled = rd_stalled_q;
`endif

endmodule

`default_nettype wire
