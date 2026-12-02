// Setu backend `rtl`: the tests drive the Vahini RTL, simulated by Verilator.
//
// Register access is a real APB3 transfer (setup phase, then access
// phase). Memory is MemModel with seeded random back-pressure and latency.
// Simulated time advances only inside Setu calls; one tick = one clock.
//
// Environment:
//   NIKASHA_SEED   random seed for the memory model (default 1)
//   NIKASHA_BP     back-pressure: none | light | heavy (default light)
//   NIKASHA_TRACE  write a VCD waveform to this file

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "Vvahini.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

#include "mem_model.h"
#include "setu.h"

namespace {

constexpr uint32_t kDmaBase = 0x40000000u;    // same register window as `model`
constexpr uint32_t kMemBase = 0x80000000u;
constexpr uint32_t kMemSize = 1024u * 1024u;
constexpr uint32_t kErrAddr = kMemBase + 0x20000u;
constexpr uint64_t kMaxCycles = 200000000ull; // runaway guard

std::unique_ptr<VerilatedContext> ctx;
std::unique_ptr<Vvahini> top;
std::unique_ptr<VerilatedVcdC> vcd;
MemModel mem(kMemBase, kMemSize);
uint64_t cycles = 0;

[[noreturn]] void fatal(const std::string &what) {
    std::printf("PARIKSHA FATAL rtl cycle=%llu: %s\n", (unsigned long long)cycles, what.c_str());
    std::fflush(stdout);
    std::exit(4);
}

void dump() {
    if (vcd)
        vcd->dump((vluint64_t)ctx->time());
}

// One clock cycle. With pclk low, let the DUT's combinational outputs
// settle, give it this cycle's memory inputs, then raise pclk so DUT and
// memory model both sample the same values at the same edge.
void cycle() {
    top->pclk = 0;
    top->eval();
    ctx->timeInc(5);
    dump();

    MemRequest r;
    r.req = top->mem_req;
    r.we = top->mem_we;
    r.addr = top->mem_addr;
    r.wdata = top->mem_wdata;
    r.be = top->mem_be;
    bool gnt, rvalid, err;
    uint32_t rdata;
    mem.drive(r, cycles, gnt, rvalid, rdata, err);
    top->mem_gnt = gnt;
    top->mem_rvalid = rvalid;
    top->mem_rdata = rdata;
    top->mem_err = err;
    top->eval();

    top->pclk = 1;
    top->eval();
    ctx->timeInc(5);
    dump();

    std::string violation = mem.commit(r, gnt, rvalid, cycles);
    if (!violation.empty())
        fatal("memory protocol: " + violation);
    if (++cycles > kMaxCycles)
        fatal("cycle limit reached");
}

uint32_t apb(bool write, uint32_t addr, uint32_t wdata) {
    // Setup phase: select the slave, present address and data.
    top->psel = 1;
    top->penable = 0;
    top->pwrite = write;
    top->paddr = addr & 0xFFFu;
    top->pwdata = wdata;
    cycle();
    // Access phase: the transfer completes on the edge where pready is high.
    top->penable = 1;
    uint32_t rdata;
    for (;;) {
        top->eval();
        rdata = top->prdata;
        bool ready = top->pready;
        cycle();
        if (ready)
            break;
    }
    top->psel = 0;
    top->penable = 0;
    top->eval();
    return rdata;
}

bool in_dma_window(uint32_t addr) { return addr >= kDmaBase && addr < kDmaBase + 0x1000u; }

void reset_dut() {
    top->presetn = 0;
    top->psel = 0;
    top->penable = 0;
    for (int i = 0; i < 3; i++)
        cycle();
    top->presetn = 1;
    mem.reset();
    cycle();
}

}  // namespace

extern "C" {

void setu_init(void) {
    ctx = std::make_unique<VerilatedContext>();
    top = std::make_unique<Vvahini>(ctx.get());

    const char *seed_s = std::getenv("NIKASHA_SEED");
    const char *bp = std::getenv("NIKASHA_BP");
    uint32_t seed = seed_s ? (uint32_t)std::strtoul(seed_s, nullptr, 0) : 1u;
    std::string bp_s = bp ? bp : "light";
    int gnt_max, lat_max;
    if (bp_s == "none") {
        gnt_max = 0; lat_max = 1;
    } else if (bp_s == "heavy") {
        gnt_max = 8; lat_max = 8;
    } else {
        bp_s = "light"; gnt_max = 2; lat_max = 3;
    }
    mem.configure(seed, gnt_max, lat_max);
    mem.set_error_addr(kErrAddr, true);

    if (const char *trace = std::getenv("NIKASHA_TRACE")) {
        Verilated::traceEverOn(true);
        vcd = std::make_unique<VerilatedVcdC>();
        top->trace(vcd.get(), 99);
        vcd->open(trace);
    }
    // Printed so any run can be reproduced exactly.
    std::printf("PARIKSHA INFO rtl seed=%u backpressure=%s gnt_max=%d lat_max=%d\n",
                seed, bp_s.c_str(), gnt_max, lat_max);
    reset_dut();
}

uint32_t setu_caps(void) { return CAP_DMA; }
const char *setu_platform_name(void) { return "rtl"; }

void setu_console_putc(char c) {
    std::putchar(c);
    if (c == '\n')
        std::fflush(stdout);
}

void setu_exit(int code) {
    std::printf("PARIKSHA INFO rtl cycles=%llu\n", (unsigned long long)cycles);
    std::fflush(stdout);
    if (vcd)
        vcd->close();
    top->final();
    std::exit(code);
}

uint32_t setu_read32(uint32_t addr) { return in_dma_window(addr) ? apb(false, addr, 0) : 0; }

void setu_write32(uint32_t addr, uint32_t value) {
    if (in_dma_window(addr))
        apb(true, addr, value);
}

uint32_t setu_dma_base(void) { return kDmaBase; }
void setu_dma_reset(void) { reset_dut(); }

bool setu_irq_pending(void) {
    top->eval();
    return top->irq;
}

bool setu_wait_irq(uint32_t timeout_ticks) {
    for (uint32_t i = 0; i < timeout_ticks; i++) {
        if (setu_irq_pending())
            return true;
        cycle();
    }
    return setu_irq_pending();
}

void setu_delay(uint32_t ticks) {
    while (ticks--)
        cycle();
}

uint32_t setu_mem_base(void) { return kMemBase; }
uint32_t setu_mem_size(void) { return kMemSize; }

void setu_mem_write(uint32_t addr, const void *buf, uint32_t n) {
    if (!mem.in_range(addr, n))
        fatal("setu_mem_write outside the memory window");
    std::memcpy(mem.backdoor(addr), buf, n);
}

void setu_mem_read(uint32_t addr, void *buf, uint32_t n) {
    if (!mem.in_range(addr, n))
        fatal("setu_mem_read outside the memory window");
    std::memcpy(buf, mem.backdoor(addr), n);
}

uint32_t setu_mem_error_addr(void) { return kErrAddr; }

}  // extern "C"
