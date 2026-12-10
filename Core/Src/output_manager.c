#include "output_manager.h"

uint32_t phoenix_gpio_bsrr(PhoenixOutput output)
{
    unsigned code = (unsigned)output;
    if (code > 7U) { code = 0U; }
    const uint32_t set = ((code & 1U) << 2U) | (code & 2U) | ((code & 4U) >> 2U);
    return set | ((UINT32_C(7) & ~set) << 16U);
}

PhoenixOutput phoenix_development_output(bool preparing, bool fault_or_suspicion)
{
    return preparing && !fault_or_suspicion ? PHOENIX_WARMUP : PHOENIX_INACTIVE;
}

PhoenixOutput phoenix_gpio_decode(uint32_t pins)
{
    /* PB0 is the MSB, PB2 the LSB. Ignore unrelated GPIOB pins. */
    return (PhoenixOutput)(((pins & 1U) << 2U) | (pins & 2U) | ((pins & 4U) >> 2U));
}
