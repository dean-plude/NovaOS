/*
 * um_setup.c — what Setup asks the kernel for: the installation media the
 * bootloader left in memory and the files that came beside it
 * (NtNovaGuiCtl's SETUP_CTL, userland/include/novasetup.h;
 * userland/programs/setuphost.c)
 */

#include "um_internal.h"
#include "../ke/probe.h"
#include "../ke/printf.h"
#include "../lib/string.h"
#include "../drivers/nvme.h"
#include "../fs/bootfiles.h"
#include "../fs/persist.h"
#include "../fs/setup.h"
#include "../../userland/include/novasetup.h"

static UINT64 give(UINT64 ptr, const void *data, size_t n) { return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, data, n)); }
static bool take(void *to, UINT64 ptr, size_t n) { return NT_SUCCESS(CopyFromUser(to, (const void *)(uintptr_t)ptr, n)); }

UINT64 UmSetupCtl(UINT64 op, UINT64 ptr)
{
    if (!um_caller_is_admin()) return 0;
    switch (op) {
    case SETUP_CTL_INFO: {
        SetupMedia i;
        memset(&i, 0, sizeof(i));
        i.live = SetupIsLive();
        ksnprintf(i.media, sizeof(i.media), "%s", SetupMediaName());
        i.c_saved = PersistActive();
        i.vmd = NvmeBehindVmd();
        i.kernel = SetupMediaSize(false);
        i.loader = SetupMediaSize(true);
        i.files = BootFilesBytes();
        return give(ptr, &i, sizeof(i));
    }
    case SETUP_CTL_READ: {
        SetupMediaRead r;
        if (!take(&r, ptr, sizeof(r))) return 0;
        UINT64 size = SetupMediaSize(r.loader != 0);
        if (r.at >= size) return 0;
        UINT64 n = size - r.at < r.size ? size - r.at : r.size;
        return give(r.to, SetupMediaData(r.loader != 0) + r.at, n) ? n : 0;
    }
    case SETUP_CTL_FILE: {
        SetupMediaFile f;
        if (!take(&f, ptr, sizeof(f)) || f.index >= (UINT32)BootFilesCount()) return 0;
        memset(f.path, 0, sizeof(f.path));
        ksnprintf(f.path, sizeof(f.path), "%s", BootFilesPath((int)f.index));
        return give(ptr, &f, sizeof(f));
    }
    }
    return 0;
}
