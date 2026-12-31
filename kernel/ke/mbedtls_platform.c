/*
 * mbedtls_platform.c — Mbed TLS's memory, from the kernel's heap
 */

#include "../include/types.h"
#include "../mm/vmm.h"

void *nova_calloc(size_t n, size_t size)
{
    if (size && n > (size_t)-1 / size) return NULL;
    size_t total = n * size;
    return kzalloc(total ? total : 1);
}

void nova_free(void *p)
{
    if (p) kfree(p);
}
