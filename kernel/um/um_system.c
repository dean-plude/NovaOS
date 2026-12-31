/*
 * um_system.c — what Settings asks of the kernel that no Windows function
 * gives (NtNovaGuiCtl's SYSTEM_CTL, userland/include/novasys.h;
 * userland/programs/novasettings.c)
 */

#include "um_internal.h"
#include "../ke/probe.h"
#include "../mm/vmm.h"
#include "../ke/version.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../fs/persist.h"
#include "../fs/reset.h"
#include "../fs/update.h"
#include "../hal/display.h"
#include "../net/net.h"
#include "../wm/desktop.h"
#include "../apps/iconset.h"
#include "../../userland/include/novasys.h"

_Static_assert(NOVASYS_UPDATE_IDLE == (int)UPDATE_IDLE && NOVASYS_UPDATE_FAILED == (int)UPDATE_FAILED, "UpdateState");

static UINT64 give(UINT64 ptr, const void *data, size_t n) { return NT_SUCCESS(CopyToUser((void *)(uintptr_t)ptr, data, n)); }

static UINT64 info(UINT64 ptr)
{
    NovaSysInfo i;
    int imported = 0;
    memset(&i, 0, sizeof(i));
    ksnprintf(i.version, sizeof(i.version), "%s", NovaVersion());
    ksnprintf(i.display_driver, sizeof(i.display_driver), "%s", DisplayDriverName());
    if (DisplayAdapterName()) ksnprintf(i.display_adapter, sizeof(i.display_adapter), "%s", DisplayAdapterName());
    for (int h = 0; h < DisplayHeadCount() && h < NOVASYS_HEADS; h++)
        if (DisplayHeadName(h)) ksnprintf(i.head[h], sizeof(i.head[h]), "%s", DisplayHeadName(h));
    i.can_flip = DisplayCanFlip();
    i.roots = (unsigned)NetRootCount(&imported);
    i.roots_imported = (unsigned)imported;
    i.personal = (unsigned)NetPersonalCount();
    return give(ptr, &i, sizeof(i));
}

static void count_files(const RamNode *d, NovaSysDisk *k)
{
    for (const RamNode *c = d->child; c; c = c->next) {
        if (c->dir) count_files(c, k);
        else { k->bytes += c->size; k->files++; }
    }
}

static UINT64 disk(UINT64 ptr)
{
    NovaSysDisk k;
    memset(&k, 0, sizeof(k));
    PersistWhere(k.where, sizeof(k.where));
    UINT64 left = 0, total = 0;
    k.has_space = PersistSpace(&left, &total);
    k.free = left;
    k.total = total;
    k.direct = PersistDirect() && k.has_space;
    k.saved = PersistActive();
    if (!k.direct) {
        FsLock();
        count_files(RamfsRoot(), &k);
        FsUnlock();
    }
    return give(ptr, &k, sizeof(k));
}

static UINT64 update(UINT64 ptr)
{
    UpdateStatus s;
    NovaSysUpdate *u = kzalloc(sizeof(*u));
    if (!u) return 0;
    UpdateGetStatus(&s);
    u->state = (unsigned)s.state;
    u->busy = s.busy;
    u->size = s.size;
    u->got = s.got;
    ksnprintf(u->version, sizeof(u->version), "%s", s.version);
    ksnprintf(u->notes, sizeof(u->notes), "%s", s.notes);
    ksnprintf(u->step, sizeof(u->step), "%s", s.step);
    ksnprintf(u->error, sizeof(u->error), "%s", s.error);
    ksnprintf(u->notice, sizeof(u->notice), "%s", UpdateBootNotice());
    UpdateGetChannel(u->channel, sizeof(u->channel));
    UINT64 ok = give(ptr, u, sizeof(*u));
    kfree(u);
    return ok;
}

/* The desktop's choices, which the user makes: the theme, the picture or
 * the icon set */
static UINT64 personalize(UINT64 op, UINT64 ptr)
{
    char p[NOVASYS_PATH];
    unsigned theme = 0;
    bool ok = op == SYSTEM_CTL_THEME ? NT_SUCCESS(CopyFromUser(&theme, (const void *)(uintptr_t)ptr, sizeof(theme)))
                                     : NT_SUCCESS(CopyFromUser(p, (const void *)(uintptr_t)ptr, sizeof(p)));
    if (!ok) return 0;
    p[sizeof(p) - 1] = '\0';
    DesktopLock();                                           /* (and the files') */
    if (op == SYSTEM_CTL_THEME) {
        ok = DesktopSetTheme((int)theme);
    } else if (op == SYSTEM_CTL_PICTURE) {
        RamNode *f = (p[0] | 0x20) == 'c' && p[1] == ':' ? RamfsResolve(NULL, p + 2) : NULL;
        ok = f && !f->dir;
        if (ok) DesktopSetPicture(p + 2);
    } else {
        ok = !strchr(p, '\\') && !strchr(p, '/') && IconSetChoose(p);
    }
    DesktopUnlock();
    return ok ? 1 : 0;
}

UINT64 UmSystemCtl(UINT64 op, UINT64 ptr)
{
    if (um_caller_integrity() < 0x2000) return 0;            /* (a sandboxed program) */
    switch (op) {
    case SYSTEM_CTL_INFO:           return info(ptr);
    case SYSTEM_CTL_DISK:           return disk(ptr);
    case SYSTEM_CTL_UPDATE:         return update(ptr);
    case SYSTEM_CTL_UPDATE_CHECK:   return UpdateCheck() ? 1 : 0;
    case SYSTEM_CTL_UPDATE_INSTALL: return UpdateInstall() ? 1 : 0;
    case SYSTEM_CTL_RESET:          return um_caller_is_admin() && ResetRequest() ? 1 : 0;
    case SYSTEM_CTL_THEME: case SYSTEM_CTL_PICTURE: case SYSTEM_CTL_ICONSET: return personalize(op, ptr);
    }
    return 0;
}
