/* Kernel allocation for the desktop renderer. */
#include "memory.h"
#include "../mm/vmm.h"

void *GdiAlloc(size_t size)     { return kmalloc(size); }
void *GdiAllocZero(size_t size) { return kzalloc(size); }
void  GdiFree(void *memory)    { kfree(memory); }
