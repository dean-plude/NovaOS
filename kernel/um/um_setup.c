/*
 * um_setup.c — the installer, for its window (NtNovaGuiCtl's SETUP_CTL,
 * fs/setupapi.h; userland/programs/novasetup.c)
 */

#include "um_internal.h"
#include "../ke/probe.h"
#include "../ke/printf.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../drivers/nvme.h"
#include "../fs/persist.h"
#include "../fs/setup.h"
#include "../ke/smp.h"
#include "../wm/desktop.h"

static UINT64 give(UINT64 ptr, const void *data, size_t n) { return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, data, n)); }

UINT64 UmSetupCtl(UINT64 op, UINT64 ptr)
{
    if (!um_caller_is_admin()) return 0;
    switch (op) {
    case SETUP_CTL_INFO: {
        SetupInfo i;
        memset(&i, 0, sizeof(i));
        i.live = SetupIsLive();
        ksnprintf(i.media, sizeof(i.media), "%s", SetupMediaName());
        i.c_saved = PersistActive();
        i.vmd = NvmeBehindVmd();
        i.beside_bytes = SetupBesideBytes();
        return give(ptr, &i, sizeof(i));
    }
    case SETUP_CTL_DISKS: {
        SetupDisk *d = kzalloc(SETUP_MAX_DISKS * sizeof(SetupDisk));
        if (!d) return 0;
        DesktopLock();                          /* (it reads the disks' volumes) */
        bkl_acquire();
        int n = SetupListDisks(d, SETUP_MAX_DISKS);
        bkl_release();
        DesktopUnlock();
        UINT64 ok = give(ptr, d, (size_t)n * sizeof(SetupDisk));
        kfree(d);
        return ok ? (UINT64)n : 0;
    }
    case SETUP_CTL_START: {
        SetupRequest *q = kmalloc(sizeof(*q));
        bool ok = q && NT_SUCCESS(CopyFromUser(q, (const void *)(uintptr_t)ptr, sizeof(*q)));
        if (ok) {
            DesktopLock();
            bkl_acquire();
            ok = SetupStart(&q->disk, q->how);
            bkl_release();
            DesktopUnlock();
        }
        kfree(q);
        return ok ? 1 : 0;
    }
    case SETUP_CTL_STATUS: {
        SetupStatus st;
        SetupGetStatus(&st);
        return give(ptr, &st, sizeof(st));
    }
    }
    return 0;
}
