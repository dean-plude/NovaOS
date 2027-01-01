/* Setup's engine on the host (tests/tools/test_setup_install.py): the real
 * userland/programs/setuphost/ (list.c, install.c, shrink.c, all but its
 * Windows half) with the kernel's FAT, NTFS and partition code, on a disk
 * in memory.  It installs on an empty disk (drive C:'s files moved, and
 * from a RAM disk that has none), refuses the disk NovaOS runs from,
 * installs beside Windows, shrinks Windows for room and installs again
 * keeping drive C:.  Every write must be to a disk that was taken from the
 * kernel, the disk must be given back at the end, and Windows' files and
 * partitions must be as they were.  Then the disk stops taking writes at
 * points through the installation beside Windows: Windows is whole each
 * time.  QEMU's boots of the same are tests/selftest/devices/beside and
 * shrink.
 *
 *   setup_install */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../userland/programs/setuphost/install.c"
#include "../../kernel/hal/rtc.h"

#undef assert
#define assert(x) do { if (!(x)) { quiet = false; printf("line %d: %s\n", __LINE__, #x); fputs(g_log, stdout); exit(1); } } while (0)

static bool quiet = true;
static char g_log[1 << 16];                 /* what was logged since the last installation */

/* ---- The kernel's services ---- */
void *kmalloc(size_t n) { return malloc(n ? n : 1); }
void *kzalloc(size_t n) { return calloc(1, n ? n : 1); }
void kfree(void *p) { free(p); }
void HostLog(const char *line)
{
    if (strlen(g_log) + strlen(line) + 1 < sizeof(g_log)) strcat(g_log, line);
    if (!quiet) fputs(line, stdout);
}
void kprintf(const char *f, ...)
{
    char line[1024];
    va_list a;
    va_start(a, f);
    vsnprintf(line, sizeof(line), f, a);
    va_end(a);
    HostLog(line);
}
int ksnprintf(char *b, size_t n, const char *f, ...)
{
    va_list a;
    va_start(a, f);
    int r = vsnprintf(b, n, f, a);
    va_end(a);
    return r;
}
void rtc_read(RtcTime *t) { memset(t, 0, sizeof(*t)); t->day = t->month = 1; t->year = 2026; }

/* ---- The disk: memory, and what each write replaced (to go back) ---- */
typedef struct Undo { struct Undo *next; UINT64 lba; UINT32 n; UINT8 old[]; } Undo;
static UINT8 *g_data;
static UINT64 g_sectors;
static Undo *g_undo;
static bool g_keep;                         /* write g_undo */
static unsigned g_flags, g_taken;           /* SETUP_DISK_*; SETUP_TAKE* while it is setuphost.exe's */
static long g_writes, g_fail_at;            /* writes from the g_fail_at-th on fail */
static UINT64 g_adopted;

static void disk_new(UINT64 mib)
{
    free(g_data);
    g_sectors = mib << 11;
    g_data = calloc(g_sectors, 512);
    assert(g_data);
    g_flags = g_taken = 0;
    g_fail_at = -1;
    g_adopted = 0;
}
static void disk_back(void)
{
    while (g_undo) {
        Undo *u = g_undo;
        memcpy(g_data + u->lba * 512, u->old, (size_t)u->n * 512);
        g_undo = u->next;
        free(u);
    }
}
bool HostDisk(int i, SetupDiskInfo *o, bool write, void **h)
{
    (void)write;
    if (i) return false;
    memset(o, 0, sizeof(*o));
    strcpy(o->name, "nvme0n1");
    strcpy(o->model, "Test");
    o->sectors = g_sectors;
    o->flags = g_flags;
    if (h) *h = g_data;
    return true;
}
void HostClose(void *h) { (void)h; assert(!g_taken); }
bool HostRead(void *h, unsigned long long lba, unsigned n, void *buf)
{
    (void)h;
    if (lba >= g_sectors || n > g_sectors - lba) return false;
    memcpy(buf, g_data + lba * 512, (size_t)n * 512);
    return true;
}
bool HostWrite(void *h, unsigned long long lba, unsigned n, const void *buf)
{
    (void)h;
    assert(g_taken && lba < g_sectors && n <= g_sectors - lba);
    if (g_fail_at >= 0 && g_writes >= g_fail_at) return false;
    g_writes++;
    if (g_keep) {
        Undo *u = malloc(sizeof(*u) + (size_t)n * 512);
        u->lba = lba; u->n = n; u->next = g_undo;
        memcpy(u->old, g_data + lba * 512, (size_t)n * 512);
        g_undo = u;
    }
    memcpy(g_data + lba * 512, buf, (size_t)n * 512);
    return true;
}
bool HostFlush(void *h) { (void)h; return true; }
bool HostTake(void *h, unsigned how)
{
    (void)h;
    if (how == SETUP_TAKE && (g_flags & SETUP_DISK_C)) return false;
    if (how == SETUP_TAKE_ALL) g_flags &= ~SETUP_DISK_C;
    g_taken = how;
    return true;
}
bool HostAdoptC(void *h, unsigned long long lba) { (void)h; g_adopted = lba; return true; }

/* ---- The media and drive C: ---- */
#define KERNEL_SIZE (8u << 20 | 777)
#define LOADER_SIZE 80001u
#define FILE_SIZE   1000000u
#define FILES       3                       /* beside the kernel; the second is not on drive C: */
static bool g_c_saved;
static UINT8 *pattern(UINT32 seed, size_t n)
{
    UINT8 *b = malloc(n);
    UINT32 x = seed * 2654435761u + 1;
    for (size_t i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; b[i] = (UINT8)x; }
    return b;
}
bool HostMedia(SetupMedia *m)
{
    memset(m, 0, sizeof(*m));
    m->live = 1;
    m->c_saved = g_c_saved;
    m->kernel = KERNEL_SIZE;
    m->loader = LOADER_SIZE;
    m->files = FILES * FILE_SIZE;
    return true;
}
bool HostReadMedia(bool loader, void *buf, unsigned long long size)
{
    assert(size == (loader ? LOADER_SIZE : KERNEL_SIZE));
    UINT8 *b = pattern(loader ? 78 : 77, size);
    memcpy(buf, b, size);
    free(b);
    return true;
}
bool HostMediaFile(unsigned i, char *path)
{
    if (i >= FILES) return false;
    sprintf(path, "\\Windows\\Web\\Wallpaper\\Long picture name %u.jpg", i);
    return true;
}
void *HostReadFile(const char *path, unsigned *size)
{
    UINT32 i = (UINT32)(path[strlen(path) - 5] - '0');
    if (i == 1) return NULL;
    *size = FILE_SIZE;
    return pattern(100 + i, FILE_SIZE);
}
void HostFree(void *p) { free(p); }

/* ---- The firmware's variables ---- */
static struct { char name[32]; UINT8 value[1024]; unsigned size; } g_var[16];
static int g_vars;
bool HostFirmware(void) { return true; }
unsigned HostGetVariable(const char *name, void *buf, unsigned *size)
{
    for (int i = 0; i < g_vars; i++)
        if (!strcmp(g_var[i].name, name)) {
            if (*size < g_var[i].size) { *size = g_var[i].size; return 0xC0000023u; }
            *size = g_var[i].size;
            memcpy(buf, g_var[i].value, g_var[i].size);
            return 0;
        }
    return HOST_NO_VARIABLE;
}
unsigned HostSetVariable(const char *name, const void *buf, unsigned size)
{
    int i = 0;
    while (i < g_vars && strcmp(g_var[i].name, name)) i++;
    assert(i < 16 && size <= 1024);
    if (i == g_vars) g_vars++;
    strcpy(g_var[i].name, name);
    memcpy(g_var[i].value, buf, size);
    g_var[i].size = size;
    return 0;
}
void HostRandom(void *buf, unsigned n) { for (unsigned i = 0; i < n; i++) ((UINT8 *)buf)[i] = (UINT8)rand(); }
unsigned long long HostNow(void) { return ((unsigned long long)time(NULL) + 11644473600ull) * 10000000; }

/* ---- A PC with Windows: ESP, reserved, NTFS of @ntfs_mib, recovery at the end ---- */
static DiskLayout g_windows;
static void windows(UINT64 mib, UINT64 ntfs_mib)
{
    disk_new(mib);
    g_taken = SETUP_TAKE;
    Disk d;
    assert(DiskOpen(0, true, &d));
    DiskLayout *l = &g_windows;
    DiskEmptyLayout(&d.dev, DISK_GPT, l);
    HostRandom(l->guid, 16);
    UINT64 at[4] = { 1, 101, 117, mib - 302 }, len[4] = { 100, 16, ntfs_mib, 300 };
    const UINT8 *type[4] = { DISK_TYPE_ESP, DISK_TYPE_MSR, DISK_TYPE_BASIC, DISK_TYPE_RECOVERY };
    for (int i = 0; i < 4; i++) {
        DiskPart *p = &l->part[l->count++];
        memset(p, 0, sizeof(*p));
        p->lba = at[i] << 11;
        p->sectors = len[i] << 11;
        p->number = i + 1;
        memcpy(p->type, type[i], 16);
        HostRandom(p->id, 16);
    }
    assert(DiskWriteLayout(&d.dev, l));
    FatVol *f = FatFormat(&d.dev, l->part[0].lba, l->part[0].sectors, "SYSTEM");
    UINT32 dir;
    assert(f && FatMkdirPath(f, "\\EFI\\Microsoft\\Boot", &dir) && FatWriteFile(f, dir, "bootmgfw.efi", "hello", 5));
    FatUnmount(f);
    assert(NtfsFormat(&d.dev, l->part[2].lba, l->part[2].sectors, "Windows", 0x1234));
    NtfsVol *v = NtfsMount(&d.dev, l->part[2].lba);
    assert(v && NtfsEnableWrite(v));
    /* 12 files, a sixteenth of the volume each: all but two deleted, the last of them past the middle */
    size_t size = (size_t)(ntfs_mib << 16);
    for (int i = 0; i < 12; i++) {
        char name[16];
        UINT64 r;
        sprintf(name, "big%d.bin", i);
        UINT8 *b = pattern(i, size);
        assert(NtfsCreate(v, NTFS_ROOT, name, false, &r) && NtfsWriteFile(v, r, b, size));
        free(b);
    }
    for (int i = 0; i < 11; i++) {
        char name[16];
        UINT64 r;
        bool is_dir;
        if (i == 2) continue;
        sprintf(name, "big%d.bin", i);
        assert(NtfsLookup(v, NTFS_ROOT, name, &r, &is_dir) && NtfsDelete(v, NTFS_ROOT, r, name));
    }
    NtfsSync(v);
    NtfsMarkClean(v);
    NtfsUnmount(v);
    g_taken = 0;
    DiskClose(&d);
    g_vars = 0;
    static const UINT8 entry[] = { 1, 0, 0, 0, 4, 0, 'W', 0, 'i', 0, 'n', 0, 0, 0, 0x7F, 0xFF, 4, 0 };
    UINT16 order = 0;
    HostSetVariable("Boot0000", entry, sizeof(entry));
    HostSetVariable("BootOrder", &order, 2);
}

/* Windows' partitions where they were (its NTFS volume may be smaller) and
 * its files whole; how large its volume is, in MiB */
static UINT64 check_windows(void)
{
    Disk d;
    DiskLayout l;
    assert(DiskOpen(0, false, &d) && DiskReadLayout(&d.dev, &l) && l.count >= 4);
    for (int i = 0; i < 4; i++) {
        const DiskPart *a = &g_windows.part[i], *b = &l.part[i];
        assert(a->lba == b->lba && a->number == b->number && !memcmp(a->type, b->type, 16) && !memcmp(a->id, b->id, 16));
        assert(i == 2 ? b->sectors <= a->sectors : b->sectors == a->sectors);
    }
    DiskVol v;
    FatEntry e;
    assert(DiskVolMount(&d.dev, l.part[0].lba, &v) && v.vol);
    assert(FatLookupPath(v.vol, "\\EFI\\Microsoft\\Boot\\bootmgfw.efi", &e) && e.size == 5);
    DiskVolFree(&v);
    assert(DiskVolMount(&d.dev, l.part[2].lba, &v) && v.ntfs);
    for (int i = 2; i < 12; i += 9) {
        char name[16];
        UINT64 r, size;
        bool is_dir;
        sprintf(name, "big%d.bin", i);
        assert(NtfsLookup(v.ntfs, NTFS_ROOT, name, &r, &is_dir) && NtfsSize(v.ntfs, r, &size));
        assert(size == g_windows.part[2].sectors / 2048 << 16);
        UINT8 *b = malloc(size), *want = pattern(i, size);
        assert(NtfsRead(v.ntfs, r, 0, b, size) && !memcmp(b, want, size));
        free(b);
        free(want);
    }
    DiskVolFree(&v);
    DiskClose(&d);
    return l.part[2].sectors >> 11;
}

/* ---- An installation, and what it left ---- */
static SetupDisk g_found;
static void list(void)
{
    static SetupDisk disks[SETUP_MAX_DISKS];
    assert(SetupListDisks(disks, SETUP_MAX_DISKS) == 1);
    g_found = disks[0];
}
static SetupStatus install(SetupHow how)
{
    SetupQuestion q;
    SetupStatus st;
    memset(&q, 0, sizeof(q));
    q.what = SETUP_ASK_START;
    q.how = how;
    q.disk = g_found;
    g_log[0] = 0;
    if (SetupPrepare(&q)) SetupRun();
    SetupGetStatus(&st);
    assert(!g_taken && st.state != SETUP_RUNNING);
    return st;
}
static void check_nova(int esp, int parts)
{
    Disk d;
    DiskLayout l;
    DiskVol v;
    assert(DiskOpen(0, false, &d) && DiskReadLayout(&d.dev, &l) && l.count == parts);
    assert(DiskVolMount(&d.dev, l.part[esp].lba, &v) && v.vol && !strcmp(DiskVolLabel(&v), "NOVA_EFI"));
    static const struct { const char *path; UINT32 seed, size; } file[] = {
        { "\\EFI\\NOVA\\kernel.elf", 77, KERNEL_SIZE }, { "\\EFI\\BOOT\\BOOTX64.EFI", 78, LOADER_SIZE },
        { "\\EFI\\NOVA\\Files\\Windows\\Web\\Wallpaper\\Long picture name 0.jpg", 100, FILE_SIZE },
        { "\\EFI\\NOVA\\Files\\Windows\\Web\\Wallpaper\\Long picture name 2.jpg", 102, FILE_SIZE } };
    FatEntry e;
    for (int i = 0; i < 4; i++) {
        assert(FatLookupPath(v.vol, file[i].path, &e) && e.size == file[i].size);
        UINT8 *b = malloc(e.size), *want = pattern(file[i].seed, e.size);
        assert(FatRead(v.vol, &e, b) && !memcmp(b, want, e.size));
        free(b);
        free(want);
    }
    assert(!FatLookupPath(v.vol, "\\EFI\\NOVA\\Files\\Windows\\Web\\Wallpaper\\Long picture name 1.jpg", &e));
    DiskVolFree(&v);
    assert(DiskVolMount(&d.dev, l.part[esp + 1].lba, &v) && v.ntfs && !strcmp(DiskVolLabel(&v), "NOVADATA"));
    DiskVolFree(&v);
    DiskClose(&d);
}
/* The firmware starts NovaOS first, then what it started before */
static void check_boot(int entries)
{
    UINT16 order[8];
    unsigned size = sizeof(order);
    assert(!HostGetVariable("BootOrder", order, &size) && size == entries * 2u);
    assert(order[0] == entries - 1 && (entries == 1 || order[1] == 0));
}

static void check_layout(void)
{
    UINT64 esp, data, size, sectors = SetupEspSectors(189u << 20, 84u << 10, 0);
    assert(sectors == 416ull * 2048);
    assert(SetupEspSectors(1u << 20, 84u << 10, 0) == 128ull * 2048);
    /* the files beside the kernel once, not twice: 2*190 + 14 + 32 MiB, rounded up */
    assert(SetupEspSectors(189u << 20, 84u << 10, 13ull << 20) == 448ull * 2048);
    assert(SetupEspSectors(189u << 20, 84u << 10, 1) == 416ull * 2048);
    assert(setup_layout(2ull << 30 >> 9, sectors, &esp, &data, &size));
    assert(esp == 2048 && data == 2048 + sectors && data % 2048 == 0 && size % 2048 == 0);
    assert(sectors * 512 > 2ull * ((189ull << 20) + (84ull << 10)) + (32ull << 20));
    assert(data + size < (2ull << 30 >> 9) - 32);
    for (UINT64 tiny = 0; tiny < 4096; tiny++) assert(!setup_layout(tiny, sectors, &esp, &data, &size));
    assert(!setup_layout(256ull * 2048, sectors, &esp, &data, &size));
    assert(!setup_layout(480ull * 2048, sectors, &esp, &data, &size));
    assert(!setup_layout(UINT64_MAX, UINT64_MAX, &esp, &data, &size));
    /* (drive C: is NTFS: no FAT32 size limit) */
    assert(setup_layout(4ull << 32, sectors, &esp, &data, &size) && size > 1ull << 31);
    assert(SetupEspSectors(UINT32_MAX, UINT32_MAX, 0) > 2ull * UINT32_MAX / 512);
}

int main(void)
{
    SetupInit();
    check_layout();

    /* An empty disk: this session's files move there, or drive C: was saved elsewhere */
    disk_new(1200);
    list();
    assert(!strcmp(g_found.contents, "Empty") && !g_found.can_beside && !g_found.can_shrink && !g_found.can_reinstall);
    SetupStatus st = install(SETUP_ERASE);
    assert(st.state == SETUP_DONE && st.percent == 100 && st.moved_c && g_adopted);
    check_nova(0, 2);
    check_boot(1);

    /* Drive C: is saved to the disk, or runs in place from it */
    disk_new(1200);
    g_flags = SETUP_DISK_C;
    list();
    assert(install(SETUP_ERASE).state == SETUP_DONE);
    check_nova(0, 2);
    disk_new(1200);
    g_flags = SETUP_DISK_C | SETUP_DISK_C_PLACE;
    list();
    st = install(SETUP_ERASE);
    assert(st.state == SETUP_FAILED && strstr(st.error, "running from this disk"));
    for (UINT64 i = 0; i < 1 << 20; i++) assert(!g_data[i]);

    /* Beside Windows, in the free space */
    windows(2000, 600);
    list();
    assert(g_found.can_beside && !g_found.can_shrink && g_found.windows);
    st = install(SETUP_BESIDE);
    assert(st.state == SETUP_DONE);
    check_nova(4, 6);
    check_boot(2);
    assert(check_windows() == 600);

    /* Windows fills the disk: shrunk; then NovaOS again, drive C: kept */
    windows(1700, 1280);
    g_keep = true;
    list();
    assert(!g_found.can_beside && g_found.can_shrink);
    g_writes = 0;
    st = install(SETUP_SHRINK);
    assert(st.state == SETUP_DONE);
    long writes = g_writes;
    check_nova(4, 6);
    check_boot(2);
    UINT64 mib = check_windows();
    assert(mib == g_found.shrink_to >> 11 && mib < 1280);
    g_keep = false;
    Undo *undo = g_undo;
    g_undo = NULL;
    g_keep = true;
    list();
    assert(g_found.can_reinstall && !g_found.can_shrink);
    st = install(SETUP_REINSTALL);
    assert(st.state == SETUP_DONE && st.kept_c);
    check_nova(4, 6);
    check_boot(2);
    assert(check_windows() == mib);
    disk_back();
    g_undo = undo;
    disk_back();
    assert(check_windows() == 1280);

    /* The disk fails part way through that installation */
    int cuts = 0;
    for (long at = 0; at < writes; at += at < 60 ? 7 : writes / 9) {
        g_vars = 0;
        list();
        assert(g_found.can_shrink);
        g_writes = 0;
        g_fail_at = at;
        st = install(SETUP_SHRINK);
        g_fail_at = -1;
        assert(st.state == SETUP_FAILED && st.error[0]);
        check_windows();
        disk_back();
        cuts++;
    }
    printf("setup_install: %ld writes, cut at %d points, Windows whole each time\n", writes, cuts);
    return 0;
}
