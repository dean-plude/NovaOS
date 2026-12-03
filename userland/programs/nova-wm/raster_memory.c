#include <stdlib.h>
#include "../../../kernel/gdi/memory.h"

void *GdiAlloc(size_t size)     { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void  GdiFree(void *memory)    { free(memory); }
