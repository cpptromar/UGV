#ifndef OUTPUT_MANAGER_H
#define OUTPUT_MANAGER_H

#include "phoenix_types.h"

/* Pure calculation for testing the pin mapping without touching GPIO. */
uint32_t phoenix_gpio_bsrr(PhoenixOutput output);

/* Decode the physical GPIOB input register for diagnostics. */
PhoenixOutput phoenix_gpio_decode(uint32_t pins);

/* Preparation-only status helper. */
PhoenixOutput phoenix_development_output(bool preparing, bool fault_or_suspicion);

#endif
