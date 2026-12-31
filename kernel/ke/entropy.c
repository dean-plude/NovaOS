/*
 * entropy.c — the kernel's entropy pool (entropy.h)
 *
 * A running SHA-256 over every unpredictable input we have: RDRAND (when
 * the CPU has it), TSC readings at boot and at each received frame (the
 * net thread stirs one per packet), the RTC and the MAC address.  Each
 * output block is a digest of the pool plus a counter, fed back so outputs
 * never repeat.
 */

#include "entropy.h"
#include "printf.h"
#include "spinlock.h"
#include "../lib/string.h"
#include "../hal/rtc.h"
#include "../arch/x86_64/cpu.h"
#include "mbedtls/sha256.h"

static mbedtls_sha256_context g_pool;
static UINT64                 g_pool_ctr;
static bool                   g_pool_ready;
/* The pool's own lock (a leaf, held for one digest): programs asking for
 * random bytes (NtNovaGetRandom, as every Firefox process does as it
 * starts) need not queue for the network lock */
static KSpinLock              g_pool_lock = KSPINLOCK_INIT;

static bool rdrand64(UINT64 *out)
{
    for (int i = 0; i < 10; i++) {
        UINT64 v;
        UINT8 ok;
        /* rdrand %rax (encoded by hand: not in the kernel's -march) */
        __asm__ volatile (".byte 0x48, 0x0f, 0xc7, 0xf0\n\tsetc %1"
                          : "=a"(v), "=qm"(ok) : : "cc");
        if (ok) { *out = v; return true; }
    }
    return false;
}

static void pool_init(void)
{
    if (g_pool_ready) return;
    mbedtls_sha256_init(&g_pool);
    mbedtls_sha256_starts(&g_pool, 0);
    g_pool_ready = true;
}

void EntropyStir(const void *data, UINT32 len)
{
    IrqState s = spin_lock_irqsave(&g_pool_lock);
    pool_init();
    mbedtls_sha256_update(&g_pool, data, len);
    spin_unlock_irqrestore(&g_pool_lock, s);
}

void EntropyGet(UINT8 *out, size_t len)
{
    while (len) {
        UINT8 block[32];
        IrqState s = spin_lock_irqsave(&g_pool_lock);
        pool_init();
        mbedtls_sha256_context c;
        mbedtls_sha256_init(&c);
        mbedtls_sha256_clone(&c, &g_pool);
        UINT64 x[2] = { ++g_pool_ctr, rdtsc() };
        mbedtls_sha256_update(&c, (const UINT8 *)x, sizeof(x));
        mbedtls_sha256_finish(&c, block);
        mbedtls_sha256_free(&c);
        mbedtls_sha256_update(&g_pool, block, sizeof(block));   /* ratchet */
        spin_unlock_irqrestore(&g_pool_lock, s);
        size_t n = len < sizeof(block) ? len : sizeof(block);
        memcpy(out, block, n);
        out += n; len -= n;
        memset(block, 0, sizeof(block));
    }
}

void EntropyInit(void)
{
    RtcTime rt;
    rtc_read(&rt);
    EntropyStir(&rt, sizeof(rt));
    int got = 0;
    if ((cpuid(1, 0).ecx >> 30) & 1) {
        for (int i = 0; i < 8; i++) {
            UINT64 v;
            if (rdrand64(&v)) { EntropyStir(&v, sizeof(v)); got++; }
        }
    }
    for (int i = 0; i < 64; i++) {                 /* TSC jitter: weak, but cheap */
        for (volatile int j = 0; j < (i & 7) * 50; j++) { }
        UINT64 t = rdtsc();
        EntropyStir(&t, sizeof(t));
    }
    kprintf("[RNG] Random numbers from %sTSC jitter%s\n", got ? "RDRAND, " : "", got ? "" : " and packet timing (no RDRAND)");
}
