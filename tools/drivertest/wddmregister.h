#pragma once
#include "../../kernel/nt/dxgk.h"

#define IMPORT __declspec(dllimport) NT_API
IMPORT unsigned int DbgPrint(const char *fmt, ...);
IMPORT NT_STATUS IoGetDeviceObjectPointer(NT_UNICODE_STRING *name, unsigned int access, NT_FILE_OBJECT **file,
                                          NT_DEVICE_OBJECT **dev);
IMPORT NT_IRP   *IoBuildDeviceIoControlRequest(unsigned int code, NT_DEVICE_OBJECT *dev, void *in, unsigned int in_len,
                                               void *out, unsigned int out_len, unsigned char internal, NT_KEVENT *ev,
                                               NT_IO_STATUS_BLOCK *iosb);
IMPORT NT_STATUS IofCallDriver(NT_DEVICE_OBJECT *dev, NT_IRP *irp);
IMPORT void      KeInitializeEvent(NT_KEVENT *ev, int type, unsigned char state);
IMPORT NT_STATUS KeWaitForSingleObject(void *obj, int reason, char mode, unsigned char alertable, long long *timeout);
IMPORT void      ObfDereferenceObject(void *obj);

static NT_STATUS initialize_miniport(NT_DRIVER_OBJECT *drv, NT_UNICODE_STRING *reg, unsigned int ioctl, void *init)
{
    static NT_WCHAR name[] = { '\\', 'D', 'e', 'v', 'i', 'c', 'e', '\\', 'D', 'x', 'g', 'K', 'r', 'n', 'l' };
    NT_UNICODE_STRING u = { sizeof(name), sizeof(name), name };
    NT_FILE_OBJECT *file;
    NT_DEVICE_OBJECT *dev;
    NT_STATUS st = IoGetDeviceObjectPointer(&u, 0x001F01FFu /* FILE_ALL_ACCESS */, &file, &dev);
    if (!NT_SUCCESS_(st)) return st;
    DXGKRNL_DPIINITIALIZE dpi = 0;
    NT_KEVENT ev;
    NT_IO_STATUS_BLOCK iosb;
    KeInitializeEvent(&ev, 0 /* NotificationEvent */, 0);
    NT_IRP *irp = IoBuildDeviceIoControlRequest(ioctl, dev, 0, 0, &dpi, sizeof(dpi), 1, &ev, &iosb);
    if (!irp) { ObfDereferenceObject(file); return NT_STATUS_INSUFFICIENT_RESOURCES; }
    st = IofCallDriver(dev, irp);
    if (st == NT_STATUS_PENDING) { KeWaitForSingleObject(&ev, 0, 0, 0, 0); st = iosb.Status; }
    ObfDereferenceObject(file);
    if (!NT_SUCCESS_(st) || !dpi) return NT_SUCCESS_(st) ? NT_STATUS_UNSUCCESSFUL : st;
    return dpi(drv, reg, init);
}
