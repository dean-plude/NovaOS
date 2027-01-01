/*
 * disk.c — setuphost.exe's Windows half (host.h), and what the kernel's
 * file system code expects of the kernel: memory, the clock, the log
 */
#include <windows.h>
#include <winioctl.h>
#include <winternl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"

__declspec(dllimport) NTSTATUS NTAPI NtQuerySystemEnvironmentValueEx(PUNICODE_STRING name, GUID *vendor, void *value, ULONG *len, ULONG *attrs);
__declspec(dllimport) NTSTATUS NTAPI NtSetSystemEnvironmentValueEx(PUNICODE_STRING name, GUID *vendor, void *value, ULONG len, ULONG attrs);
__declspec(dllimport) BOOLEAN WINAPI SystemFunction036(void *buf, ULONG len);        /* RtlGenRandom */

#define PIECE (4u << 20)                    /* read or written in one call */

/* -----------------------------------------------------------------------
 * The disks
 * ----------------------------------------------------------------------- */
bool HostDisk(int i, SetupDiskInfo *info, bool write, void **handle)
{
    char path[40];
    DWORD n = 0;
    snprintf(path, sizeof(path), "\\\\.\\PhysicalDrive%d", i);
    HANDLE h = CreateFileA(path, GENERIC_READ | (write ? GENERIC_WRITE : 0), FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = DeviceIoControl(h, IOCTL_NOVA_DISK_INFO, NULL, 0, info, sizeof(*info), &n, NULL) && n == sizeof(*info);
    if (ok && handle) *handle = h;
    else CloseHandle(h);
    return ok;
}

void HostClose(void *handle) { CloseHandle(handle); }

static bool transfer(void *h, unsigned long long lba, unsigned int sectors, BYTE *buf, bool write)
{
    unsigned long long at = lba * SETUP_SECTOR, left = (unsigned long long)sectors * SETUP_SECTOR;
    while (left) {
        DWORD n = left < PIECE ? (DWORD)left : PIECE, did = 0;
        OVERLAPPED o;
        memset(&o, 0, sizeof(o));
        o.Offset = (DWORD)at;
        o.OffsetHigh = (DWORD)(at >> 32);
        if (!(write ? WriteFile(h, buf, n, &did, &o) : ReadFile(h, buf, n, &did, &o)) || did != n) return false;
        at += n;
        buf += n;
        left -= n;
    }
    return true;
}

bool HostRead(void *h, unsigned long long lba, unsigned int n, void *buf)        { return transfer(h, lba, n, buf, false); }
bool HostWrite(void *h, unsigned long long lba, unsigned int n, const void *buf) { return transfer(h, lba, n, (BYTE *)buf, true); }
bool HostFlush(void *h) { return FlushFileBuffers(h) != 0; }

bool HostTake(void *h, unsigned int how)
{
    DWORD n;
    return DeviceIoControl(h, IOCTL_NOVA_DISK_TAKE, &how, sizeof(how), NULL, 0, &n, NULL) != 0;
}

bool HostAdoptC(void *h, unsigned long long lba)
{
    unsigned long long at = lba * SETUP_SECTOR;
    DWORD n;
    return DeviceIoControl(h, IOCTL_NOVA_DISK_ADOPT_C, &at, sizeof(at), NULL, 0, &n, NULL) != 0;
}

/* -----------------------------------------------------------------------
 * The installation media, and drive C:'s files
 * ----------------------------------------------------------------------- */
bool HostMedia(SetupMedia *m)
{
    memset(m, 0, sizeof(*m));
    return NtNovaGuiCtl(0, SETUP_CTL, SETUP_CTL_INFO, m) != 0;
}

bool HostReadMedia(bool loader, void *buf, unsigned long long size)
{
    for (unsigned long long at = 0; at < size; ) {
        SetupMediaRead r = { loader, size - at < PIECE ? (unsigned int)(size - at) : PIECE, at, (ULONG_PTR)buf + at };
        unsigned long long n = (unsigned long long)NtNovaGuiCtl(0, SETUP_CTL, SETUP_CTL_READ, &r);
        if (!n) return false;
        at += n;
    }
    return true;
}

bool HostMediaFile(unsigned int i, char *path)
{
    SetupMediaFile f;
    memset(&f, 0, sizeof(f));
    f.index = i;
    if (!NtNovaGuiCtl(0, SETUP_CTL, SETUP_CTL_FILE, &f) || f.path[0] != '\\') return false;
    memcpy(path, f.path, sizeof(f.path));
    return true;
}

void *HostReadFile(const char *path, unsigned int *size)
{
    char full[MAX_PATH + 4];
    WCHAR w[MAX_PATH + 4];
    LARGE_INTEGER len;
    snprintf(full, sizeof(full), "C:%s", path);
    if (!MultiByteToWideChar(CP_UTF8, 0, full, -1, w, MAX_PATH + 4)) return NULL;
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    DWORD got = 0;
    BYTE *b = GetFileSizeEx(h, &len) && len.QuadPart < 0x7FFFFFFF ? malloc((size_t)len.QuadPart + 1) : NULL;
    bool ok = b && (!len.QuadPart || (ReadFile(h, b, (DWORD)len.QuadPart, &got, NULL) && got == (DWORD)len.QuadPart));
    CloseHandle(h);
    if (!ok) { free(b); return NULL; }
    *size = got;
    return b;
}

void HostFree(void *p) { free(p); }

/* -----------------------------------------------------------------------
 * The firmware's variables
 * ----------------------------------------------------------------------- */
static GUID g_efi = { 0x8BE4DF61, 0x93CA, 0x11D2, { 0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C } };   /* EFI_GLOBAL_VARIABLE */
#define EFI_VAR_NV_BS_RT 7                  /* kept, and there for the boot loader and for the system */

static UNICODE_STRING *var_name(const char *name, WCHAR w[32], UNICODE_STRING *u)
{
    int n = 0;
    for (; name[n] && n < 31; n++) w[n] = (BYTE)name[n];
    w[n] = 0;
    u->Buffer = w;
    u->Length = (USHORT)(2 * n);
    u->MaximumLength = (USHORT)(2 * n + 2);
    return u;
}

unsigned int HostGetVariable(const char *name, void *buf, unsigned int *size)
{
    WCHAR w[32];
    UNICODE_STRING u;
    ULONG n = *size, attrs;
    NTSTATUS st = NtQuerySystemEnvironmentValueEx(var_name(name, w, &u), &g_efi, buf, &n, &attrs);
    *size = n;
    return (unsigned int)st;
}

unsigned int HostSetVariable(const char *name, const void *buf, unsigned int size)
{
    WCHAR w[32];
    UNICODE_STRING u;
    return (unsigned int)NtSetSystemEnvironmentValueEx(var_name(name, w, &u), &g_efi, (void *)buf, size, EFI_VAR_NV_BS_RT);
}

bool HostFirmware(void)
{
    BYTE b[1024];
    unsigned int n = sizeof(b);
    return HostGetVariable("BootOrder", b, &n) != 0xC0000002u;       /* STATUS_NOT_IMPLEMENTED: no such services */
}

void HostRandom(void *buf, unsigned int n) { SystemFunction036(buf, n); }

/* -----------------------------------------------------------------------
 * What kernel/fs/ expects of the kernel (mm/vmm.h, ke/printf.h, hal/rtc.h)
 * ----------------------------------------------------------------------- */
void *kmalloc(size_t n) { return malloc(n ? n : 1); }
void *kzalloc(size_t n) { return calloc(1, n ? n : 1); }
void  kfree(void *p)    { free(p); }

void HostLog(const char *line) { OutputDebugStringA(line); }

void kprintf(const char *fmt, ...)
{
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    HostLog(line);
}

int ksnprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

unsigned long long HostNow(void)
{
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return (unsigned long long)t.dwHighDateTime << 32 | t.dwLowDateTime;
}

typedef struct { unsigned char second, minute, hour, day, month; unsigned short year; } RtcTime;   /* (hal/rtc.h) */
void rtc_read(RtcTime *t)
{
    SYSTEMTIME s;
    GetLocalTime(&s);
    *t = (RtcTime){ (BYTE)s.wSecond, (BYTE)s.wMinute, (BYTE)s.wHour, (BYTE)s.wDay, (BYTE)s.wMonth, s.wYear };
}
