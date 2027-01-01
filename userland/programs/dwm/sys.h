/*
 * sys.h — dwm.exe's Win32 half (sys.c): windows.h and the drawing's
 * headers do not go together
 */
#pragma once

#include <novadwm.h>

/* NtNovaGuiCtl(@arg, DWM_CTL, @op, @ptr) */
unsigned long long SysDwm(unsigned long long arg, unsigned op, void *ptr);

/* Ahead of every program, as the kernel's own desktop thread is */
void  SysUrgent(void);

/* @bytes of zeroed memory, there at once (the kernel writes to it with the
 * desktop's lock held, which is no time to go looking for pages); NULL:
 * there is none */
void *SysRoom(unsigned long long bytes);
void  SysFree(void *p);
void  SysWait(unsigned ms);
