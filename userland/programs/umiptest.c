/* umiptest.exe — SGDT, SIDT, SLDT, STR and SMSW in a program.
 *
 * Copy protectors, anti-cheat code and virtual-machine checks run these to
 * read the descriptor tables' limits, the task register and CR0.  On a
 * processor with UMIP the kernel turns it on, they fault, and the kernel
 * carries them out itself with the tables' real addresses left out
 * (kernel/um/um_umip.c).  Either way a program gets Windows' answers: GDT
 * limit 0x6F, IDT limit 0xFFF, task register 0x40, no LDT, CR0 with
 * protection and paging on.  Each form is tried: memory and register
 * operands, 16-, 32- and 64-bit registers, a SIB address, a global
 * (RIP-relative in 64-bit code), and the FS or GS segment.
 */
#include <stdio.h>
#include <string.h>
#include <windows.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

#pragma pack(push, 1)
typedef struct {
    unsigned short limit;
    ULONG_PTR base;           /* 64 bits in 64-bit code, 32 in 32-bit */
    unsigned char after[6];   /* must be left alone */
} Table;
#pragma pack(pop)

static Table g_gdt, g_idt;   /* globals: addressed RIP-relative in 64-bit code */

static int has_umip(void)
{
    unsigned a, b, c, d;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0), "c"(0));
    if (a < 7) return 0;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7), "c"(0));
    return (c >> 2) & 1;
}

static int untouched(const Table *t)
{
    for (size_t i = 0; i < sizeof(t->after); i++)
        if (t->after[i] != 0xCC) return 0;
    return 1;
}

int main(void)
{
    int umip = has_umip();
#ifdef _WIN64
    const ULONG_PTR gdt_dummy = (ULONG_PTR)0xFFFFFFFFFFFE0000ull, idt_dummy = (ULONG_PTR)0xFFFFFFFFFFFF0000ull;
#else
    const ULONG_PTR gdt_dummy = 0xFFFE0000u, idt_dummy = 0xFFFF0000u;
#endif

    /* SGDT and SIDT to globals */
    memset(&g_gdt, 0xCC, sizeof(g_gdt));
    memset(&g_idt, 0xCC, sizeof(g_idt));
    __asm__ volatile ("sgdt %0" : "=m"(g_gdt));
    __asm__ volatile ("sidt %0" : "=m"(g_idt));
    CHECK("SGDT limit", g_gdt.limit == 0x6F);
    CHECK("SIDT limit", g_idt.limit == 0xFFF);
    CHECK("SGDT stores only its own bytes", untouched(&g_gdt));
    CHECK("SIDT stores only its own bytes", untouched(&g_idt));
#ifdef _WIN64
    CHECK("SGDT base in the kernel's half", g_gdt.base >= (ULONG_PTR)0xFFFF800000000000ull);
    CHECK("SIDT base in the kernel's half", g_idt.base >= (ULONG_PTR)0xFFFF800000000000ull);
#endif
    if (umip) {
        CHECK("SGDT hides the GDT's address", g_gdt.base == gdt_dummy);
        CHECK("SIDT hides the IDT's address", g_idt.base == idt_dummy);
    }

    /* SGDT [rcx+rdx*2+4]: a SIB byte and an 8-bit displacement */
    Table t;
    memset(&t, 0xCC, sizeof(t));
    __asm__ volatile (".byte 0x0F, 0x01, 0x44, 0x51, 0x04"
                      : : "c"((char *)&t - 8), "d"((ULONG_PTR)2) : "memory");
    CHECK("SGDT through a SIB address", t.limit == 0x6F && t.base == g_gdt.base && untouched(&t));

    /* SIDT [rcx] */
    memset(&t, 0xCC, sizeof(t));
    __asm__ volatile (".byte 0x0F, 0x01, 0x09" : : "c"(&t) : "memory");
    CHECK("SIDT to [reg]", t.limit == 0xFFF && t.base == g_idt.base && untouched(&t));

    /* STR: memory (16 bits), 32-bit register (zero-extended) */
    unsigned short m16[2] = { 0xFFFF, 0xFFFF };
    __asm__ volatile (".byte 0x0F, 0x00, 0x09" : : "c"(m16) : "memory");          /* str [rcx] */
    CHECK("STR to memory", m16[0] == 0x40 && m16[1] == 0xFFFF);
    ULONG_PTR r = (ULONG_PTR)-1;
    __asm__ volatile (".byte 0x0F, 0x00, 0xC8" : "+a"(r));                       /* str eax */
    CHECK("STR to a 32-bit register", r == 0x40);

    /* SLDT: memory and register */
    m16[0] = 0xFFFF;
    __asm__ volatile (".byte 0x0F, 0x00, 0x01" : : "c"(m16) : "memory");          /* sldt [rcx] */
    CHECK("SLDT to memory", m16[0] == 0 && m16[1] == 0xFFFF);
    r = (ULONG_PTR)-1;
    __asm__ volatile (".byte 0x0F, 0x00, 0xC0" : "+a"(r));                       /* sldt eax */
    CHECK("SLDT to a register", r == 0);

    /* SMSW: memory (16 bits), 32-bit register, 16-bit register (the rest kept) */
    m16[0] = 0;
    __asm__ volatile (".byte 0x0F, 0x01, 0x21" : : "c"(m16) : "memory");          /* smsw [rcx] */
    CHECK("SMSW to memory", (m16[0] & 1) && m16[1] == 0xFFFF);
    r = (ULONG_PTR)-1;
    __asm__ volatile (".byte 0x0F, 0x01, 0xE0" : "+a"(r));                       /* smsw eax */
    CHECK("SMSW to a 32-bit register: protection and paging on",
          (r & 0x80000001u) == 0x80000001u && (unsigned short)r == m16[0]);
#ifdef _WIN64
    CHECK("SMSW to a 32-bit register zero-extends", (r >> 32) == 0);
#endif
    r = 0xABCD0000u;
    __asm__ volatile (".byte 0x66, 0x0F, 0x01, 0xE0" : "+a"(r));                 /* smsw ax */
    CHECK("SMSW to a 16-bit register", (r & 0xFFFF0000u) == 0xABCD0000u && (unsigned short)r == m16[0]);

#ifdef _WIN64
    /* REX.W and REX.B forms */
    r = 0;
    __asm__ volatile (".byte 0x48, 0x0F, 0x01, 0xE0" : "+a"(r));                 /* smsw rax */
    CHECK("SMSW to a 64-bit register", (r & 0x80000001u) == 0x80000001u);
    unsigned long long r8v;
    __asm__ volatile ("mov $-1, %%r8\n\t.byte 0x41, 0x0F, 0x00, 0xC8\n\tmov %%r8, %0"
                      : "=r"(r8v) : : "r8");                                      /* str r8d */
    CHECK("STR to r8d", r8v == 0x40);

    /* SMSW gs:[rcx]: the TEB's ArbitraryUserPointer (gs:0x28) */
    char *teb;
    __asm__ ("mov %%gs:0x30, %0" : "=r"(teb));                                   /* the TEB's Self */
    PVOID *aup = (PVOID *)(teb + 0x28);
    PVOID saved = *aup;
    *aup = (PVOID)(ULONG_PTR)0xFFFF0000u;
    __asm__ volatile (".byte 0x65, 0x0F, 0x01, 0x21" : : "c"((ULONG_PTR)0x28) : "memory");
    ULONG_PTR seen = (ULONG_PTR)*aup;
    *aup = saved;
    CHECK("SMSW through GS", (seen & 0xFFFF0000u) == 0xFFFF0000u && (unsigned short)seen == m16[0]);
#else
    /* SMSW fs:[ecx]: the TEB's ArbitraryUserPointer (fs:0x14) */
    char *teb;
    __asm__ ("mov %%fs:0x18, %0" : "=r"(teb));                                   /* the TEB's Self */
    PVOID *aup = (PVOID *)(teb + 0x14);
    PVOID saved = *aup;
    *aup = (PVOID)(ULONG_PTR)0xFFFF0000u;
    __asm__ volatile (".byte 0x64, 0x0F, 0x01, 0x21" : : "c"((ULONG_PTR)0x14) : "memory");
    ULONG_PTR seen = (ULONG_PTR)*aup;
    *aup = saved;
    CHECK("SMSW through FS", (seen & 0xFFFF0000u) == 0xFFFF0000u && (unsigned short)seen == m16[0]);
#endif

    printf("umiptest: UMIP %s\n", umip ? "on" : "not supported by this processor");
    printf("umiptest: %d passed, %d failed\n", pass, fail);
    return fail != 0;
}
