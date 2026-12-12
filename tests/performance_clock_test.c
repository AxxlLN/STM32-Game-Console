#include "record.h"
#include "validate.h"
#include <assert.h>

int main(void)
{
    assert(performance_integer(0) == PERF_INTEGER_EXPECTED);
    assert(performance_integer(1) != PERF_INTEGER_EXPECTED);
    assert(performance_fpu_bits(1.0f, 0.5) == 0x44004000U);
    assert(performance_fpu_bits(1.0f, 0.25) == 0);
    uint32_t address = 0x24051000U;
    assert(performance_pattern(address, 0) != performance_pattern(address + 4, 0));
    assert(performance_pattern(address, UINT32_MAX) == ~performance_pattern(address, 0));
    assert(performance_dma_counts(7, 80, 152, 675, 675, 0, 0));
    assert(!performance_dma_counts(6, 80, 152, 675, 675, 0, 0));
    assert(!performance_dma_counts(7, 80, 152, 675, 674, 0, 0));
    assert(!performance_dma_counts(7, 80, 152, 675, 675, 1, 0));
    return 0;
}
