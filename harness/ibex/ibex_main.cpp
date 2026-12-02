// Verilator main for the Ibex + Vahini system (Phase 4).
//
// Runs the clock until the firmware writes the finisher, then exits with
// the firmware's code, so pass/fail reaches the host as a process exit
// code exactly as on QEMU.
//
// usage: nikasha_ibex_sim +RAMHEX=<image.hex>
// env:   NIKASHA_MAX_CYCLES (default 200000000)

#include <cstdio>
#include <cstdlib>
#include <memory>

#include "Vnikasha_ibex_system.h"
#include "verilated.h"

int main(int argc, char **argv) {
    auto ctx = std::make_unique<VerilatedContext>();
    ctx->commandArgs(argc, argv);
    auto top = std::make_unique<Vnikasha_ibex_system>(ctx.get());

    const char *max_s = std::getenv("NIKASHA_MAX_CYCLES");
    unsigned long long max_cycles = max_s ? std::strtoull(max_s, nullptr, 0) : 200000000ull;
    unsigned long long cycles = 0;

    auto tick = [&]() {
        top->clk_i = 0;
        top->eval();
        ctx->timeInc(5);
        top->clk_i = 1;
        top->eval();
        ctx->timeInc(5);
        cycles++;
    };

    // Reset must have a real falling edge. Ibex uses asynchronous resets
    // (always_ff @(posedge clk or negedge rst_ni)) and its core clock is
    // gated, so holding rst_ni at 0 from time zero never triggers them:
    // Verilator is 2-state, there is no X->0 edge, and every flop keeps its
    // initial 0. (Priv level 0 = U-mode made every CSR access illegal.)
    top->rst_ni = 1;
    tick();
    top->rst_ni = 0;
    for (int i = 0; i < 10; i++)
        tick();
    top->rst_ni = 1;

    while (!top->finished_o && cycles < max_cycles && !ctx->gotFinish())
        tick();

    std::fflush(stdout);
    if (!top->finished_o) {
        std::printf("\nPARIKSHA FATAL ibex: no finisher write after %llu cycles\n", cycles);
        std::fflush(stdout);
        return 4;
    }
    std::printf("PARIKSHA INFO ibex cycles=%llu\n", cycles);
    int code = top->exit_code_o;
    top->final();
    std::fflush(stdout);
    return code;
}
