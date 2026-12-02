// Nikasha Phase 4 system: the lowRISC Ibex core (third_party/ibex, unmodified)
// running Nikasha firmware, with Vahini attached.
//
// Memory map (seen by the core):
//   0x0010_0000 - 0x001F_FFFF  RAM, 1 MiB (code, data, DMA buffers). Reset PC = 0x0010_0080.
//   0x0002_0000                SIM: +0x0 console byte out, +0x4 DMA reset pulse,
//                                   +0x8 finisher (same encoding as QEMU's SiFive test device)
//   0x0003_0000 - 0x0003_0FFF  Vahini registers, through an APB bridge
//   anything else              bus error
// Vahini's memory master reaches the RAM only; any other address is a bus
// error, which is how DMA bus errors are injected on this platform.
// Vahini's IRQ drives Ibex fast interrupt 0 (mip bit 16).
//
// Every bus target answers one request at a time; responses come back in
// order, at least one cycle after the grant (the Ibex/Vahini protocol).

module nikasha_ibex_system (
    input  logic        clk_i,
    input  logic        rst_ni,
    output logic        finished_o,     // firmware wrote the finisher
    output logic [15:0] exit_code_o     // 0 = pass
);

    localparam logic [31:0] RAM_BASE  = 32'h0010_0000;
    localparam int unsigned RAM_WORDS = 256 * 1024;        // 1 MiB
    localparam logic [31:0] RAM_END   = RAM_BASE + 32'h0010_0000;
    localparam logic [19:0] SIM_PAGE  = 20'h00020;         // 0x0002_0xxx
    localparam logic [19:0] DMA_PAGE  = 20'h00030;         // 0x0003_0xxx

    function automatic logic in_ram(input logic [31:0] a);
        return (a >= RAM_BASE) && (a < RAM_END);
    endfunction

    function automatic logic [17:0] word_idx(input logic [31:0] a);
        logic [31:0] off;
        off = a - RAM_BASE;
        return off[19:2];
    endfunction

    // ---- RAM ----------------------------------------------------------------
    // Behavioural memory loaded from a hex image given as +RAMHEX=<file>.
    logic [31:0] mem [RAM_WORDS];
    initial begin
        string hex;
        if ($value$plusargs("RAMHEX=%s", hex))
            $readmemh(hex, mem);
        else
            $display("PARIKSHA FATAL ibex: no +RAMHEX=<file> given");
    end

    // ---- Ibex core ------------------------------------------------------------
    logic        instr_req, instr_gnt, instr_rvalid, instr_err;
    logic [31:0] instr_addr, instr_rdata;
    logic        data_req, data_gnt, data_rvalid, data_we, data_err;
    logic [3:0]  data_be;
    logic [31:0] data_addr, data_wdata, data_rdata;
    logic        dma_irq;

    ibex_top #(
        .RV32M           (ibex_pkg::RV32MFast),
        .RV32B           (ibex_pkg::RV32BNone),
        .RegFile         (ibex_pkg::RegFileFF),
        .DmBaseAddr      (32'h0010_0000),
        .DmAddrMask      (32'h0000_0003),
        .DmHaltAddr      (32'h0010_0000),
        .DmExceptionAddr (32'h0010_0000)
    ) u_ibex (
        .clk_i                   (clk_i),
        .rst_ni                  (rst_ni),
        .test_en_i               (1'b0),
        .scan_rst_ni             (1'b1),
        .ram_cfg_icache_tag_i    ('{default: prim_ram_1p_pkg::RAM_1P_CFG_REQ_DEFAULT}),
        .ram_cfg_icache_tag_o    (),
        .ram_cfg_icache_data_i   ('{default: prim_ram_1p_pkg::RAM_1P_CFG_REQ_DEFAULT}),
        .ram_cfg_icache_data_o   (),
        .hart_id_i               (32'b0),
        .boot_addr_i             (RAM_BASE),          // first fetch at boot_addr + 0x80
        .trvk_heap_base_addr_i   (32'h0),

        .instr_req_o             (instr_req),
        .instr_gnt_i             (instr_gnt),
        .instr_rvalid_i          (instr_rvalid),
        .instr_addr_o            (instr_addr),
        .instr_rdata_i           (instr_rdata),
        .instr_rdata_intg_i      (7'b0),
        .instr_err_i             (instr_err),

        .data_req_o              (data_req),
        .data_gnt_i              (data_gnt),
        .data_rvalid_i           (data_rvalid),
        .data_we_o               (data_we),
        .data_be_o               (data_be),
        .data_addr_o             (data_addr),
        .data_wdata_o            (data_wdata),
        .data_wdata_intg_o       (),
        .data_tag_o              (),
        .data_rdata_i            (data_rdata),
        .data_rdata_intg_i       (7'b0),
        .data_tag_i              (ibex_pkg::IbexMuBiOff),
        .data_err_i              (data_err),

        .trvk_revbm_req_o        (),
        .trvk_revbm_gnt_i        (1'b0),
        .trvk_revbm_rvalid_i     (1'b0),
        .trvk_revbm_addr_o       (),
        .trvk_revbm_rdata_i      ('0),
        .trvk_revbm_rdata_intg_i ('0),
        .trvk_revbm_err_i        (1'b0),

        .irq_software_i          (1'b0),
        .irq_timer_i             (1'b0),
        .irq_external_i          (1'b0),
        .irq_fast_i              ({14'b0, dma_irq}),
        .irq_nm_i                (1'b0),

        .scramble_key_valid_i    ('0),
        .scramble_key_i          ('0),
        .scramble_nonce_i        ('0),
        .scramble_req_o          (),

        .debug_req_i             (1'b0),
        .crash_dump_o            (),
        .double_fault_seen_o     (),

        .fetch_enable_i          (ibex_pkg::IbexMuBiOn),
        .mcounteren_writable_i   (ibex_pkg::IbexMuBiOn),
        .alert_minor_o           (),
        .alert_major_internal_o  (),
        .alert_major_bus_o       (),
        .core_sleep_o            (),
        .lockstep_cmp_en_o       (),

        .data_req_shadow_o       (),
        .data_we_shadow_o        (),
        .data_be_shadow_o        (),
        .data_addr_shadow_o      (),
        .data_wdata_shadow_o     (),
        .data_wdata_intg_shadow_o(),
        .instr_req_shadow_o      (),
        .instr_addr_shadow_o     (),
        .trvk_revbm_req_shadow_o (),
        .trvk_revbm_addr_shadow_o(),

        .cheriot_enable_i        (ibex_pkg::IbexMuBiOff),
        .cheriot_enable_shadow_i (ibex_pkg::IbexMuBiOff),
        .cheriot_enable_cmp_i    (ibex_pkg::IbexMuBiOff)
    );

    // ---- instruction port: RAM read, one cycle -------------------------------
    assign instr_gnt = instr_req;
    always_ff @(posedge clk_i) begin
        instr_rvalid <= rst_ni && instr_req;
        instr_err    <= !in_ram(instr_addr);
        instr_rdata  <= mem[word_idx(instr_addr)];
    end

    // ---- Vahini and its APB bridge ---------------------------------------------
    logic        dma_req, dma_gnt, dma_we, dma_rvalid, dma_err;
    logic [31:0] dma_addr, dma_wdata, dma_rdata;
    logic [3:0]  dma_be;
    logic        psel, penable, pwrite, pready, pslverr;
    logic [11:0] paddr;
    logic [31:0] pwdata, prdata;
    logic [2:0]  dma_rst_cnt;     // >0: Vahini held in reset (software DMA reset)

    vahini u_dma (
        .pclk       (clk_i),
        .presetn    (rst_ni && (dma_rst_cnt == 3'd0)),
        .psel       (psel),
        .penable    (penable),
        .pwrite     (pwrite),
        .paddr      (paddr),
        .pwdata     (pwdata),
        .prdata     (prdata),
        .pready     (pready),
        .pslverr    (pslverr),
        .mem_req    (dma_req),
        .mem_gnt    (dma_gnt),
        .mem_we     (dma_we),
        .mem_addr   (dma_addr),
        .mem_wdata  (dma_wdata),
        .mem_be     (dma_be),
        .mem_rvalid (dma_rvalid),
        .mem_rdata  (dma_rdata),
        .mem_err    (dma_err),
        .irq        (dma_irq)
    );

    // Core data-port decode.
    typedef enum logic [1:0] { T_RAM, T_SIM, T_DMA, T_ERR } target_e;
    target_e core_tgt;
    always_comb begin
        if (in_ram(data_addr))               core_tgt = T_RAM;
        else if (data_addr[31:12] == SIM_PAGE) core_tgt = T_SIM;
        else if (data_addr[31:12] == DMA_PAGE) core_tgt = T_DMA;
        else                                 core_tgt = T_ERR;
    end

    // APB bridge: a core access to Vahini becomes a setup phase, an access
    // phase (until pready), then one response cycle back to the core.
    typedef enum logic [1:0] { B_IDLE, B_SETUP, B_ACCESS, B_RESP } bridge_e;
    bridge_e     br_q;
    logic        br_we_q;
    logic [11:0] br_addr_q;
    logic [31:0] br_wdata_q, br_rdata_q;
    logic        br_err_q;
    wire         bridge_busy = (br_q != B_IDLE);

    assign psel    = (br_q == B_SETUP) || (br_q == B_ACCESS);
    assign penable = (br_q == B_ACCESS);
    assign pwrite  = br_we_q;
    assign paddr   = br_addr_q;
    assign pwdata  = br_wdata_q;

    // RAM data port: shared by the core and the DMA engine, round robin.
    wire core_ram_req = data_req && (core_tgt == T_RAM) && !bridge_busy;
    wire dma_ram_req  = dma_req && in_ram(dma_addr);
    logic dma_first_q;            // DMA wins the next collision
    wire core_ram_gnt = core_ram_req && (!dma_ram_req || !dma_first_q);
    wire dma_ram_gnt  = dma_ram_req && (!core_ram_req || dma_first_q);

    assign data_gnt = data_req && !bridge_busy && ((core_tgt == T_RAM) ? core_ram_gnt : 1'b1);
    // Out-of-RAM DMA requests are granted at once and answered with an error.
    assign dma_gnt  = dma_req && (in_ram(dma_addr) ? dma_ram_gnt : 1'b1);

    logic        core_rvalid_q, core_err_q;
    logic [31:0] core_rdata_q;
    logic        finished_q;
    logic [15:0] exit_code_q;

    always_ff @(posedge clk_i) begin
        if (!rst_ni) begin
            br_q          <= B_IDLE;
            dma_first_q   <= 1'b0;
            core_rvalid_q <= 1'b0;
            dma_rvalid    <= 1'b0;
            dma_rst_cnt   <= 3'd0;
            finished_q    <= 1'b0;
            exit_code_q   <= 16'd0;
        end else begin
            // Round robin: whoever got the RAM gives the other priority next time.
            if (core_ram_gnt) dma_first_q <= 1'b1;
            else if (dma_ram_gnt) dma_first_q <= 1'b0;

            if (dma_rst_cnt != 3'd0)
                dma_rst_cnt <= dma_rst_cnt - 3'd1;

            // Core responses from one-cycle targets (RAM, SIM, error).
            core_rvalid_q <= data_gnt && (core_tgt != T_DMA);
            core_err_q    <= (core_tgt == T_ERR);
            core_rdata_q  <= (core_tgt == T_RAM) ? mem[word_idx(data_addr)] : 32'h0;

            if (data_gnt && data_we) begin
                case (core_tgt)
                    T_RAM: for (int b = 0; b < 4; b++)
                               if (data_be[b]) mem[word_idx(data_addr)][8*b +: 8] <= data_wdata[8*b +: 8];
                    T_SIM: case (data_addr[3:2])
                               2'd0: begin
                                   $write("%c", data_wdata[7:0]);
                                   if (data_wdata[7:0] == 8'h0A) $fflush();
                               end
                               2'd1: dma_rst_cnt <= 3'd4;
                               2'd2: begin
                                   // 0x5555 = pass; (code << 16) | 0x3333 = fail with code.
                                   finished_q  <= 1'b1;
                                   exit_code_q <= (data_wdata[15:0] == 16'h5555) ? 16'd0 :
                                                  (data_wdata[15:0] == 16'h3333) ? data_wdata[31:16] : 16'hFFFF;
                               end
                               default: ;
                           endcase
                    default: ;
                endcase
            end

            // APB bridge.
            case (br_q)
                B_IDLE:
                    if (data_gnt && core_tgt == T_DMA) begin
                        br_q       <= B_SETUP;
                        br_we_q    <= data_we;
                        br_addr_q  <= data_addr[11:0];
                        br_wdata_q <= data_wdata;
                    end
                B_SETUP:  br_q <= B_ACCESS;
                B_ACCESS: if (pready) begin
                              br_rdata_q <= prdata;
                              br_err_q   <= pslverr;
                              br_q       <= B_RESP;
                          end
                default:  br_q <= B_IDLE;   // B_RESP: response delivered this cycle
            endcase

            // DMA master responses: RAM access or bus error, one cycle later.
            dma_rvalid <= dma_gnt;
            dma_err    <= !in_ram(dma_addr);
            dma_rdata  <= in_ram(dma_addr) ? mem[word_idx(dma_addr)] : 32'hBADC0DE5;
            if (dma_ram_gnt && dma_we)
                for (int b = 0; b < 4; b++)
                    if (dma_be[b]) mem[word_idx(dma_addr)][8*b +: 8] <= dma_wdata[8*b +: 8];
        end
    end

    assign data_rvalid = core_rvalid_q || (br_q == B_RESP);
    assign data_rdata  = (br_q == B_RESP) ? br_rdata_q : core_rdata_q;
    assign data_err    = (br_q == B_RESP) ? br_err_q : core_err_q;

    assign finished_o  = finished_q;
    assign exit_code_o = exit_code_q;

endmodule
