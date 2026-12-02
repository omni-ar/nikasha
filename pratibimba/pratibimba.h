/*
 * Pratibimba: transaction-level C reference model of Vahini v1.
 *
 * Same register map and semantics as the RTL (docs/VAHINI_SPEC.md), but no
 * clock: the engine advances one *step* at a time, where a step is one
 * descriptor fetch or one word copied (spec section 8).
 *
 * One model, two consumers: the `model` platform links it as a static
 * library, and the cocotb scoreboard loads the same code as a shared
 * library through ctypes. A second model written in Python could drift
 * from this one; one model can't disagree with itself.
 */
#ifndef PRATIBIMBA_H
#define PRATIBIMBA_H

#include <stdint.h>
#include "vahini_regs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Memory callbacks: return 0 on success, non-zero for a bus error. */
typedef int (*prat_mem_read_t)(void *ctx, uint32_t addr, uint32_t *data);
typedef int (*prat_mem_write_t)(void *ctx, uint32_t addr, uint32_t data);

typedef enum { PRAT_IDLE = 0, PRAT_DESC_FETCH, PRAT_COPY } prat_state_t;

typedef struct {
    /* programmer-visible registers */
    uint32_t irq_en, mode, src, dst, len, desc_ptr;
    uint32_t done, err, err_code, bytes_done;
    /* engine */
    prat_state_t state;
    uint32_t w_mode;            /* MODE latched at START */
    uint32_t cur_src, cur_dst, remaining;
    uint32_t desc_addr, d_src, d_dst, d_len, d_next;
    uint32_t abort_pending;
    /* memory */
    prat_mem_read_t rd;
    prat_mem_write_t wr;
    void *ctx;
} prat_t;

void     prat_init(prat_t *p, prat_mem_read_t rd, prat_mem_write_t wr, void *ctx);
void     prat_reset(prat_t *p);
uint32_t prat_read32(prat_t *p, uint32_t offset);
void     prat_write32(prat_t *p, uint32_t offset, uint32_t value);
/* Advance one step. Returns 1 if the engine was busy (did work), 0 if idle. */
int      prat_step(prat_t *p);
/* Step until idle or max_steps; returns the number of steps taken. */
uint32_t prat_run(prat_t *p, uint32_t max_steps);
int      prat_busy(const prat_t *p);
int      prat_irq(const prat_t *p);

/* ---- convenience system: model + flat memory + bus-error injection --------
 * Used by the model platform and by Python (ctypes) as an opaque handle. */
typedef struct prat_sys prat_sys_t;

prat_sys_t *prat_sys_new(uint32_t mem_base, uint32_t mem_size);
void        prat_sys_free(prat_sys_t *s);
void        prat_sys_reset(prat_sys_t *s);
/* Accesses to this word address return a bus error (enable = 0 to clear). */
void        prat_sys_set_error_addr(prat_sys_t *s, uint32_t addr, int enable);
int         prat_sys_mem_write(prat_sys_t *s, uint32_t addr, const void *buf, uint32_t n);
int         prat_sys_mem_read(prat_sys_t *s, uint32_t addr, void *buf, uint32_t n);
uint32_t    prat_sys_read32(prat_sys_t *s, uint32_t offset);
void        prat_sys_write32(prat_sys_t *s, uint32_t offset, uint32_t value);
int         prat_sys_step(prat_sys_t *s);
uint32_t    prat_sys_run(prat_sys_t *s, uint32_t max_steps);
int         prat_sys_busy(prat_sys_t *s);
int         prat_sys_irq(prat_sys_t *s);

#ifdef __cplusplus
}
#endif

#endif
