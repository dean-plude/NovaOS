/*
 * syscall.c — the way from a program's system call to its service, and
 * the SYSCALL MSRs
 *
 * The assembly entry (KiSystemCall64, arch/x86_64/syscall_entry.asm; int
 * 0x2E comes through idt.c) saves the program's registers and calls
 * KiSystemCallEntry.  The services are kernel/um's (um_install).  Each
 * gets the first four arguments; the rest are on the program's stack, at
 * the saved user RSP (um_stack_arg).
 */

#include "syscall.h"
#include "prof.h"
#include "scheduler.h"
#include "printf.h"
#include "../include/types.h"
#include "../arch/x86_64/cpu.h"
#include "../arch/x86_64/gdt.h"
#include "smp.h"
#include "../um/um.h"

#define MSR_EFER        0xC0000080
#define MSR_STAR        0xC0000081
#define MSR_LSTAR       0xC0000082
#define MSR_CSTAR       0xC0000083   /* compat mode */
#define MSR_SFMASK      0xC0000084

/* The service a system call names.  Windows reads only EAX: its low 12
 * bits are the service number and bit 12 picks the table (0: the kernel's,
 * 1: win32k's); every other bit is ignored, and programs that make
 * system calls themselves may leave them set.  NovaOS has no win32k numbers: a call into that
 * table gets SYSCALL_MAX, STATUS_INVALID_SYSTEM_SERVICE. */
static inline UINT64 service_of(UINT64 eax)
{
    return eax & 0x1000 ? SYSCALL_MAX : eax & 0xFFF;
}

/* -----------------------------------------------------------------------
 * KiSystemCallDispatch — C entry point from ASM stub
 * ----------------------------------------------------------------------- */
UINT64 KiSystemCallDispatch(UINT64 num, UINT64 arg1, UINT64 arg2,
                             UINT64 arg3, UINT64 arg4, UINT64 user_rsp)
{
    num = service_of(num);
    if (num >= SYSCALL_MAX)
        return (UINT64)(UINT32)STATUS_INVALID_SYSTEM_SERVICE;

    Thread *t = sched_current();
    t->user_rsp = user_rsp;                  /* arguments 5+ live on the user stack */

    if (!t->um || !UmSyscallAllowed(num))
        return (UINT64)(UINT32)STATUS_INVALID_SYSTEM_SERVICE;

    /* A program's service runs with interrupts on: it may be long (file
     * I/O) or wait (console input).  We're on this thread's kernel stack. */
    sti();
    UINT64 r = UmSyscall(num, arg1, arg2, arg3, arg4);
    cli();
    UmReturnToUser();                        /* killed meanwhile? never returns */
    return r;
}

/* SYSCALL instruction path (syscall_entry.asm): the big kernel lock is
 * taken here, on the way in from user mode, and dropped on the way back —
 * unless the service runs under its own locks (UmSyscallLockFree). */
/* SYSCALL executed by 32-bit code (KiSystemCall32): an illegal instruction
 * for a 32-bit program, which ends it */
void KiCompatSyscall(UINT64 rip)
{
    bkl_acquire();
    if (sched_current()->um) UmFault(0xC000001Du, (UINT32)rip - 2, 0);
    kprintf("[SYSCALL] compat-mode SYSCALL outside a program at 0x%llx\n", (unsigned long long)rip);
    for (;;) __asm__ volatile ("cli; hlt");
}

UINT64 KiSystemCallEntry(UINT64 num, UINT64 arg1, UINT64 arg2,
                         UINT64 arg3, UINT64 arg4, UINT64 user_rsp)
{
    /* Programs' services with locks of their own skip the big lock */
    num = service_of(num);
    ProfSyscall(num);
    bool big = !(sched_current()->um && num < SYSCALL_MAX && UmSyscallLockFree(num));
    if (big) bkl_acquire();
    UINT64 r = KiSystemCallDispatch(num, arg1, arg2, arg3, arg4, user_rsp);
    if (big) bkl_release();
    if (bkl_held()) {                                   /* never into user mode with it */
        kprintf("[SMP] Bug: system call %03llx returns holding the kernel lock\n",
                (unsigned long long)num);
        bkl_leave_kernel();
    }
    sched_resched_pending();
    return r;
}

/* -----------------------------------------------------------------------
 * SyscallInitialize — set up MSRs for SYSCALL/SYSRET
 * ----------------------------------------------------------------------- */
void SyscallInitialize(void)
{
    SyscallInitCpu();
    kprintf("[SYSCALL] Initialized: LSTAR=%p\n", (void *)KiSystemCall64);
}

/* The SYSCALL MSRs of the calling CPU */
void SyscallInitCpu(void)
{

    /* STAR MSR:
     *   Bits 47:32 — SYSCALL: CS = STAR[47:32],      SS = STAR[47:32] + 8
     *   Bits 63:48 — SYSRETQ: CS = STAR[63:48] + 16, SS = STAR[63:48] + 8
     *
     * Kernel: CS = 0x10, SS = 0x18.
     * User:   base = GDT_USER_CODE32 | 3 = 0x23 → SS = 0x2B, CS = 0x33,
     *         Windows' own STAR value.
     * The base carries RPL 3 itself: Intel CPUs force RPL 3 on both
     * selectors, but AMD ones load SS as STAR[63:48] + 8 unchanged, and
     * with 0x10 there programs ran with SS = 0x18 (RPL 0).  That works in
     * 64-bit mode until an interrupt's IRETQ back to the program checks
     * the SS it saved and raises #GP, after its SWAPGS (seen under KVM on
     * AMD hosts; QEMU's emulation forces RPL 3 like Intel).
     * See the selector layout in gdt.h.
     */
    UINT64 star = ((UINT64)SEL_USER_CODE32 << 48) |
                  ((UINT64)GDT_KERNEL_CODE << 32);
    wrmsr(MSR_STAR, star);

    /* LSTAR = kernel entry for 64-bit SYSCALL */
    wrmsr(MSR_LSTAR, (UINT64)(uintptr_t)KiSystemCall64);

    /* CSTAR = kernel entry for compat-mode SYSCALL: 32-bit programs use
     * int 0x2E, so it ends the program (never a jump to address 0) */
    wrmsr(MSR_CSTAR, (UINT64)(uintptr_t)KiSystemCall32);

    /* SFMASK = clear IF (bit 9), DF (bit 10) and AC (bit 18) on syscall
     * entry: with SMAP on, a program that sets AC must not leave the kernel
     * free to touch its memory outside the user-copy routines */
    wrmsr(MSR_SFMASK, 0x40300);

    /* Enable SCE in EFER */
    UINT64 efer = rdmsr(MSR_EFER);
    wrmsr(MSR_EFER, efer | EFER_SCE);
}
