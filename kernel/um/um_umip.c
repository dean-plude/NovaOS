/*
 * um_umip.c — SGDT, SIDT, SLDT, STR and SMSW in a program, with UMIP on
 *
 * Those five instructions read where the processor's descriptor tables are,
 * the task and LDT registers and the low bits of CR0, and run at any
 * privilege level unless CR4.UMIP (user-mode instruction prevention) is set.
 * SGDT and SIDT hand any program the kernel addresses of the GDT and IDT,
 * which is what UMIP is there to stop.  But programs do run them: copy
 * protectors, anti-cheat code and virtual-machine checks read the tables'
 * limits and the task register, and a fault Windows never raised would end
 * them.  So, as Linux does for Wine, the kernel carries them out itself when
 * UMIP turns them into a #GP: the real limits and selectors (Windows'
 * layout, gdt.h), the real CR0, and fixed addresses in the kernel's half of
 * the address space in place of the tables' real ones.
 *
 * NovaOS's own code.
 */

#include "um_internal.h"
#include "../ke/probe.h"
#include "../arch/x86_64/cpu.h"
#include "../arch/x86_64/gdt.h"
#include "../arch/x86_64/idt.h"
#include <stddef.h>

/* What SGDT and SIDT report as the tables' bases (Linux's choice too) */
#define DUMMY_GDT_BASE    UINT64_C(0xFFFFFFFFFFFE0000)
#define DUMMY_IDT_BASE    UINT64_C(0xFFFFFFFFFFFF0000)

typedef struct __attribute__((packed)) {
    UINT16 limit;
    UINT64 base;
} TableRegister;

/* InterruptFrame is packed, so its registers are reached as the array of
 * quadwords it is: register number (as ModRM and SIB encode it) -> slot */
static const UINT8 gpr_slot[16] = {
    offsetof(InterruptFrame, rax) / 8, offsetof(InterruptFrame, rcx) / 8,
    offsetof(InterruptFrame, rdx) / 8, offsetof(InterruptFrame, rbx) / 8,
    offsetof(InterruptFrame, rsp) / 8, offsetof(InterruptFrame, rbp) / 8,
    offsetof(InterruptFrame, rsi) / 8, offsetof(InterruptFrame, rdi) / 8,
    offsetof(InterruptFrame, r8) / 8,  offsetof(InterruptFrame, r9) / 8,
    offsetof(InterruptFrame, r10) / 8, offsetof(InterruptFrame, r11) / 8,
    offsetof(InterruptFrame, r12) / 8, offsetof(InterruptFrame, r13) / 8,
    offsetof(InterruptFrame, r14) / 8, offsetof(InterruptFrame, r15) / 8,
};

static UINT64 *gpr(void *frame, unsigned r)
{
    return (UINT64 *)frame + gpr_slot[r & 15];
}

int UmUmipFault(void *frame)
{
    InterruptFrame *f = frame;
    if (!(read_cr4() & CR4_UMIP) || f->error_code != 0) return 0;
    bool longmode = (f->cs & ~UINT64_C(3)) == GDT_USER_CODE;   /* else 32-bit code (0x23) */

    UINT8 b[15];
    UINT32 n = 0;
    while (n < sizeof(b) && NT_SUCCESS(CopyFromUser(&b[n], (const void *)(uintptr_t)(f->rip + n), 1))) n++;

    UINT32 i = 0;
    bool size16 = false, addr67 = false;
    UINT8 seg = 0, rex = 0;
    for (; i < n; i++) {
        UINT8 p = b[i];
        if (p == 0x66) size16 = true;
        else if (p == 0x67) addr67 = true;
        else if (p == 0x64 || p == 0x65) seg = p;
        else if (p == 0xF0 || p == 0xF2 || p == 0xF3 || p == 0x2E || p == 0x36 || p == 0x3E || p == 0x26) continue;
        else break;
    }
    if (longmode && i < n && (b[i] & 0xF0) == 0x40) rex = b[i++];
    if (i + 3 > n || b[i] != 0x0F) return 0;
    UINT8 op = b[i + 1], modrm = b[i + 2];
    i += 3;
    UINT8 mod = modrm >> 6, reg = (modrm >> 3) & 7, rm = modrm & 7;

    enum { SGDT, SIDT, SMSW, SLDT, STR } what;
    if (op == 0x01 && reg == 0 && mod != 3)      what = SGDT;
    else if (op == 0x01 && reg == 1 && mod != 3) what = SIDT;
    else if (op == 0x01 && reg == 4)             what = SMSW;
    else if (op == 0x00 && reg == 0)             what = SLDT;
    else if (op == 0x00 && reg == 1)             what = STR;
    else return 0;

    /* The memory operand's address */
    UINT64 ea = 0;
    if (mod != 3) {
        if (!longmode && addr67) return 0;                     /* 16-bit addressing: not emulated */
        bool asize32 = !longmode || addr67;
        bool riprel = false;
        INT64 disp = 0;
        if (rm == 4) {                                         /* a SIB byte */
            if (i >= n) return 0;
            UINT8 sib = b[i++];
            unsigned scale = sib >> 6, index = ((sib >> 3) & 7) | ((rex & 2u) << 2u), base = (sib & 7) | ((rex & 1u) << 3u);
            if (index != 4) ea += *gpr(frame, index) << scale;
            if ((sib & 7) == 5 && mod == 0) {
                if (i + 4 > n) return 0;
                disp = (INT32)(b[i] | b[i + 1] << 8 | b[i + 2] << 16 | (UINT32)b[i + 3] << 24);
                i += 4;
            } else {
                ea += *gpr(frame, base);
            }
        } else if (rm == 5 && mod == 0) {                      /* disp32: RIP-relative in 64-bit code */
            if (i + 4 > n) return 0;
            disp = (INT32)(b[i] | b[i + 1] << 8 | b[i + 2] << 16 | (UINT32)b[i + 3] << 24);
            i += 4;
            riprel = longmode;
        } else {
            ea += *gpr(frame, rm | ((rex & 1u) << 3u));
        }
        if (mod == 1) {
            if (i >= n) return 0;
            disp = (INT8)b[i++];
        } else if (mod == 2) {
            if (i + 4 > n) return 0;
            disp = (INT32)(b[i] | b[i + 1] << 8 | b[i + 2] << 16 | (UINT32)b[i + 3] << 24);
            i += 4;
        }
        if (riprel) ea = f->rip + i;
        ea += (UINT64)disp;
        if (asize32) ea &= 0xFFFFFFFFu;
        if (seg == 0x64) ea += rdmsr(MSR_IA32_FSBASE);
        if (seg == 0x65) ea += rdmsr(MSR_IA32_KERNEL_GSBASE);  /* the program's GS while in the kernel */
        if (!longmode) ea &= 0xFFFFFFFFu;
    }

    if (what == SGDT || what == SIDT) {
        TableRegister real;
        if (what == SGDT) __asm__ volatile ("sgdt %0" : "=m"(real));
        else              __asm__ volatile ("sidt %0" : "=m"(real));
        UINT64 base = what == SGDT ? DUMMY_GDT_BASE : DUMMY_IDT_BASE;
        UINT8 out[10];
        out[0] = (UINT8)real.limit;
        out[1] = (UINT8)(real.limit >> 8);
        for (int k = 0; k < 8; k++) out[2 + k] = (UINT8)(base >> (8 * k));
        /* 64-bit code stores a 64-bit base, 32-bit code a 32-bit one */
        if (!NT_SUCCESS(CopyToUser((void *)(uintptr_t)ea, out, longmode ? 10 : 6))) return 0;
    } else {
        UINT64 value = what == SMSW ? read_cr0() : what == STR ? GDT_TSS : 0;
        if (mod != 3) {                                        /* to memory: always 16 bits */
            UINT16 v16 = (UINT16)value;
            if (!NT_SUCCESS(CopyToUser((void *)(uintptr_t)ea, &v16, sizeof(v16)))) return 0;
        } else {
            UINT64 *r = gpr(frame, rm | ((rex & 1u) << 3u));
            if (rex & 8)     *r = value;                       /* REX.W: 64 bits */
            else if (size16) *r = (*r & ~UINT64_C(0xFFFF)) | (value & 0xFFFF);
            else             *r = value & 0xFFFFFFFFu;         /* 32 bits, zero-extended */
        }
    }
    f->rip += i;
    if (!longmode) f->rip &= 0xFFFFFFFFu;
    return 1;
}
