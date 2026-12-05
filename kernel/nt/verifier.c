/*
 * verifier.c — opt-in checks for Windows kernel drivers.
 *
 * The first check follows the Driver Verifier rule that pageable pool may
 * not be allocated at DISPATCH_LEVEL or above.  This kernel does not page
 * driver code or pool out yet, but catching the invalid call still exposes
 * a driver bug before those facilities are added.  Violations are reported
 * with the driver and call site; they do not stop the machine.
 */
#include "nt.h"
#include "../ke/irql.h"
#include "../ke/printf.h"
#include "../fs/bootlog.h"

void NtVerifierCheckPagedPool(int pool_type, void *caller)
{
    /* POOL_TYPE values 1, 5, 257 and 261 are pageable variants. */
    if (!NtDrvVerifierEnabled() ||
        (pool_type != 1 && pool_type != 5 && pool_type != 257 && pool_type != 261) ||
        KeIrql() < DISPATCH_LEVEL)
        return;

    NtDriver *drv = NtDrvByAddress((UINT64)(uintptr_t)caller);
    kprintf("[VERIFIER] DRIVER_VIOLATION: %s allocated PagedPool at IRQL %u (caller=%p)\n",
            drv ? drv->service : "unknown driver", KeIrql(), caller);
    BootLogRequest();
}
