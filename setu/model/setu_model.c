/*
 * Setu backend `model`: the tests drive Pratibimba directly.
 *
 * Time: the model has no clock, so each register access first advances the
 * engine by one step (one word or one descriptor fetch). A test polling
 * STATUS therefore watches the transfer make progress, and an ABORT
 * written right after START lands mid-transfer, as on real hardware.
 */
#include <stdio.h>
#include <stdlib.h>
#include "setu.h"
#include "pratibimba.h"

#define MODEL_DMA_BASE  0x40000000u   /* register window, same as the rtl platform */
#define MODEL_MEM_BASE  0x80000000u
#define MODEL_MEM_SIZE  (1024u * 1024u)
#define MODEL_ERR_ADDR  (MODEL_MEM_BASE + 0x20000u)   /* accesses here return a bus error */

static prat_sys_t *sys;

static void fatal(const char *what)
{
    printf("PARIKSHA FATAL model: %s\n", what);
    fflush(stdout);
    exit(4);
}

void setu_init(void)
{
    sys = prat_sys_new(MODEL_MEM_BASE, MODEL_MEM_SIZE);
    if (!sys)
        fatal("out of memory");
    prat_sys_set_error_addr(sys, MODEL_ERR_ADDR, 1);
}

uint32_t setu_caps(void) { return CAP_DMA; }
const char *setu_platform_name(void) { return "model"; }

void setu_console_putc(char c)
{
    putchar(c);
    if (c == '\n')
        fflush(stdout);
}

void setu_exit(int code)
{
    fflush(stdout);
    prat_sys_free(sys);
    exit(code);
}

static int in_dma_window(uint32_t addr)
{
    return addr >= MODEL_DMA_BASE && addr < MODEL_DMA_BASE + 0x1000u;
}

uint32_t setu_read32(uint32_t addr)
{
    prat_sys_step(sys);
    return in_dma_window(addr) ? prat_sys_read32(sys, addr - MODEL_DMA_BASE) : 0;
}

void setu_write32(uint32_t addr, uint32_t value)
{
    prat_sys_step(sys);
    if (in_dma_window(addr))
        prat_sys_write32(sys, addr - MODEL_DMA_BASE, value);
}

uint32_t setu_dma_base(void) { return MODEL_DMA_BASE; }
void setu_dma_reset(void) { prat_sys_reset(sys); }
bool setu_irq_pending(void) { return prat_sys_irq(sys) != 0; }

bool setu_wait_irq(uint32_t timeout_ticks)
{
    for (uint32_t i = 0; i < timeout_ticks; i++) {
        if (prat_sys_irq(sys))
            return true;
        if (!prat_sys_step(sys))
            return prat_sys_irq(sys) != 0;   /* idle: nothing more will happen */
    }
    return prat_sys_irq(sys) != 0;
}

void setu_delay(uint32_t ticks)
{
    while (ticks--)
        prat_sys_step(sys);
}

uint32_t setu_mem_base(void) { return MODEL_MEM_BASE; }
uint32_t setu_mem_size(void) { return MODEL_MEM_SIZE; }

void setu_mem_write(uint32_t addr, const void *buf, uint32_t n)
{
    if (prat_sys_mem_write(sys, addr, buf, n))
        fatal("setu_mem_write outside the memory window");
}

void setu_mem_read(uint32_t addr, void *buf, uint32_t n)
{
    if (prat_sys_mem_read(sys, addr, buf, n))
        fatal("setu_mem_read outside the memory window");
}

uint32_t setu_mem_error_addr(void) { return MODEL_ERR_ADDR; }
