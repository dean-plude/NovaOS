/* Ring 0 bindings for the desktop renderer's privileged operations. */
#include "platform.h"
#include "wm.h"
#include "../arch/x86_64/cpu.h"
#include "../gdi/memory.h"
#include "../ke/prof.h"
#include "../ke/scheduler.h"
#include "../ke/smp.h"
#include "../lib/string.h"
#include "../um/um.h"

void WmPaintClient(WND *w)
{
    /* Composition releases the big kernel lock. Native painters can read
     * state protected by it and, unless marked otherwise, the file system. */
    bool files = !w->paint_lock_free && !w->paint_fs_free;
    if (files) FsLock();
    if (!w->paint_lock_free) bkl_acquire();
    w->on_paint(w);
    if (!w->paint_lock_free) bkl_release();
    if (files) FsUnlock();
}

UINT64 WmAnimationTicks(void) { return sched_ticks(); }
UINT64 WmFrameStart(void) { return rdtsc(); }

void WmFrameProfile(UINT64 start, bool full, bool spoiled)
{
    ProfFrame(rdtsc() - start, full, spoiled);
}

void *WmReadAsset(const char *path, UINT32 limit, UINT32 *size)
{
    void *copy = NULL;
    FsLock();
    RamNode *f = RamfsResolve(NULL, path);
    if (f && !f->dir && RamfsLoad(f) && f->data && f->size && f->size <= limit) {
        copy = GdiAlloc(f->size);
        if (copy) {
            memcpy(copy, f->data, f->size);
            *size = f->size;
        }
    }
    FsUnlock();
    return copy;
}
