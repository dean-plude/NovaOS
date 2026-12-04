/*
 * bootlog.c — bounded boot logs on installation media and opted-in installed disks
 */

#include "bootlog.h"
#include "fat.h"
#include "persist.h"
#include "setup.h"
#include "update.h"
#include "../mm/vmm.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../ke/smp.h"
#include "../ke/waitq.h"

#define LOG_PATH   "\\EFI\\NOVA\\bootlog.txt"
#define DESKTOP_TRACE_PATH "\\EFI\\NOVA\\desklog.on"
#define DISK_LOG_NAME "desktop.log"
#define DISK_LOG_PATH "\\EFI\\NOVA\\" DISK_LOG_NAME
#define EXPORTED_LOG_PATH "\\EFI\\NOVA\\ssdboot.log"
#define DISK_LOG_BYTES (1024 * 1024)
#define CHUNK      128                      /* sectors per write */

static const char FULL_NOTE[] = "\n[The boot log is full: later messages are not in this file]\n";
static const char DISK_LOG_SEED[] = "NovaOS writes its installed boot log here.\r\n";

static BlockDev     *g_dev;
static UINT64        g_lba;                 /* the file's first sector on g_dev */
static UINT32        g_bytes;               /* its size (whole sectors) */
static UINT32        g_cap;                 /* how much of the log fits, leaving room for FULL_NOTE */
static size_t        g_written;             /* log bytes already on the stick */
static bool          g_cleared;             /* the whole file was written once (the old log is gone) */
static bool          g_full;
static UINT64        g_last;                /* tick of the last write */
static volatile int  g_busy;
static UINT8        *g_buf;                 /* CHUNK sectors */
static Thread       *g_writer;
static WaitQueue     g_writer_q = WAITQ_INIT;
static WaitQueue     g_done_q = WAITQ_INIT;
static UINT32        g_flush_asked;
static UINT64        g_export_lba;          /* reserved file on diagnostic install media */

static BlockDev *log_device(void) { return __atomic_load_n(&g_dev, __ATOMIC_ACQUIRE); }
BlockDev *BootLogDevice(void) { return SetupDiskDesktopTrace() ? NULL : log_device(); }

static bool attach_file(FatVol *vol, const char *path)
{
    FatEntry e;
    if (!FatLookupPath(vol, path, &e) || e.dir || e.size < 2 * BLOCK_SECTOR) return false;
    BlockDev *d = FatDevice(vol);
    UINT64 lba;
    if (!FatContiguous(vol, &e, &lba)) {
        kprintf("[BOOTLOG] %s on %s is fragmented: the log is not written there\n", path, d->name);
        return false;
    }
    if (!(g_buf = kmalloc(CHUNK * BLOCK_SECTOR))) return false;
    g_lba = lba;
    g_bytes = e.size & ~(UINT32)(BLOCK_SECTOR - 1);
    g_cap = g_bytes - BLOCK_SECTOR;
    if (g_cap > KLOG_BOOT_SIZE) g_cap = KLOG_BOOT_SIZE;
    g_export_lba = 0;
    if (SetupInstallDiskLog() && d->removable &&
        FatLookupPath(vol, EXPORTED_LOG_PATH, &e) && !e.dir && e.size == DISK_LOG_BYTES)
        FatContiguous(vol, &e, &g_export_lba);
    __atomic_store_n(&g_dev, d, __ATOMIC_RELEASE);
    kprintf("[BOOTLOG] Writing the boot log to %s on %s (%u KB, sector %llu)\n",
            path, d->name, g_bytes >> 10, (unsigned long long)g_lba);
    return true;
}

bool BootLogSeedDisk(struct FatVol *esp, UINT32 dir)
{
    UINT8 *seed = kzalloc(DISK_LOG_BYTES);
    if (!seed) return false;
    memcpy(seed, DISK_LOG_SEED, sizeof(DISK_LOG_SEED) - 1);
    bool ok = FatWriteFile(esp, dir, DISK_LOG_NAME, seed, DISK_LOG_BYTES);
    kfree(seed);
    FatEntry e;
    UINT64 lba;
    return ok && FatLookup(esp, dir, DISK_LOG_NAME, &e) && FatContiguous(esp, &e, &lba);
}

void BootLogAttachInstalled(void)
{
    if (!SetupDiskDesktopTrace()) return;
    UINT32 dir;
    FatVol *esp = UpdateEspOpen(&dir);
    if (esp) {
        if (!FatDevice(esp)->removable && !PersistOwns(FatDevice(esp), FatStart(esp)))
            attach_file(esp, DISK_LOG_PATH);
        UpdateEspClose(esp);
    }
    if (log_device()) BootLogSync();   /* preserve the early kernel log before starting USER */
    else kprintf("[BOOTLOG] Could not attach the installed desktop log\n");
}

void BootLogAttach(BlockDev *d)
{
    bool desktop_trace = SetupUsbDesktopTrace();
    if (log_device() || (!SetupLiveFromUsb() && !desktop_trace) || !d->removable) return;
    FatVol *v[8];
    bool blank;
    int n = PersistFindVolumes(d, v, 8, &blank);
    for (int i = 0; i < n; i++) {
        FatEntry e;
        if (!log_device() && (!desktop_trace || (FatLookupPath(v[i], DESKTOP_TRACE_PATH, &e) && !e.dir)))
            attach_file(v[i], LOG_PATH);
        FatForget(v[i]);
    }
}

static void export_disk_log(void)
{
    BlockDev *target = log_device();
    if (!target || !g_export_lba) return;
    UINT8 *data = kmalloc(DISK_LOG_BYTES);
    if (!data) return;
    UINT32 dir;
    FatVol *esp = UpdateEspOpen(&dir);
    bool read = false;
    if (esp) {
        FatEntry e;
        if (!FatDevice(esp)->removable && FatLookup(esp, dir, DISK_LOG_NAME, &e) &&
            !e.dir && e.size == DISK_LOG_BYTES)
            read = FatRead(esp, &e, data) && memcmp(data, DISK_LOG_SEED, sizeof(DISK_LOG_SEED) - 1);
        UpdateEspClose(esp);
    }
    if (read) {
        const UINT32 sectors = DISK_LOG_BYTES / BLOCK_SECTOR;
        bool ok = true;
        for (UINT32 first = 0; ok && first < sectors; first += CHUNK) {
            UINT32 count = sectors - first < CHUNK ? sectors - first : CHUNK;
            ok = !target->gone && target->write(target, g_export_lba + first, count, data + first * BLOCK_SECTOR);
        }
        if (ok && target->flush) ok = target->flush(target);
        kprintf(ok ? "[BOOTLOG] Exported the installed disk log to " EXPORTED_LOG_PATH "\n" :
                     "[BOOTLOG] Could not export the installed disk log\n");
    }
    kfree(data);
}

/* Fill @count sectors from file sector @first: the log's text, then the
 * note if it is full, then blank lines */
static void fill(UINT32 first, UINT32 count, const char *text, size_t len)
{
    UINT64 at = (UINT64)first * BLOCK_SECTOR;
    for (UINT32 i = 0; i < count * BLOCK_SECTOR; i++, at++) {
        char c = '\n';
        if (at < len) c = text[at];
        else if (g_full && at < len + sizeof(FULL_NOTE) - 1) c = FULL_NOTE[at - len];
        g_buf[i] = (UINT8)c;
    }
}

/* Write file sectors [first, end) */
static bool put(UINT32 first, UINT32 end, const char *text, size_t len)
{
    while (first < end) {
        UINT32 n = end - first < CHUNK ? end - first : CHUNK;
        fill(first, n, text, len);
        if (g_dev->gone || !g_dev->write(g_dev, g_lba + first, n, g_buf)) return false;
        first += n;
    }
    return true;
}

static void write_new(void)
{
    BlockDev *d = __atomic_load_n(&g_dev, __ATOMIC_ACQUIRE);
    if (!d) return;
    if (d->gone) {                          /* (unplugged: nothing more to do) */
        __atomic_store_n(&g_dev, NULL, __ATOMIC_RELEASE);
        return;
    }
    size_t len;
    const char *text = klog_boot_text(&len);
    if (len > g_cap) len = g_cap;
    bool full = len == g_cap || len == KLOG_BOOT_SIZE;
    if (g_cleared && len == g_written && full == g_full) return;
    g_full = full;
    size_t end = len + (g_full ? sizeof(FULL_NOTE) - 1 : 0);
    UINT32 first = g_cleared ? (UINT32)(g_written / BLOCK_SECTOR) : 0;
    UINT32 last = g_cleared ? (UINT32)((end + BLOCK_SECTOR - 1) / BLOCK_SECTOR) : g_bytes / BLOCK_SECTOR;
    if (put(first, last, text, len) && (!d->flush || d->flush(d))) {
        g_written = len;
        g_cleared = true;
    }
}

static bool lock(void) { return !__atomic_exchange_n(&g_busy, 1, __ATOMIC_ACQUIRE); }
static void unlock(void) { __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE); }

static void bootlog_writer(void *arg)
{
    (void)arg;
    bkl_drop();
    export_disk_log();
    for (;;) {
        UINT32 gen = waitq_gen(&g_writer_q);
        if (__atomic_exchange_n(&g_flush_asked, 0, __ATOMIC_ACQ_REL)) {
            if (lock()) {
                write_new();
                __atomic_store_n(&g_last, sched_ticks(), __ATOMIC_RELAXED);
                unlock();
                waitq_wake(&g_done_q);
            }
            continue;
        }
        waitq_wait(&g_writer_q, gen, 360000);
    }
}

/* Schedule a write from a path diagnosing a possible stall. */
void BootLogRequest(void)
{
    if (!log_device()) return;
    __atomic_store_n(&g_flush_asked, 1, __ATOMIC_RELEASE);
    waitq_wake(&g_writer_q);
}

void BootLogPoll(void)
{
    UINT64 now = sched_ticks();
    if (!__atomic_load_n(&g_dev, __ATOMIC_ACQUIRE) ||
        now - __atomic_load_n(&g_last, __ATOMIC_RELAXED) < 100 ||
        __atomic_load_n(&g_busy, __ATOMIC_RELAXED)) return;
    __atomic_store_n(&g_last, now, __ATOMIC_RELAXED);
    if (!g_writer) g_writer = sched_create_thread("bootlog", bootlog_writer, NULL, PRIO_SERVICE);
    BootLogRequest();
}

void BootLogSync(void)
{
    if (!__atomic_load_n(&g_dev, __ATOMIC_ACQUIRE)) return;
    for (;;) {
        UINT32 gen = waitq_gen(&g_done_q);
        if (lock()) break;
        waitq_wait(&g_done_q, gen, 100);
    }
    write_new();
    __atomic_store_n(&g_last, sched_ticks(), __ATOMIC_RELAXED);
    unlock();
    waitq_wake(&g_done_q);
}

void BootLogPanic(void)
{
    if (!__atomic_load_n(&g_dev, __ATOMIC_ACQUIRE) || !lock()) return;   /* (a write was under way: leave it) */
    write_new();
    unlock();
}
