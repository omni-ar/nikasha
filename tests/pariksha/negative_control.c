/*
 * Negative control: a test that fails on purpose.
 *
 * Compiled only into the image built by `make test-negative`
 * (NEGATIVE_CONTROL=1). That run must come out red, with this test as the
 * only failure; the runner's --expect-fail checks exactly that. If it ever
 * comes out green, the chain from CHECK to exit code to CI is broken and
 * every green result above it means nothing.
 */
#include "pariksha.h"

#ifdef PARIKSHA_NEGATIVE_CONTROL
TEST(negative_control, 0)
{
    CHECK_EQ(1 + 1, 3);
}
#endif
