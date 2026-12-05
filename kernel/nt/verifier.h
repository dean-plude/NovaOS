#pragma once

#include "../include/types.h"

/* Check driver pool requests when the opt-in verifier is enabled. */
void NtVerifierCheckPagedPool(int pool_type, void *caller);
