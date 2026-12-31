/*
 * um_system.c — what Settings and the Terminal's commands ask of the
 * kernel that no Windows function gives (NtNovaGuiCtl's SYSTEM_CTL,
 * userland/include/novasys.h; userland/programs/novasettings.c, nova.c,
 * certutil.c)
 */

#include "um_internal.h"
#include "../ke/probe.h"
#include "../mm/vmm.h"
#include "../ke/version.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../fs/persist.h"
#include "../fs/reset.h"
#include "../fs/setup.h"
#include "../fs/update.h"
#include "../hal/display.h"
#include "../hal/fwcfg.h"
#include "../hal/serial.h"
#include "../net/net.h"
#include "../wm/desktop.h"
#include "../apps/iconset.h"
#include "../../userland/include/novasys.h"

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
    NovaSysUpdate u;
    memset(&u, 0, sizeof(u));
    ksnprintf(u.notice, sizeof(u.notice), "%s", UpdateBootNotice());
    ksnprintf(u.ready, sizeof(u.ready), "%s", UpdateReadyVersion());
    if (SetupIsLive()) ksnprintf(u.live, sizeof(u.live), "%s", SetupMediaName());
    if (FwCfgFile("opt/novaos/update-key", u.test_key, 64) != 64) u.test_key[0] = '\0';
    return give(ptr, &u, sizeof(u));
}

static UINT64 stage(UINT64 ptr)
{
    NovaSysStage *q = kmalloc(sizeof(*q));
    UINT64 done = 0;
    if (!q) return 0;
    if (NT_SUCCESS(CopyFromUser(q, (const void *)(uintptr_t)ptr, sizeof(*q)))) {
        q->kernel[sizeof(q->kernel) - 1] = q->loader[sizeof(q->loader) - 1] = q->version[sizeof(q->version) - 1] = '\0';
        q->error[0] = '\0';
        UpdateFile k = { .path = q->kernel + 2 }, l = { .path = q->loader + 2 };      /* ("C:\\...") */
        memcpy(k.sha256, q->kernel_sha256, 32);
        memcpy(l.sha256, q->loader_sha256, 32);
        if (!um_caller_is_admin()) ksnprintf(q->error, sizeof(q->error), "Only an administrator can install an update.");
        else if (q->kernel[1] != ':' || (q->loader[0] && q->loader[1] != ':')) ksnprintf(q->error, sizeof(q->error), "Bad path.");
        else done = UpdateStage(&k, q->loader[0] ? &l : NULL, q->version, q->error, sizeof(q->error));
        if (!give(ptr, q, sizeof(*q))) done = 0;
    }
    kfree(q);
    return done;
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

/* The certificate stores (net/net.h) */
static UINT64 cert(UINT64 ptr)
{
    NovaSysCert *q = kmalloc(sizeof(*q));
    UINT64 r = 0;
    if (!q) return 0;
    if (!NT_SUCCESS(CopyFromUser(q, (const void *)(uintptr_t)ptr, sizeof(*q)))) { kfree(q); return 0; }
    q->id[sizeof(q->id) - 1] = '\0';
    q->name[0] = q->issuer[0] = q->error[0] = '\0';
    q->count = 0;
    void *file = NULL;
    if (q->op == NOVASYS_CERT_ROOT) {
        bool user = false;
        r = q->index < 0x10000 && NetRootName((int)q->index, q->name, sizeof(q->name), &user);
        q->count = user;
    } else if (q->op == NOVASYS_CERT_PERSONAL) {
        r = q->index < (unsigned)NetPersonalSlots();
        if (r && !NetPersonalName((int)q->index, q->name, sizeof(q->name), q->issuer, sizeof(q->issuer)))
            q->name[0] = q->issuer[0] = '\0';
        else if (r && !q->name[0]) ksnprintf(q->name, sizeof(q->name), "(unnamed)");
    } else if (!um_caller_is_admin()) {
        ksnprintf(q->error, sizeof(q->error), "Access is denied.");
    } else if (q->op == NOVASYS_CERT_ADD_ROOTS || q->op == NOVASYS_CERT_ADD_PERSONAL) {
        if (q->size && q->size <= NOVASYS_CERT_MAX) file = kmalloc(q->size);
        if (!file || !NT_SUCCESS(CopyFromUser(file, (const void *)(uintptr_t)q->data, q->size)))
            ksnprintf(q->error, sizeof(q->error), "The file could not be read.");
        else if (q->op == NOVASYS_CERT_ADD_ROOTS)
            q->count = (unsigned)NetImportRoots(file, q->size, q->error, sizeof(q->error));
        else
            q->count = (unsigned)NetImportPfx(file, q->size, q->id, q->name, sizeof(q->name), q->error, sizeof(q->error));
        r = q->count != 0;
    } else if (q->op == NOVASYS_CERT_DELETE_ROOTS || q->op == NOVASYS_CERT_DELETE_PERSONAL) {
        q->count = (unsigned)(q->op == NOVASYS_CERT_DELETE_ROOTS ? NetDeleteRoots : NetDeletePersonal)
                       (q->id, q->name, sizeof(q->name), q->error, sizeof(q->error));
        r = q->count != 0;
    }
    if (file) { memset(file, 0, q->size); kfree(file); }     /* (a .pfx: it holds a private key) */
    memset(q->id, 0, sizeof(q->id));                          /* (or its password) */
    if (!give(ptr, q, sizeof(*q))) r = 0;
    kfree(q);
    return r;
}

/* How a process of the caller's ended */
static UINT64 process_exit(UINT64 ptr)
{
    NovaSysExit q;
    if (!NT_SUCCESS(CopyFromUser(&q, (const void *)(uintptr_t)ptr, sizeof(q)))) return 0;
    if (!q.process) {
        ksnprintf(q.why, sizeof(q.why), "%s", UmCurrent()->start_error);
        return give(ptr, &q, sizeof(q));
    }
    UmObject *o = um_handle_object_limited(UmCurrent(), q.process, UO_PROCESS);
    if (!o) return 0;
    q.name[0] = q.why[0] = q.report[0] = '\0';
    IrqState s = ob_lock();
    const UmProcess *p = o->proc;
    q.exited = o->signaled;
    q.status = p ? p->exit_status : (UINT32)o->count;
    if (p) {
        ksnprintf(q.name, sizeof(q.name), "%s", p->name);
        ksnprintf(q.why, sizeof(q.why), "%s", p->why);
        ksnprintf(q.report, sizeof(q.report), "%s", p->crash_report);
    }
    ob_unlock(s);
    um_ob_unref(o);
    return give(ptr, &q, sizeof(q));
}

static UINT64 serial(UINT64 ptr)
{
    static volatile bool on;                                 /* one switch for every Terminal */
    NovaSysSerial q;
    char buf[512];
    if (!NT_SUCCESS(CopyFromUser(&q, (const void *)(uintptr_t)ptr, sizeof(q)))) return 0;
    if (q.op != NOVASYS_SERIAL_WRITE) { on = q.op == NOVASYS_SERIAL_ON; return 1; }
    for (UINT32 at = 0; on && at < q.len;) {
        UINT32 n = q.len - at < sizeof(buf) ? q.len - at : sizeof(buf);
        if (!NT_SUCCESS(CopyFromUser(buf, (const void *)(uintptr_t)(q.text + at), n))) return 0;
        kserial_write(buf, n);
        at += n;
    }
    return 1;
}

UINT64 UmSystemCtl(UINT64 op, UINT64 ptr)
{
    if (um_caller_integrity() < 0x2000) return 0;            /* (a sandboxed program) */
    switch (op) {
    case SYSTEM_CTL_INFO:           return info(ptr);
    case SYSTEM_CTL_DISK:           return disk(ptr);
    case SYSTEM_CTL_UPDATE:         return update(ptr);
    case SYSTEM_CTL_UPDATE_STAGE:   return stage(ptr);
    case SYSTEM_CTL_REPORT:         return UmSystemReport(ptr);
    case SYSTEM_CTL_CERT:           return cert(ptr);
    case SYSTEM_CTL_EXIT:           return process_exit(ptr);
    case SYSTEM_CTL_SERIAL:         return serial(ptr);
    case SYSTEM_CTL_RESET:          return um_caller_is_admin() && ResetRequest() ? 1 : 0;
    case SYSTEM_CTL_THEME: case SYSTEM_CTL_PICTURE: case SYSTEM_CTL_ICONSET: return personalize(op, ptr);
    }
    return 0;
}
