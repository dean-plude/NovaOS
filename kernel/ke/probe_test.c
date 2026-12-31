/*
 * probe_test.c — boot-time self-test for user-pointer validation
 *
 * No user process runs at boot yet, so this test builds a small user
 * mapping in the current address space, drives the probe and copy helpers
 * with good and bad pointers, then removes the mapping again.
 *
 * Layout at PROBE_TEST_VA (a PML4 slot that must be empty):
 *   page 0 — user, read/write
 *   page 1 — user, read-only
 *   page 2 — not mapped
 *
 * The test plays the program's part too, setting up what is read and
 * looking at what was written.  It does that through the kernel's own
 * view of the same pages (kview), since a kernel access to the program's
 * addresses is what SMAP catches: the test checks that nothing it drives
 * makes such an access.
 */

#include "probe.h"
#include "printf.h"
#include "../lib/string.h"
#include "../mm/pmm.h"
#include "../arch/x86_64/cpu.h"
#include "../arch/x86_64/paging.h"

#define PROBE_TEST_VA  UINT64_C(0x00006FFF00000000)   /* PML4 index 223 */

static int g_pass, g_fail;

#define CHECK(cond, what) do {                                   \
    if (cond) g_pass++;                                          \
    else { g_fail++; kprintf("[PROBE] FAIL: %s\n", (what)); }    \
} while (0)

static pte_t *tbl(pte_t e) { return (pte_t *)(PHYSMAP_BASE + (e & PTE_ADDR_MASK)); }

/* A kernel object the tests try (and must fail) to reach from "user" */
static volatile UINT64 g_kernel_secret = UINT64_C(0x5EC12E7C0FFEE123);

/* -----------------------------------------------------------------------
 * Mapping setup / teardown
 * ----------------------------------------------------------------------- */
static uintptr_t g_data[2];

/* The kernel's view of the test page byte at user address @va */
static void *kview(UINT64 va)
{
    UINT64 off = va - PROBE_TEST_VA;
    return (void *)(uintptr_t)(PHYSMAP_BASE + g_data[off / PAGE_SIZE] + (off % PAGE_SIZE));
}

static bool map_test_pages(void)
{
    uintptr_t cr3 = read_cr3() & PTE_ADDR_MASK;
    pte_t *pml4 = (pte_t *)(PHYSMAP_BASE + cr3);
    if (pml4[PML4_IDX(PROBE_TEST_VA)] & PTE_PRESENT) {
        kprintf("[PROBE] self-test skipped: test PML4 slot in use\n");
        return false;
    }

    MapFlags fl[2] = { MAP_USER | MAP_WRITABLE, MAP_USER };
    for (int i = 0; i < 2; i++) {
        g_data[i] = pmm_alloc_page();
        if (!g_data[i]) return false;
        memset((void *)(PHYSMAP_BASE + g_data[i]), 0, PAGE_SIZE);
        if (!NT_SUCCESS(paging_map_in_pt(cr3, PROBE_TEST_VA + i * PAGE_SIZE,
                                         g_data[i], fl[i])))
            return false;
    }

    /* paging_map_in_pt creates intermediate tables without the U bit;
     * a real ring-3 mapping needs it at every level. */
    pte_t *e = &pml4[PML4_IDX(PROBE_TEST_VA)];
    *e |= PTE_USER;
    e = &tbl(*e)[PDPT_IDX(PROBE_TEST_VA)];
    *e |= PTE_USER;
    e = &tbl(*e)[PD_IDX(PROBE_TEST_VA)];
    *e |= PTE_USER;

    write_cr3(read_cr3());   /* flush */
    return true;
}

static void unmap_test_pages(void)
{
    uintptr_t cr3 = read_cr3() & PTE_ADDR_MASK;
    pte_t *pml4 = (pte_t *)(PHYSMAP_BASE + cr3);
    pte_t  l4 = pml4[PML4_IDX(PROBE_TEST_VA)];
    if (l4 & PTE_PRESENT) {
        pte_t l3 = tbl(l4)[PDPT_IDX(PROBE_TEST_VA)];
        pte_t l2 = tbl(l3)[PD_IDX(PROBE_TEST_VA)];
        pml4[PML4_IDX(PROBE_TEST_VA)] = 0;
        write_cr3(read_cr3());
        pmm_free_page(l2 & PTE_ADDR_MASK);   /* PT   */
        pmm_free_page(l3 & PTE_ADDR_MASK);   /* PD   */
        pmm_free_page(l4 & PTE_ADDR_MASK);   /* PDPT */
    }
    for (int i = 0; i < 2; i++)
        if (g_data[i]) { pmm_free_page(g_data[i]); g_data[i] = 0; }
}

/* -----------------------------------------------------------------------
 * Tests
 * ----------------------------------------------------------------------- */
static void test_probe_rules(void)
{
    void *rw = (void *)(uintptr_t)PROBE_TEST_VA;
    void *ro = (void *)(uintptr_t)(PROBE_TEST_VA + PAGE_SIZE);
    UINT64 kaddr = (UINT64)(uintptr_t)&g_kernel_secret;

    CHECK(ProbeForRead(NULL, 4, 1) == STATUS_ACCESS_VIOLATION, "NULL rejected");
    CHECK(ProbeForRead((void *)(uintptr_t)kaddr, 8, 1) == STATUS_ACCESS_VIOLATION,
          "kernel address rejected");
    CHECK(ProbeForRead(rw, 0, 1) == STATUS_SUCCESS, "zero length accepted");
    CHECK(ProbeForRead((char *)rw + 1, 4, 4) == STATUS_DATATYPE_MISALIGNMENT,
          "misalignment rejected");
    CHECK(ProbeForRead((void *)(uintptr_t)(USER_PROBE_LIMIT - PAGE_SIZE),
                       2 * PAGE_SIZE, 1) == STATUS_ACCESS_VIOLATION,
          "range crossing the user/kernel split rejected");
    CHECK(ProbeForRead(rw, (size_t)~UINT64_C(0), 1) == STATUS_ACCESS_VIOLATION,
          "addr + len overflow rejected");
    CHECK(ProbeForRead(rw, 2 * PAGE_SIZE, 8) == STATUS_SUCCESS,
          "mapped user pages readable");
    CHECK(ProbeForWrite(rw, PAGE_SIZE, 8) == STATUS_SUCCESS,
          "writable user page writable");
    CHECK(ProbeForWrite(ro, 8, 8) == STATUS_ACCESS_VIOLATION,
          "read-only user page not writable");
    CHECK(ProbeForRead((char *)ro + PAGE_SIZE - 4, 8, 1) == STATUS_ACCESS_VIOLATION,
          "range running into an unmapped page rejected");
    CHECK(ProbeForRead((void *)(uintptr_t)(PROBE_TEST_VA + 2 * PAGE_SIZE), 1, 1)
          == STATUS_ACCESS_VIOLATION, "unmapped user page rejected");

    char s[8];
    memcpy(kview(PROBE_TEST_VA), "hello", 6);
    CHECK(CopyStringFromUser(s, sizeof(s), rw) == STATUS_SUCCESS && !strcmp(s, "hello"),
          "user string captured");
    CHECK(CopyStringFromUser(s, sizeof(s), (const char *)(uintptr_t)kaddr)
          == STATUS_ACCESS_VIOLATION && s[0] == '\0',
          "kernel string rejected");
}

static void test_copies(void)
{
    void *rw = (void *)(uintptr_t)PROBE_TEST_VA;
    void *ro = (void *)(uintptr_t)(PROBE_TEST_VA + PAGE_SIZE);
    void *secret = (void *)(uintptr_t)&g_kernel_secret;
    UINT64 *u = kview(PROBE_TEST_VA);           /* the program's first page, as the test sees it */
    UINT64 before = g_kernel_secret, v = 0;

    CHECK(CopyToUser(secret, &v, sizeof(v)) == STATUS_ACCESS_VIOLATION && g_kernel_secret == before,
          "copy to kernel memory refused");
    CHECK(CopyFromUser(&v, secret, sizeof(v)) == STATUS_ACCESS_VIOLATION && !v,
          "copy from kernel memory refused");
    CHECK(CopyToUser(ro, &before, sizeof(before)) == STATUS_ACCESS_VIOLATION, "copy to a read-only page refused");
    CHECK(CopyToUser(rw, &before, sizeof(before)) == STATUS_SUCCESS && u[0] == before, "copy to a program works");
    CHECK(CopyFromUser(&v, rw, sizeof(v)) == STATUS_SUCCESS && v == before, "copy from a program works");
}

void KiProbeSelfTest(void)
{
    g_pass = g_fail = 0;
    IrqState irq = irq_save();

    if (map_test_pages()) {
        UINT32 smap = SmapFaultCount();
        test_probe_rules();
        test_copies();
        CHECK(SmapFaultCount() == smap,
              "no direct kernel access to the program's pages (SMAP)");
    }
    unmap_test_pages();

    irq_restore(irq);
    kprintf("[PROBE] User-pointer self-test: %d passed, %d failed\n",
            g_pass, g_fail);
}
