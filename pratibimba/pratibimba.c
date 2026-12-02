/*
 * Pratibimba: transaction-level reference model of Vahini v1.
 * Every rule here cites the spec clause it implements (docs/VAHINI_SPEC.md).
 */
#include <stdlib.h>
#include <string.h>
#include "pratibimba.h"

void prat_init(prat_t *p, prat_mem_read_t rd, prat_mem_write_t wr, void *ctx)
{
    memset(p, 0, sizeof(*p));
    p->rd = rd;
    p->wr = wr;
    p->ctx = ctx;
}

void prat_reset(prat_t *p)
{
    prat_mem_read_t rd = p->rd;
    prat_mem_write_t wr = p->wr;
    void *ctx = p->ctx;
    prat_init(p, rd, wr, ctx);   /* every register to its reset value (C13) */
}

int prat_busy(const prat_t *p) { return p->state != PRAT_IDLE; }

int prat_irq(const prat_t *p)
{
    return p->irq_en && (p->done || p->err);   /* level interrupt (section 5) */
}

static void finish_error(prat_t *p, uint32_t code)
{
    p->err = 1;
    p->err_code = code;
    p->state = PRAT_IDLE;
    p->abort_pending = 0;
}

static void finish_done(prat_t *p)
{
    p->done = 1;
    p->state = PRAT_IDLE;
    p->abort_pending = 0;
}

static int misaligned4(uint32_t a) { return (a & 3u) != 0; }
static int bad_len(uint32_t n) { return n == 0 || (n & 3u) != 0; }

static void start(prat_t *p, uint32_t mode)
{
    /* C3: an accepted START clears the previous result. */
    p->done = 0;
    p->err = 0;
    p->err_code = 0;
    p->bytes_done = 0;
    p->abort_pending = 0;
    p->w_mode = mode;

    if (!mode) {
        /* C5: alignment before length; errors at START never go busy. */
        if (misaligned4(p->src) || misaligned4(p->dst)) {
            finish_error(p, VAHINI_ERR_ALIGN);
            return;
        }
        if (bad_len(p->len)) {
            finish_error(p, VAHINI_ERR_LEN);
            return;
        }
        p->cur_src = p->src;
        p->cur_dst = p->dst;
        p->remaining = p->len;
        p->d_next = 0;
        p->state = PRAT_COPY;
    } else {
        if (p->desc_ptr & 0xFu) {
            finish_error(p, VAHINI_ERR_DESC);
            return;
        }
        p->desc_addr = p->desc_ptr;
        p->state = PRAT_DESC_FETCH;
    }
}

void prat_write32(prat_t *p, uint32_t offset, uint32_t value)
{
    switch (offset) {
    case VAHINI_CTRL:
        p->irq_en = (value & VAHINI_CTRL_IRQ_EN) ? 1 : 0;
        p->mode = (value & VAHINI_CTRL_MODE) ? 1 : 0;
        /* C4: START only when idle and not combined with ABORT. */
        if ((value & VAHINI_CTRL_START) && !(value & VAHINI_CTRL_ABORT) && !prat_busy(p))
            start(p, p->mode);   /* C2: uses the MODE from this same write */
        /* C7: ABORT while busy is recorded; while idle it is ignored. */
        if ((value & VAHINI_CTRL_ABORT) && prat_busy(p))
            p->abort_pending = 1;
        break;
    case VAHINI_STATUS:
        /* W1C. Hardware sets can't coincide with this in a stepped model. */
        if (value & VAHINI_ST_DONE)
            p->done = 0;
        if (value & VAHINI_ST_ERR) {
            p->err = 0;
            p->err_code = 0;
        }
        break;
    case VAHINI_SRC:      p->src = value; break;
    case VAHINI_DST:      p->dst = value; break;
    case VAHINI_LEN:      p->len = value; break;
    case VAHINI_DESC_PTR: p->desc_ptr = value; break;
    default: break;       /* ID, BYTES_DONE, unmapped: ignored (C1) */
    }
}

uint32_t prat_read32(prat_t *p, uint32_t offset)
{
    switch (offset) {
    case VAHINI_ID:         return VAHINI_ID_VALUE;
    case VAHINI_CTRL:       return (p->irq_en ? VAHINI_CTRL_IRQ_EN : 0) |
                                   (p->mode ? VAHINI_CTRL_MODE : 0);
    case VAHINI_STATUS:     return (prat_busy(p) ? VAHINI_ST_BUSY : 0) |
                                   (p->done ? VAHINI_ST_DONE : 0) |
                                   (p->err ? VAHINI_ST_ERR : 0) |
                                   ((p->err_code & 0xFu) << 4);
    case VAHINI_SRC:        return p->src;
    case VAHINI_DST:        return p->dst;
    case VAHINI_LEN:        return p->len;
    case VAHINI_DESC_PTR:   return p->desc_ptr;
    case VAHINI_BYTES_DONE: return p->bytes_done;
    default:                return 0;   /* C1 */
    }
}

/* One descriptor fetch: words 0..3 in order, stopping at the first bus
 * error (C6, C8), then the descriptor checks (C5). */
static void step_fetch(prat_t *p)
{
    uint32_t w[4];
    for (unsigned i = 0; i < 4; i++) {
        if (p->rd(p->ctx, p->desc_addr + 4u * i, &w[i])) {
            finish_error(p, VAHINI_ERR_BUS);
            return;
        }
    }
    p->d_src = w[0];
    p->d_dst = w[1];
    p->d_len = w[2];
    p->d_next = w[3];
    if (misaligned4(p->d_src) || misaligned4(p->d_dst)) {
        finish_error(p, VAHINI_ERR_ALIGN);
        return;
    }
    if (bad_len(p->d_len)) {
        finish_error(p, VAHINI_ERR_LEN);
        return;
    }
    p->cur_src = p->d_src;
    p->cur_dst = p->d_dst;
    p->remaining = p->d_len;
    p->state = PRAT_COPY;
}

/* A transfer or descriptor has copied its last word. */
static void segment_end(prat_t *p)
{
    if (!p->w_mode || (p->d_next & VAHINI_DESC_LAST)) {
        finish_done(p);
        return;
    }
    if (p->d_next & VAHINI_DESC_IRQ)
        p->done = 1;   /* C8: intermediate completion, BUSY stays 1 */
    p->desc_addr = p->d_next & 0xFFFFFFF0u;
    p->state = PRAT_DESC_FETCH;
}

/* One word: read, then write (section 5, forward copy; C6 on errors). */
static void step_copy(prat_t *p)
{
    uint32_t data;
    if (p->rd(p->ctx, p->cur_src, &data)) {
        finish_error(p, VAHINI_ERR_BUS);
        return;
    }
    if (p->wr(p->ctx, p->cur_dst, data)) {
        finish_error(p, VAHINI_ERR_BUS);
        return;
    }
    p->bytes_done += 4;
    p->remaining -= 4;
    p->cur_src += 4;
    p->cur_dst += 4;
    if (p->remaining == 0)
        segment_end(p);   /* completion beats a pending abort on the last word */
}

int prat_step(prat_t *p)
{
    if (p->state == PRAT_IDLE)
        return 0;
    /* C7: an abort takes effect at a step boundary, which is a word (or
     * whole-descriptor-fetch) boundary. */
    if (p->abort_pending) {
        finish_error(p, VAHINI_ERR_ABORT);
        return 1;
    }
    if (p->state == PRAT_DESC_FETCH)
        step_fetch(p);
    else
        step_copy(p);
    return 1;
}

uint32_t prat_run(prat_t *p, uint32_t max_steps)
{
    uint32_t n = 0;
    while (n < max_steps && prat_step(p))
        n++;
    return n;
}

/* ---- convenience system ---------------------------------------------------- */

struct prat_sys {
    prat_t eng;
    uint8_t *mem;
    uint32_t base, size;
    uint32_t err_addr;
    int err_enabled;
};

static int sys_in_range(const prat_sys_t *s, uint32_t addr, uint32_t n)
{
    return addr >= s->base && n <= s->size && addr - s->base <= s->size - n;
}

static int sys_rd(void *ctx, uint32_t addr, uint32_t *data)
{
    prat_sys_t *s = ctx;
    if ((s->err_enabled && (addr & ~3u) == s->err_addr) || !sys_in_range(s, addr, 4))
        return 1;   /* injected or out-of-range: bus error */
    memcpy(data, s->mem + (addr - s->base), 4);   /* little-endian host */
    return 0;
}

static int sys_wr(void *ctx, uint32_t addr, uint32_t data)
{
    prat_sys_t *s = ctx;
    if ((s->err_enabled && (addr & ~3u) == s->err_addr) || !sys_in_range(s, addr, 4))
        return 1;
    memcpy(s->mem + (addr - s->base), &data, 4);
    return 0;
}

prat_sys_t *prat_sys_new(uint32_t mem_base, uint32_t mem_size)
{
    prat_sys_t *s = calloc(1, sizeof(*s));
    if (!s)
        return NULL;
    s->mem = calloc(1, mem_size);
    if (!s->mem) {
        free(s);
        return NULL;
    }
    s->base = mem_base;
    s->size = mem_size;
    prat_init(&s->eng, sys_rd, sys_wr, s);
    return s;
}

void prat_sys_free(prat_sys_t *s)
{
    if (s) {
        free(s->mem);
        free(s);
    }
}

void prat_sys_reset(prat_sys_t *s) { prat_reset(&s->eng); }

void prat_sys_set_error_addr(prat_sys_t *s, uint32_t addr, int enable)
{
    s->err_addr = addr & ~3u;
    s->err_enabled = enable;
}

int prat_sys_mem_write(prat_sys_t *s, uint32_t addr, const void *buf, uint32_t n)
{
    if (!sys_in_range(s, addr, n))
        return -1;
    memcpy(s->mem + (addr - s->base), buf, n);
    return 0;
}

int prat_sys_mem_read(prat_sys_t *s, uint32_t addr, void *buf, uint32_t n)
{
    if (!sys_in_range(s, addr, n))
        return -1;
    memcpy(buf, s->mem + (addr - s->base), n);
    return 0;
}

uint32_t prat_sys_read32(prat_sys_t *s, uint32_t offset) { return prat_read32(&s->eng, offset); }
void prat_sys_write32(prat_sys_t *s, uint32_t offset, uint32_t value) { prat_write32(&s->eng, offset, value); }
int prat_sys_step(prat_sys_t *s) { return prat_step(&s->eng); }
uint32_t prat_sys_run(prat_sys_t *s, uint32_t max_steps) { return prat_run(&s->eng, max_steps); }
int prat_sys_busy(prat_sys_t *s) { return prat_busy(&s->eng); }
int prat_sys_irq(prat_sys_t *s) { return prat_irq(&s->eng); }
