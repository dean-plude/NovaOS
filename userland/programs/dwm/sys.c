/* sys.c — dwm.exe's Win32 half (sys.h) */
#include <windows.h>
#include <winternl.h>
#include <novapointer.h>
#include <stdlib.h>
#include "sys.h"

unsigned long long SysDwm(unsigned long long arg, unsigned op, void *ptr) { return NtNovaGuiCtl(arg, DWM_CTL, op, ptr); }

void SysUrgent(void)
{
    SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), -7);          /* 17 */
}

void *SysRoom(unsigned long long bytes)
{
    char *p = VirtualAlloc(NULL, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    for (unsigned long long i = 0; p && i < bytes; i += 4096) ((volatile char *)p)[i] = 0;
    return p;
}

void SysFree(void *p)    { if (p) VirtualFree(p, 0, MEM_RELEASE); }
void SysWait(unsigned ms) { Sleep(ms); }

void SysPointers(int scale, bool arrow)
{
    int side = NOVA_POINTER_BOX * scale, phases, px = side * side;
    int *buf = malloc((6 + 2 * NOVA_POINTER_PHASES + (size_t)px * NOVA_POINTER_PHASES) * sizeof(*buf));
    for (int i = 0, id; buf && (id = NovaPointerAt(i, &phases)); i++) {
        if ((id == OCR_NORMAL) != arrow) continue;
        buf[0] = buf[1] = side;
        buf[4] = buf[5] = phases;
        for (int k = 0; k < phases; k++) {
            buf[6 + 2 * k] = k;
            buf[7 + 2 * k] = 1;                         /* (a tick or two: a turn in 1.28 s) */
            NovaPointerDraw(id, scale, k, TRUE, (unsigned *)buf + 6 + 2 * phases + (size_t)k * px, &buf[2], &buf[3]);
        }
        SysDwm((unsigned long long)id | (unsigned long long)scale << 16, DWM_POINTER, buf);
    }
    free(buf);
}
