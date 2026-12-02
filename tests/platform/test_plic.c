/*
 * PLIC tests, using UART0 receive as the interrupt source.
 *
 * The host runner types characters into QEMU's console when a test prints
 * a HOST_SEND line, so these tests need CAP_UART_RX. The path under test:
 *   UART RX data -> UART IRQ line (IER.ERBFI) -> PLIC source 10 gateway ->
 *   priority vs threshold -> context 0 enable -> mip.MEIP -> mie.MEIE ->
 *   mstatus.MIE -> trap -> claim -> drain UART -> complete.
 */
#include <stdbool.h>
#include "pariksha.h"
#include "mula/clint.h"
#include "mula/csr.h"
#include "mula/platform_virt.h"
#include "mula/plic.h"
#include "mula/uart.h"

#define SRC  VIRT_UART0_IRQ
#define CTX  VIRT_PLIC_CTX_M0

static volatile uint32_t ext_count;
static volatile uint32_t last_source;
static volatile uint32_t rx_n;
static volatile char rx_buf[32];

#define WAIT_UNTIL(cond, us) ({                                        \
        uint64_t wu_end_ = clint_mtime() + clint_us_to_ticks(us);       \
        while (!(cond) && clint_mtime() < wu_end_)                      \
            ;                                                           \
        (bool)(cond); })

static void uart_isr(uint32_t source)
{
    last_source = source;
    ext_count = ext_count + 1;
    /* Drain everything: the UART holds its IRQ line high while data is
     * waiting, so leaving a byte would re-trigger right after complete. */
    int c;
    while ((c = uart_getc_nonblock()) >= 0)
        if (rx_n < sizeof(rx_buf))
            rx_buf[rx_n++] = (char)c;
}

static void setup(uint32_t priority, uint32_t threshold, bool hart_irqs)
{
    csr_clear(mstatus, MSTATUS_MIE);
    uart_rx_drain();
    rx_n = 0;
    ext_count = 0;
    last_source = 0;
    plic_set_priority(SRC, priority);
    plic_set_threshold(CTX, threshold);
    plic_enable(CTX, SRC, true);
    plic_register(SRC, uart_isr);
    uart_rx_irq_enable(true);
    if (hart_irqs) {
        csr_set(mie, MIE_MEIE);
        csr_set(mstatus, MSTATUS_MIE);
    }
}

static void teardown(void)
{
    csr_clear(mstatus, MSTATUS_MIE);
    csr_clear(mie, MIE_MEIE);
    uart_rx_irq_enable(false);
    plic_enable(CTX, SRC, false);
    plic_set_threshold(CTX, 0);
    plic_set_priority(SRC, 0);
    uart_rx_drain();
}

static bool buf_equals(const char *s)
{
    uint32_t i = 0;
    for (; s[i]; i++)
        if (i >= rx_n || rx_buf[i] != s[i])
            return false;
    return i == rx_n;
}

TEST(plic_uart_rx_interrupt, CAP_PLIC | CAP_UART | CAP_UART_RX)
{
    setup(1, 0, true);
    pariksha_host_send("nikasha");
    bool got = WAIT_UNTIL(rx_n >= 7, 5000000);
    clint_delay_us(1000);
    uint32_t leftover = plic_claim(CTX);         /* nothing should remain */
    if (leftover)
        plic_complete(CTX, leftover);
    teardown();

    CHECK(got);
    CHECK(buf_equals("nikasha"));
    CHECK_EQ(last_source, SRC);
    CHECK(ext_count >= 1);
    CHECK_EQ(leftover, 0);
}

/* Claim/complete by polling, with the hart's interrupts off: the PLIC
 * still collects the request, and claim hands it over. */
TEST(plic_claim_complete_polled, CAP_PLIC | CAP_UART | CAP_UART_RX)
{
    setup(1, 0, false);
    pariksha_host_send("ab");
    bool pending = WAIT_UNTIL(plic_is_pending(SRC), 5000000);
    bool meip = (csr_read(mip) & MIP_MEIP) != 0; /* PLIC asserts MEIP to the hart */
    uint32_t claimed = plic_claim(CTX);
    /* After claim the gateway holds the source: not pending, even though
     * the UART line is still high (data not drained yet). */
    bool pending_after_claim = plic_is_pending(SRC);
    clint_delay_us(1000);                        /* let the second byte land */
    int c1 = uart_getc_nonblock();
    int c2 = uart_getc_nonblock();
    plic_complete(CTX, claimed);
    uint32_t second = plic_claim(CTX);           /* UART drained: nothing new */
    if (second)
        plic_complete(CTX, second);
    teardown();

    CHECK(pending);
    CHECK(meip);
    CHECK_EQ(claimed, SRC);
    CHECK(!pending_after_claim);
    CHECK_EQ(c1, 'a');
    CHECK_EQ(c2, 'b');
    CHECK_EQ(second, 0);
}

/* The threshold masks sources with priority <= threshold: the request
 * stays pending in the PLIC but never reaches the hart. Lowering the
 * threshold delivers it. */
TEST(plic_threshold_masks_equal_priority, CAP_PLIC | CAP_UART | CAP_UART_RX)
{
    setup(1, 1, true);
    pariksha_host_send("x");
    bool pending = WAIT_UNTIL(plic_is_pending(SRC), 5000000);
    clint_delay_us(2000);
    uint32_t count_masked = ext_count;

    plic_set_threshold(CTX, 0);
    bool taken = WAIT_UNTIL(ext_count >= 1, 1000000);
    teardown();

    CHECK(pending);
    CHECK_EQ(count_masked, 0);
    CHECK(taken);
    CHECK(buf_equals("x"));
}
