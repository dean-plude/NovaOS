#pragma once

#include "../include/types.h"
#include "dxgk.h"

/* The producer retains all residency references until release. If the
 * hardware cannot be quiesced, release must quarantine its backing. */
typedef struct DxgkPhysicalDma {
    DXGKARG_PATCH patch;
    void (*release)(void *owner, NT_STATUS status, bool safe);
    void *owner;
} DxgkPhysicalDma;
