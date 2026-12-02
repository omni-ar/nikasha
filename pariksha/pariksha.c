/*
 * Pariksha runner (target side): walks the test registry, applies the
 * capability filter, runs each test and prints one result line per test.
 * The host runner (pariksha/runner/) parses those lines.
 */
#include <stdbool.h>
#include <stdint.h>
#include "pariksha.h"

/* Bounds of the `pariksha_tests` section. The bare-metal linker script
 * defines them explicitly; on hosted builds GNU ld generates them because
 * the section name is a valid C identifier. */
extern const pariksha_test_t *const __start_pariksha_tests[];
extern const pariksha_test_t *const __stop_pariksha_tests[];

/* State of the test currently running. */
static struct {
    bool failed;
    bool skipped;
    const char *file;
    int line;
    const char *expr;
    const char *ea, *eb;
    uint64_t a, b;
    bool is_eq;
    const char *skip_reason;
} cur;

/* Only the first failure of a test is kept: a CHECK inside a helper
 * returns from the helper, not the test, and later failures are usually
 * consequences of the first one. */
void pariksha_fail(const char *file, int line, const char *expr)
{
    if (cur.failed)
        return;
    cur.failed = true;
    cur.file = file;
    cur.line = line;
    cur.expr = expr;
    cur.is_eq = false;
}

void pariksha_fail_eq(const char *file, int line, const char *ea, const char *eb,
                      uint64_t a, uint64_t b)
{
    if (cur.failed)
        return;
    cur.failed = true;
    cur.file = file;
    cur.line = line;
    cur.ea = ea;
    cur.eb = eb;
    cur.a = a;
    cur.b = b;
    cur.is_eq = true;
}

void pariksha_skip(const char *reason)
{
    cur.skipped = true;
    cur.skip_reason = reason;
}

void pariksha_host_send(const char *text)
{
    /* The host runner watches for this line and writes `text` to our
     * console input. The text must not contain spaces. */
    pk_printf("PARIKSHA HOST_SEND %s\n", text);
}

static void print_missing_caps(uint32_t missing)
{
    static const char *const names[] = SETU_CAP_NAMES;
    bool first = true;
    pk_printf("missing ");
    for (unsigned i = 0; i < SETU_CAP_COUNT; i++) {
        if (missing & (1u << i)) {
            pk_printf("%s%s", first ? "" : ",", names[i]);
            first = false;
        }
    }
}

int pariksha_run_all(void)
{
    const pariksha_test_t *const *t;
    uint32_t caps = setu_caps();
    unsigned total = (unsigned)(__stop_pariksha_tests - __start_pariksha_tests);
    unsigned pass = 0, fail = 0, skip = 0;

    pk_printf("PARIKSHA BEGIN platform=%s tests=%u\n", setu_platform_name(), total);

    for (t = __start_pariksha_tests; t < __stop_pariksha_tests; t++) {
        const pariksha_test_t *test = *t;
        uint32_t missing = test->caps & ~caps;

        if (missing) {
            /* Never run, never counted as passed: report why. */
            pk_printf("PARIKSHA RESULT %s SKIP ", test->name);
            print_missing_caps(missing);
            pk_printf("\n");
            skip++;
            continue;
        }

        cur.failed = false;
        cur.skipped = false;
        test->fn();

        if (cur.failed) {
            pk_printf("PARIKSHA RESULT %s FAIL %s:%d ", test->name, cur.file, cur.line);
            if (cur.is_eq)
                pk_printf("CHECK_EQ(%s, %s) 0x%llx != 0x%llx\n", cur.ea, cur.eb,
                          (unsigned long long)cur.a, (unsigned long long)cur.b);
            else
                pk_printf("%s\n", cur.expr);
            fail++;
        } else if (cur.skipped) {
            pk_printf("PARIKSHA RESULT %s SKIP %s\n", test->name, cur.skip_reason);
            skip++;
        } else {
            pk_printf("PARIKSHA RESULT %s PASS -\n", test->name);
            pass++;
        }
    }

    pk_printf("PARIKSHA SUMMARY pass=%u fail=%u skip=%u\n", pass, fail, skip);
    return fail ? 1 : 0;
}
