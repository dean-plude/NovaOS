/*
 * probe.h — validation and copying of user-mode pointers
 *
 * Every pointer a system call receives from ring 3 is untrusted: it may
 * point into the kernel half of the address space, be unmapped, or be
 * read-only.  Syscall handlers must never dereference such a pointer
 * directly — they copy the data into a kernel buffer with CopyFromUser()
 * and copy results back with CopyToUser().
 *
 * A range is acceptable only when:
 *   - it lies entirely within [USER_PROBE_MIN, USER_PROBE_LIMIT),
 *   - addr + len does not overflow,
 *   - addr is a multiple of the requested alignment, and
 *   - every page it touches is mapped Present + User (+ Writable for
 *     writes) in the *current* address space.
 *
 * The page-table check and the copy happen together with interrupts
 * disabled.  The int 0x2E gate is a trap gate, so syscalls are otherwise
 * preemptible; doing both in one uninterrupted step (single CPU) means
 * another thread of the same process cannot unmap the range in between.
 *
 * A zero-length range always succeeds and touches nothing.
 */

#pragma once

#include "../include/types.h"

/* Lowest and one-past-highest user addresses.  The first 64 KiB are never
 * mapped, so NULL and small NULL-relative pointers are always rejected.
 * The limit is the canonical user/kernel split. */
#define USER_PROBE_MIN    UINT64_C(0x0000000000010000)
#define USER_PROBE_LIMIT  UINT64_C(0x0000800000000000)

/* Largest piece in which file reads and writes go through the kernel heap */
#define USER_MAX_BOUNCE   (64u * 1024u)

/* True if [addr, addr+len) lies inside the user half (no mapping check). */
bool     MmIsUserRange(UINT64 addr, UINT64 len);

/* Validate a user range for reading / writing (see rules above). */
NTSTATUS ProbeForRead(const void *addr, size_t len, UINT32 align);
NTSTATUS ProbeForWrite(void *addr, size_t len, UINT32 align);

/* Probe and copy in one uninterrupted step.  Return STATUS_SUCCESS or
 * STATUS_ACCESS_VIOLATION / STATUS_DATATYPE_MISALIGNMENT. */
NTSTATUS CopyFromUser(void *kdst, const void *usrc, size_t len);
NTSTATUS CopyToUser(void *udst, const void *ksrc, size_t len);

/* Copy a NUL-terminated user string into kdst[cap], always terminated.
 * Stops at the first NUL or after cap-1 bytes. */
NTSTATUS CopyStringFromUser(char *kdst, size_t cap, const char *usrc);

/* How many kernel accesses to a program's memory SMAP has caught outside
 * the copy routines since boot (each place is reported once, in probe.c) */
UINT32   SmapFaultCount(void);

/* Boot-time self-test of the rules above (probe_test.c) */
void     KiProbeSelfTest(void);
