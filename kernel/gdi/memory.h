/* Storage used by the desktop renderer and its image decoders. */
#pragma once

#include <stddef.h>

void *GdiAlloc(size_t size);
void *GdiAllocZero(size_t size);
void  GdiFree(void *memory);
