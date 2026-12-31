/*
 * entropy.h — unpredictable bytes: for programs (NtNovaGetRandom), the
 * accounts' salts, driver code and Mbed TLS's random numbers
 */
#pragma once

#include "../include/types.h"

/* Mix an unpredictable sample (e.g. a timestamp) into the pool */
void EntropyStir(const void *data, UINT32 len);
/* Fill @out with pool output */
void EntropyGet(UINT8 *out, size_t len);
/* Once, at boot: the hardware's random numbers, the clock and TSC jitter */
void EntropyInit(void);
