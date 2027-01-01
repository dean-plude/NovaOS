/*
 * update.c — an update of NovaOS on the EFI System Partition (see update.h)
 *
 * The update service brings the files (UpdateStage).  An update the boot
 * loader started is watched by a thread ("update watch", UpdateBootWatch)
 * until the desktop is up, which then finishes it; one that failed is
 * thrown away by another (UpdateBootDone).
 */

#include "update.h"
#include "fat.h"
#include "persist.h"
#include "volumes.h"
#include "setup.h"
#include "recovery.h"
#include "../mm/vmm.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../um/um.h"
#include "../hal/acpi.h"
#include "../hal/watchdog.h"
#include "../arch/x86_64/apic.h"
#include "mbedtls/sha256.h"

#define NOVA_DIR     "\\EFI\\NOVA"
#define BOOT_DIR     "\\EFI\\BOOT"
/* in NOVA_DIR (the boot loader knows these names too) */
#define F_KERNEL     "kernel.elf"
#define F_NEW        "kernel.new"
#define F_OLD        "kernel.old"
#define F_LOADER_NEW "bootx64.new"
#define F_LOADER_OLD "bootx64.old"       /* the loader kernel.old came with (recovery.h) */
#define F_PENDING    "update.pnd"
#define F_TRYING     "update.try"
#define F_INFO       "update.txt"        /* "version X" and "from Y" of the staged update */
#define F_LOADER     "BOOTX64.EFI"       /* in BOOT_DIR */

static UINT64 g_boot_flags;
static volatile bool g_trial_finished;   /* this trial start made the update the installed version */
static volatile bool g_watching;         /* a trial start being watched (UpdateBootWatch) */
static volatile bool g_start_good;       /* ... reached the desktop */
static volatile UINT32 g_steps;          /* steps forward the start made (UpdateBootProgress) */
static const char *volatile g_step = "starting the kernel";
static char   g_notice[160];
static char   g_ready[NOVA_STAMP_VER_MAX];   /* the version staged since this start, or "" */

const char *UpdateBootNotice(void)  { return g_notice; }
const char *UpdateReadyVersion(void) { return g_ready; }

/* ---------------------------------------------------------------------------
 * The EFI System Partition NovaOS started from
 * ------------------------------------------------------------------------- */
static bool has_file(FatVol *v, const char *path)
{
    FatEntry e;
    return FatLookupPath(v, path, &e) && !e.dir;
}

/* Its FAT volume (mounted; the caller unmounts it) and \EFI\NOVA's
 * cluster, or NULL: the volume with NovaOS's kernel (or an update's
 * files) on it, the one on drive C:'s disk first */
static FatVol *open_esp(UINT32 *nova_dir)
{
    BlockDev *pref = PersistDevice();
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < BlockCount(); i++) {
            BlockDev *d = BlockGet(i);
            if ((pass == 0) != (d == pref)) continue;
            FatVol *v[8];
            bool blank;
            int n = DiskFatVolumes(d, v, 8, &blank), found = -1;
            for (int k = 0; k < n; k++) {
                if (found < 0 && (has_file(v[k], NOVA_DIR "\\" F_KERNEL) || has_file(v[k], NOVA_DIR "\\" F_TRYING) ||
                                  has_file(v[k], NOVA_DIR "\\" F_NEW))) {
                    FatEntry e;
                    if (FatLookupPath(v[k], NOVA_DIR, &e) && e.dir) { found = k; *nova_dir = e.cluster; continue; }
                }
                FatForget(v[k]);                          /* (only read: maybe drive C:'s volume) */
            }
            if (found >= 0) return v[found];
        }
    return NULL;
}

static bool sync(FatVol *v)
{
    bool ok = FatSync(v);
    BlockDev *d = FatDevice(v);
    if (d && d->flush) d->flush(d);
    return ok;
}

/* The ESP, one user at a time (an update being staged, the update's first
 * start finishing, recovery.c's failed-start count and startup repair):
 * open_esp with the lock taken (dropped again when there is none), and
 * esp_close, which unmounts it and lets go */
static volatile int g_esp_busy;

static FatVol *esp_open(UINT32 *nova_dir)
{
    while (__atomic_exchange_n(&g_esp_busy, 1, __ATOMIC_ACQUIRE)) sched_sleep_tick();
    FatVol *v = open_esp(nova_dir);
    if (!v) __atomic_store_n(&g_esp_busy, 0, __ATOMIC_RELEASE);
    return v;
}

static void esp_close(FatVol *v)
{
    FatUnmount(v);
    __atomic_store_n(&g_esp_busy, 0, __ATOMIC_RELEASE);
}

FatVol *UpdateEspOpen(UINT32 *nova_dir) { return esp_open(nova_dir); }
bool    UpdateEspSync(FatVol *esp)      { return sync(esp); }
void    UpdateEspClose(FatVol *esp)     { esp_close(esp); }

/* A file of the ESP read whole into a new buffer (*len), or NULL */
static UINT8 *read_file(FatVol *v, const char *path, UINT32 *len)
{
    FatEntry e;
    if (!FatLookupPath(v, path, &e) || e.dir) return NULL;
    UINT8 *buf = kmalloc(e.size + 1);
    if (!buf) return NULL;
    if (!FatRead(v, &e, buf)) { kfree(buf); return NULL; }
    buf[e.size] = '\0';
    *len = e.size;
    return buf;
}

/* "version X" / "from Y" of update.txt */
static void info_field(const char *info, const char *key, char *out, int cap)
{
    out[0] = '\0';
    if (!info) return;
    size_t kl = strlen(key);
    for (const char *p = info; *p; ) {
        if (!strncmp(p, key, kl) && p[kl] == ' ') {
            p += kl + 1;
            int n = 0;
            while (*p && *p != '\n' && *p != '\r' && n < cap - 1) out[n++] = *p++;
            out[n] = '\0';
            return;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

/* ---------------------------------------------------------------------------
 * Staging
 * ------------------------------------------------------------------------- */
/* The version stamped in a kernel image (version.c), or false */
static bool stamped_version(const UINT8 *img, UINT64 len, char *out)
{
    const char *mark = NovaVersionMark();
    for (UINT64 i = 0; i + NOVA_STAMP_MARK_LEN + NOVA_STAMP_VER_MAX <= len; i++)
        if (img[i] == (UINT8)mark[0] && !memcmp(img + i, mark, NOVA_STAMP_MARK_LEN)) {
            memcpy(out, img + i + NOVA_STAMP_MARK_LEN, NOVA_STAMP_VER_MAX);
            out[NOVA_STAMP_VER_MAX - 1] = '\0';
            return true;
        }
    return false;
}

/* Write @len bytes as \EFI\NOVA\@name and read them back */
static bool write_checked(FatVol *esp, UINT32 dir, const char *name, const UINT8 *data, UINT32 len)
{
    if (!FatWriteFile(esp, dir, name, data, len) || !sync(esp)) return false;
    char path[64];
    ksnprintf(path, sizeof(path), NOVA_DIR "\\%s", name);
    UINT32 got = 0;
    UINT8 *back = read_file(esp, path, &got);
    bool ok = back && got == len && !memcmp(back, data, len);
    kfree(back);
    return ok;
}

/* Delete the files an earlier update left (and kernel.old, for room) */
static void clear_staging(FatVol *esp, UINT32 dir, bool old_too)
{
    FatDelete(esp, dir, F_PENDING);
    FatDelete(esp, dir, F_TRYING);
    FatDelete(esp, dir, F_NEW);
    FatDelete(esp, dir, F_LOADER_NEW);
    FatDelete(esp, dir, F_INFO);
    if (old_too) FatDelete(esp, dir, F_OLD);
}

/* @f read in and pinned (*node, for RamfsUnpin), and checked to be what the
 * channel names: hashing it takes a while, so without the lock */
static bool load(const UpdateFile *f, const char *what, RamNode **node, char *err, int cap)
{
    UINT8 sum[32];
    FsLock();
    RamNode *n = RamfsResolve(NULL, f->path);
    bool there = n && !n->dir, read = false;
    if (there) {
        RamfsPin(n);                                       /* (reads it in) */
        *node = n;
        read = n->data != NULL;
    }
    FsUnlock();
    if (!read) { ksnprintf(err, cap, there ? "The downloaded %s could not be read." : "The downloaded %s is gone.", what); return false; }
    mbedtls_sha256((const unsigned char *)n->data, n->size, sum, 0);
    if (!memcmp(sum, f->sha256, sizeof(sum))) return true;
    ksnprintf(err, cap, "The downloaded %s is not the one the channel names (its SHA-256 differs).", what);
    return false;
}

static bool write_update(const RamNode *k, const RamNode *l, const char *version, char *err, int cap)
{
    UINT32 dir;
    FatVol *esp = esp_open(&dir);
    if (!esp) { ksnprintf(err, cap, "The EFI System Partition NovaOS started from was not found."); return false; }
    clear_staging(esp, dir, true);
    sync(esp);
    UINT64 need = (UINT64)k->size + (l ? l->size : 0) + (1u << 20), room = FatFreeBytes(esp);
    if (room < need) {
        ksnprintf(err, cap, "The EFI System Partition has %u MB free; the update needs %u MB.", (unsigned)(room >> 20),
                  (unsigned)((need + (1u << 20) - 1) >> 20));
        esp_close(esp);
        return false;
    }
    char info[128];
    ksnprintf(info, sizeof(info), "version %s\nfrom %s\n", version, NovaVersion());
    /* the mark last: until it is on the disk, the boot loader ignores the files */
    bool ok = write_checked(esp, dir, F_NEW, (const UINT8 *)k->data, (UINT32)k->size) &&
              (!l || write_checked(esp, dir, F_LOADER_NEW, (const UINT8 *)l->data, (UINT32)l->size)) &&
              FatWriteFile(esp, dir, F_INFO, info, (UINT32)strlen(info)) && sync(esp) &&
              FatWriteFile(esp, dir, F_PENDING, "pending\n", 8) && sync(esp);
    if (!ok) {
        clear_staging(esp, dir, false);
        sync(esp);
        ksnprintf(err, cap, "Writing the update to the EFI System Partition failed (it was removed again).");
    }
    esp_close(esp);
    return ok;
}

bool UpdateStage(const UpdateFile *kernel, const UpdateFile *loader, const char *version, char *err, int cap)
{
    static volatile int busy;
    RamNode *k = NULL, *l = NULL;
    char ver[NOVA_STAMP_VER_MAX];
    bool ok = false;
    if (SetupIsLive()) { ksnprintf(err, cap, "NovaOS is not installed on this PC."); return false; }
    if (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) { ksnprintf(err, cap, "Another update is being written."); return false; }
    if (g_ready[0]) ksnprintf(err, cap, "NovaOS %s is ready already: restart to finish it.", g_ready);
    else if (!load(kernel, "kernel", &k, err, cap) || (loader && !load(loader, "boot loader", &l, err, cap))) {}
    else if (k->size < 4 || memcmp(k->data, "\x7F" "ELF", 4) || !stamped_version((const UINT8 *)k->data, k->size, ver))
        ksnprintf(err, cap, "The downloaded kernel is not a NovaOS kernel.");
    else if (strcmp(ver, version))
        ksnprintf(err, cap, "The downloaded kernel is NovaOS %s, not %s as the channel says.", ver, version);
    else if (l && (l->size < 2 || l->data[0] != 'M' || l->data[1] != 'Z'))
        ksnprintf(err, cap, "The downloaded boot loader is not an EFI program.");
    else ok = write_update(k, l, version, err, cap);
    FsLock();
    if (k) RamfsUnpin(k);
    if (l) RamfsUnpin(l);
    FsUnlock();
    if (ok) {
        ksnprintf(g_ready, sizeof(g_ready), "%s", version);
        kprintf("[UPDATE] NovaOS %s is staged; it starts at the next restart\n", version);
    }
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
    return ok;
}

/* ---------------------------------------------------------------------------
 * At boot
 * ------------------------------------------------------------------------- */
void UpdateBootInfo(const BootInfo *info)
{
    if (!info || info->version < 3) return;
    g_boot_flags = info->boot_flags & (BOOT_FLAG_UPDATE_TRIAL | BOOT_FLAG_UPDATE_FAILED);
    if (g_boot_flags & BOOT_FLAG_UPDATE_TRIAL)
        kprintf("[UPDATE] This is the update's first start (NovaOS %s, from \\EFI\\NOVA\\kernel.new)\n", NovaVersion());
    if (g_boot_flags & BOOT_FLAG_UPDATE_FAILED)
        kprintf("[UPDATE] The boot loader started the previous kernel: the update did not finish starting\n");
}

/* The trial start reached the desktop: make the new kernel and loader the
 * installed ones */
static void finish(FatVol *esp, UINT32 dir, const char *info)
{
    char from[NOVA_STAMP_VER_MAX];
    info_field(info, "from", from, sizeof(from));
    UINT32 llen = 0;
    UINT8 *loader = read_file(esp, NOVA_DIR "\\" F_LOADER_NEW, &llen);
    FatDelete(esp, dir, F_OLD);
    bool ok = (!has_file(esp, NOVA_DIR "\\" F_KERNEL) || FatRename(esp, dir, F_KERNEL, F_OLD)) &&
              FatRename(esp, dir, F_NEW, F_KERNEL) && sync(esp);
    if (ok && loader) {
        /* the loader the previous kernel came with is kept beside it as
         * bootx64.old: the known-good set the Advanced startup menu starts
         * (recovery.h); an update without a loader keeps this one, so
         * kernel.old goes with it */
        FatEntry e;
        UINT32 olen = 0;
        UINT8 *cur = read_file(esp, BOOT_DIR "\\" F_LOADER, &olen);
        if (cur) FatWriteFile(esp, dir, F_LOADER_OLD, cur, olen);
        kfree(cur);
        ok = FatLookupPath(esp, BOOT_DIR, &e) && e.dir && FatWriteFile(esp, e.cluster, F_LOADER, loader, llen) && sync(esp);
    } else if (ok) {
        FatDelete(esp, dir, F_LOADER_OLD);
    }
    kfree(loader);
    if (!ok) {
        /* (the trying mark stays: the next start goes back to the old kernel) */
        kprintf("[UPDATE] Could not finish the update on the EFI System Partition\n");
        ksnprintf(g_notice, sizeof(g_notice), "The update to NovaOS %s could not be finished; the next restart goes back to %s.",
                  NovaVersion(), from[0] ? from : "the previous version");
        return;
    }
    FatDelete(esp, dir, F_LOADER_NEW);
    FatDelete(esp, dir, F_INFO);
    FatDelete(esp, dir, F_TRYING);                      /* last: the update is done */
    sync(esp);
    g_trial_finished = true;
    kprintf("[UPDATE] Updated NovaOS from %s to %s (the previous kernel is kept as \\EFI\\NOVA\\kernel.old)\n",
            from[0] ? from : "?", NovaVersion());
    ksnprintf(g_notice, sizeof(g_notice), "NovaOS was updated from %s to %s.", from[0] ? from : "?", NovaVersion());
    um_registry_set_sz(UPDATE_KEY, "LastUpdate", g_notice);
}

static void boot_thread(void *arg)
{
    (void)arg;
    UINT32 dir;
    FatVol *esp = esp_open(&dir);
    if (!esp) {
        if (g_boot_flags) kprintf("[UPDATE] The EFI System Partition NovaOS started from was not found\n");
        return;
    }
    UINT32 ilen = 0;
    char *info = (char *)read_file(esp, NOVA_DIR "\\" F_INFO, &ilen);
    char ver[NOVA_STAMP_VER_MAX];
    info_field(info, "version", ver, sizeof(ver));
    if (g_boot_flags & BOOT_FLAG_UPDATE_TRIAL) {
        /* the trying mark is the boot loader's; an update.txt naming another
         * version would mean a mix-up, but this kernel did start */
        finish(esp, dir, info);
    } else if (g_boot_flags & BOOT_FLAG_UPDATE_FAILED) {
        clear_staging(esp, dir, false);
        if (!has_file(esp, NOVA_DIR "\\" F_KERNEL) && has_file(esp, NOVA_DIR "\\" F_OLD))
            FatRename(esp, dir, F_OLD, F_KERNEL);         /* (the power went in the middle of finishing) */
        sync(esp);
        kprintf("[UPDATE] The update to NovaOS %s did not finish starting, so NovaOS %s started again; the update was removed\n",
                ver[0] ? ver : "?", NovaVersion());
        ksnprintf(g_notice, sizeof(g_notice), "The update to NovaOS %s did not start, so NovaOS went back to %s.",
                  ver[0] ? ver : "?", NovaVersion());
        um_registry_set_sz(UPDATE_KEY, "LastUpdate", g_notice);
    }
    kfree(info);
    esp_close(esp);
}

/* Restart an update's first start that did not make it: the trying mark
 * is still on the ESP, so the boot loader starts the previous kernel,
 * which throws the update away */
static void __attribute__((noreturn)) restart_back(void)
{
    udelay(3000000);                                    /* (the report stays on the screen for a moment) */
    AcpiReset();
}

/* The update's first start, watched until the desktop is up.  Every
 * second this thread reloads the hardware watchdog, so the chipset resets
 * the PC only when the kernel no longer runs its threads (a hang with
 * interrupts off, or a thread of the highest priority spinning); and it
 * restarts the PC itself when the start made no step forward for
 * UPDATE_STALL_SECONDS (a thread the start waits on blocked for good, the
 * desktop never coming up), as Windows rolls back an update whose first
 * start does not reach the sign-in. */
static void watch_thread(void *arg)
{
    (void)arg;
    static volatile uint32_t never;
    UINT32 seen = g_steps;
    UINT64 since = sched_ticks();
    while (!g_start_good) {
        UINT64 now = sched_ticks();
        if (g_steps != seen) {
            seen = g_steps;
            since = now;
        } else if (now - since >= UPDATE_STALL_SECONDS * 100ull) {
            kprintf("[UPDATE] The updated NovaOS %s made no progress for %u s while starting (last step: %s): "
                    "restarting to go back to the previous version\n", NovaVersion(), UPDATE_STALL_SECONDS, g_step);
            restart_back();
        }
        WatchdogReload();
        sched_sleep_until(&never, now + 100);
    }
    kprintf("[UPDATE] The updated NovaOS %s reached the desktop: its start counts as good\n", NovaVersion());
    boot_thread(NULL);                                  /* (finish: the watchdog runs on until it is done) */
    WatchdogStop();
    g_watching = false;
}

void UpdateBootWatch(void)
{
    if (!(g_boot_flags & BOOT_FLAG_UPDATE_TRIAL)) return;
    if (!WatchdogStart(UPDATE_HANG_SECONDS))
        kprintf("[UPDATE] No hardware watchdog on this PC: a hang with interrupts off waits for a reset\n");
    g_watching = true;
    if (!sched_create_thread("update watch", watch_thread, NULL, PRIO_DEVICE)) {
        g_watching = false;                             /* (finished by UpdateBootDone, as before the watch) */
        WatchdogStop();
    }
}

void UpdateBootProgress(const char *step)
{
    if (!g_watching || g_start_good) return;
    g_step = step;
    __atomic_add_fetch(&g_steps, 1, __ATOMIC_RELEASE);
    WatchdogReload();                                        /* (before interrupts are on, the steps reload it) */
}

void UpdateBootGood(void)
{
    if (g_watching) g_start_good = true;
    RecoveryStartGood();
}

void UpdateDesktopTurn(bool signed_in)
{
    static UINT64 since;
    static bool good;
    if (good || !signed_in) return;
    UINT64 now = sched_ticks();
    if (!since) {
        since = now ? now : 1;
        UpdateBootProgress("the desktop's first turn");
    } else if (now - since >= 300) {
        good = true;
        if (g_watching) g_start_good = true;            /* (the watching thread finishes the update) */
        RecoveryStartGood();                            /* (every start: the failed-start count) */
    }
}

/* The kernel stopped (printf.h).  On the update's first start, before it
 * finished, the trying mark is still on the ESP: restart, and the boot
 * loader starts the previous kernel, which throws the update away, as
 * Windows restarts after a stop error and rolls a failed update back.
 * A PC left halted on a broken update would wait for someone to press
 * reset; this one comes back on its own. */
void KeFatalStop(void)
{
    static volatile int once;
    if (!(g_boot_flags & BOOT_FLAG_UPDATE_TRIAL) || g_trial_finished || __atomic_exchange_n(&once, 1, __ATOMIC_SEQ_CST))
        return;
    kprintf("[UPDATE] The updated NovaOS %s stopped while starting: restarting to go back to the previous version\n",
            NovaVersion());
    restart_back();
}

void UpdateBootDone(void)
{
    /* (an update that was written but never marked ready is deleted by
     * the next install: nothing to do at an ordinary start) */
    if (SetupIsLive() || !g_boot_flags || g_watching) return;   /* (a watched start finishes on its thread) */
    sched_create_thread("update", boot_thread, NULL, PRIO_SERVICE);
}
