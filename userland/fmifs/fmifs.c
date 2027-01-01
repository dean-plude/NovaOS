/*
 * fmifs.dll — formatting a volume: FormatEx, as format.com and Disk
 * Management call it
 *
 * The volume ("E:\" or "\\?\Volume{...}\") is opened and taken from the
 * kernel (NovaOS's IOCTL_NOVA_VOLUME_TAKE, kernel/um/um_disk.c: its drive
 * goes meanwhile), the new file system is written on it here (format.c),
 * and the kernel mounts it again: NTFS or FAT32, always a quick format; the
 * cluster size is the file system's default.  The callback hears PROGRESS (0, then 100) and DONE
 * with the outcome, or FSNOTSUPPORTED, VOLUMEINUSE or INSUFFICIENTRIGHTS
 * first when the volume can't be formatted.
 */

#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include "format.h"

#define EXPORT __declspec(dllexport)

typedef enum {
    PROGRESS = 0, DONEWITHSTRUCTURE = 1, INSUFFICIENTRIGHTS = 6, FSNOTSUPPORTED = 7, VOLUMEINUSE = 8,
    DONE = 11, OUTPUT = 14, STRUCTUREPROGRESS = 15, CLUSTERSIZETOOSMALL = 16
} CALLBACKCOMMAND;
typedef BOOLEAN (WINAPI *PFMIFSCALLBACK)(CALLBACKCOMMAND command, DWORD sub, PVOID info);

static int ieq_ascii(const WCHAR *a, const char *b)
{
    for (; *a && *b; a++, b++) if ((*a | 0x20) != (*b | 0x20)) return 0;
    return !*a && !*b;
}

/* The device to open for @root: "\\.\E:" or the volume name without its backslash */
static int device_of(const WCHAR *root, WCHAR *out, int cap)
{
    int n = 0;
    while (root[n]) n++;
    if (n >= 2 && root[1] == ':' && (n == 2 || (n == 3 && root[2] == '\\'))) {
        static const WCHAR pre[] = { '\\', '\\', '.', '\\' };
        for (int i = 0; i < 4; i++) out[i] = pre[i];
        out[4] = root[0]; out[5] = ':'; out[6] = 0;
        return 1;
    }
    if (n < 4 || n >= cap || root[0] != '\\' || root[1] != '\\') return 0;
    for (int i = 0; i <= n; i++) out[i] = root[i];
    if (out[n - 1] == '\\') out[n - 1] = 0;
    return 1;
}

bool VolumeWrite(void *volume, unsigned long long at, unsigned int count, const void *buf)
{
    const BYTE *p = buf;
    at *= FORMAT_SECTOR;
    for (unsigned long long left = (unsigned long long)count * FORMAT_SECTOR; left; ) {
        DWORD n = left < (4u << 20) ? (DWORD)left : 4u << 20, did = 0;
        OVERLAPPED o;
        memset(&o, 0, sizeof(o));
        o.Offset = (DWORD)at;
        o.OffsetHigh = (DWORD)(at >> 32);
        if (!WriteFile(volume, p, n, &did, &o) || did != n) return false;
        at += n;
        p += n;
        left -= n;
    }
    return true;
}

bool VolumeFlush(void *volume) { return FlushFileBuffers(volume) != 0; }

unsigned long long FileTimeNow(void)
{
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return (unsigned long long)t.dwHighDateTime << 32 | t.dwLowDateTime;
}

static BOOL take(HANDLE h, DWORD yes)
{
    DWORD got;
    return DeviceIoControl(h, IOCTL_NOVA_VOLUME_TAKE, &yes, sizeof(yes), 0, 0, &got, 0);
}

/* Format the volume @h as NTFS or FAT32, labelled @label */
static BOOL format_volume(HANDLE h, bool ntfs, const char *label)
{
    NOVA_VOLUME_INFO v;
    LARGE_INTEGER c;
    char name[16];
    DWORD got;
    if (!DeviceIoControl(h, IOCTL_NOVA_VOLUME_INFO, 0, 0, &v, sizeof(v), &got, 0)) return FALSE;
    if (v.Flags & NOVA_VOLUME_NOVA) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    ULONGLONG sectors = v.Length / FORMAT_SECTOR;
    if (sectors < (ntfs ? FORMAT_NTFS_MIN : FORMAT_FAT_MIN)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!take(h, 1)) return FALSE;
    QueryPerformanceCounter(&c);
    snprintf(name, sizeof(name), "volume %lu", v.Number);
    BOOL ok = FormatVolume(h, name, ntfs, label, v.Offset / FORMAT_SECTOR, sectors,
                           (FileTimeNow() ^ (ULONGLONG)c.QuadPart << 20) * 0x9E3779B97F4A7C15ull);
    DWORD err = ok ? 0 : ERROR_IO_DEVICE;
    if (!take(h, 0) && ok) { ok = FALSE; err = GetLastError(); }
    if (!ok) SetLastError(err);
    return ok;
}

EXPORT VOID WINAPI FormatEx(PWCHAR root, DWORD media, PWCHAR format, PWCHAR label, BOOL quick, DWORD cluster,
                            PFMIFSCALLBACK callback)
{
    (void)media; (void)quick; (void)cluster;
    BOOLEAN ok = FALSE;
    DWORD percent = 0;
    WCHAR dev[MAX_PATH];
    char name[33];
    int n = 0;
    bool ntfs = !format || ieq_ascii(format, "NTFS");
    if (!ntfs && !ieq_ascii(format, "FAT32")) {
        if (callback) callback(FSNOTSUPPORTED, 0, NULL);
        if (callback) callback(DONE, 0, &ok);
        return;
    }
    for (; label && label[n] && n < 32; n++) name[n] = label[n] < 0x80 ? (char)label[n] : '_';
    name[n] = 0;
    if (!root || !device_of(root, dev, MAX_PATH)) {
        if (callback) callback(DONE, 0, &ok);
        return;
    }
    if (callback) callback(PROGRESS, 0, &percent);
    HANDLE h = CreateFileW(dev, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) {
        if (callback) callback(GetLastError() == ERROR_ACCESS_DENIED ? INSUFFICIENTRIGHTS : VOLUMEINUSE, 0, NULL);
    } else {
        ok = format_volume(h, ntfs, name) != 0;
        DWORD err = GetLastError();
        CloseHandle(h);
        if (!ok && callback) callback(err == ERROR_ACCESS_DENIED ? VOLUMEINUSE : err == ERROR_INVALID_PARAMETER ?
                                      CLUSTERSIZETOOSMALL : DONEWITHSTRUCTURE, 0, NULL);
        if (!ok) SetLastError(err);
    }
    if (ok && callback) {
        percent = 100;
        callback(PROGRESS, 0, &percent);
        callback(STRUCTUREPROGRESS, 0, NULL);
    }
    if (callback) callback(DONE, 0, &ok);
}

/* The file systems FormatEx makes, by index: "NTFS", "FAT32" */
EXPORT BOOLEAN WINAPI QueryAvailableFileSystemFormat(DWORD index, PWCHAR name, PUCHAR major, PUCHAR minor, BOOLEAN *latest)
{
    static const char *fs[] = { "NTFS", "FAT32" };
    if (index >= 2) return FALSE;
    int i = 0;
    for (; fs[index][i]; i++) name[i] = (WCHAR)fs[index][i];
    name[i] = 0;
    if (major) *major = index ? 0 : 3;
    if (minor) *minor = index ? 0 : 1;
    if (latest) *latest = TRUE;
    return TRUE;
}
