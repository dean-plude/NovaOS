/*
 * install.c — installing NovaOS on a disk (host.h)
 *
 * The installation files are the bootloader (\EFI\BOOT\BOOTX64.EFI), the
 * kernel (\EFI\NOVA\kernel.elf, which carries the programs and DLLs) and
 * the files beside it (\EFI\NOVA\Files: wallpapers, icon sets, pictures;
 * kernel/fs/bootfiles.h), which are copied from drive C:.
 * Booted from the installation disc, the kernel has them in memory; on an
 * installed system they are read from the disk NovaOS booted from.
 * Installing erases the chosen disk and gives it a GPT with two partitions:
 *
 *   1. EFI System Partition, FAT32 "NOVA_EFI", at least 128 MiB: boot files and a staged update
 *   2. Basic data, NTFS "NOVADATA", the rest: drive C:, with its files' security descriptors
 *
 * The firmware finds \EFI\BOOT\BOOTX64.EFI on the ESP by itself, so no
 * boot entry needs to be written.
 *
 * Or, beside the systems already on a GPT disk (Windows), the same two
 * partitions go into the disk's largest free space and every partition
 * already there is left as it is: NovaOS gets an ESP of its own rather
 * than writing into Windows' (docs/design/installer.md).  When the free
 * space is too small, Windows' NTFS volume is shrunk first to make room
 * (shrink.c).  On a disk NovaOS is already on, a reinstall formats only
 * its ESP again and keeps NOVADATA (drive C:, C:\Users).
 *
 * The disk is taken first (HostTake): its drives go, so nothing else
 * writes it meanwhile, and they come back at the end, or when this
 * program ends whatever the reason.
 */
#include "engine.h"

static volatile SetupStatus g_status;
static Disk      g_disk;                  /* what is being installed on, open for writing */
static SetupHow  g_how;
static bool      g_beside;                /* in the free space, keeping the disk's partitions */

void SetupGetStatus(SetupStatus *out)
{
    memcpy(out, (const void *)&g_status, sizeof(*out));
}

static void step(int percent, const char *text)
{
    g_status.percent = percent;
    strncpy((char *)g_status.step, text, sizeof(g_status.step) - 1);
    kprintf("[SETUP] %d%% %s\n", percent, text);
}

static void failed(const char *why)
{
    strncpy((char *)g_status.error, why, sizeof(g_status.error) - 1);
    kprintf("[SETUP] Failed: %s\n", why);
    g_status.state = SETUP_FAILED;
}

/* The installation files, in memory: from the kernel, or read from the FAT
 * volume NovaOS booted from */
typedef struct { UINT8 *kernel, *loader; UINT32 ksize, lsize; UINT64 files; bool c_saved; } Media;

static void free_media(Media *m)
{
    kfree(m->kernel);
    kfree(m->loader);
    m->kernel = m->loader = NULL;
}

static bool load_media(Media *m)
{
    SetupMedia i;
    memset(m, 0, sizeof(*m));
    if (!HostMedia(&i)) return false;
    m->files = i.files;
    m->c_saved = i.c_saved != 0;
    if (i.kernel) {
        m->ksize = (UINT32)i.kernel;
        m->lsize = (UINT32)i.loader;
        m->kernel = kmalloc(m->ksize);
        m->loader = kmalloc(m->lsize);
        return m->kernel && m->loader && HostReadMedia(false, m->kernel, m->ksize) && HostReadMedia(true, m->loader, m->lsize);
    }
    Disk disk;
    bool found = false;
    for (int n = 0; !found && DiskOpen(n, false, &disk); n++) {
        FatVol *v[8];
        bool blank;
        int nv = DiskFatVolumes(&disk.dev, v, 8, &blank);
        for (int k = 0; k < nv; k++) {
            FatEntry ke, le;
            if (!found && FatLookupPath(v[k], "\\EFI\\NOVA\\kernel.elf", &ke) && !ke.dir &&
                FatLookupPath(v[k], "\\EFI\\BOOT\\BOOTX64.EFI", &le) && !le.dir) {
                free_media(m);
                m->kernel = kmalloc(ke.size + 1);
                m->loader = kmalloc(le.size + 1);
                if (m->kernel && m->loader && FatRead(v[k], &ke, m->kernel) && FatRead(v[k], &le, m->loader)) {
                    m->ksize = ke.size;
                    m->lsize = le.size;
                    found = true;
                }
            }
            FatUnmount(v[k]);
        }
        DiskClose(&disk);
    }
    return found;
}

/* A random (version 4) GUID in its on-disk byte order */
static void random_guid(UINT8 g[16])
{
    HostRandom(g, 16);
    g[7] = (UINT8)((g[7] & 0x0F) | 0x40);
    g[8] = (UINT8)((g[8] & 0x3F) | 0x80);
}

/* NovaOS's two partitions into @l, in its first unused entries: the ESP's
 * number, or 0 if there is no room for them */
static UINT32 add_partitions(DiskLayout *l, UINT64 esp_lba, UINT64 esp_sectors, UINT64 data_lba, UINT64 data_sectors)
{
    UINT32 nums[2] = { 0, 0 };
    for (UINT32 num = 1, k = 0; num <= l->max && k < 2; num++) {
        bool used = false;
        for (int i = 0; i < l->count && !used; i++) used = l->part[i].number == num;
        if (!used) nums[k++] = num;
    }
    if (!nums[1] || l->count + 2 > DISK_MAX_PARTS) return 0;
    const UINT8 *types[2] = { DISK_TYPE_ESP, DISK_TYPE_BASIC };
    const char *names[2] = { "EFI System Partition", "NovaOS" };
    UINT64 at[2] = { esp_lba, data_lba }, len[2] = { esp_sectors, data_sectors };
    for (int k = 0; k < 2; k++) {
        DiskPart *p = &l->part[l->count++];
        memset(p, 0, sizeof(*p));
        p->lba = at[k];
        p->sectors = len[k];
        p->number = nums[k];
        memcpy(p->type, types[k], 16);
        random_guid(p->id);
        for (int i = 0; names[k][i]; i++) p->name[i] = (UINT16)names[k][i];
    }
    return nums[0];
}

/* Where the two partitions go on a disk of @sectors that is erased (the
 * GPT and its backup take 34 and 33 sectors); false if it is too small */
static bool setup_layout(UINT64 sectors, UINT64 esp_sectors,
                         UINT64 *esp_lba, UINT64 *data_lba, UINT64 *data_sectors)
{
    if (sectors < 4096 || esp_sectors > sectors - 2048) return false;
    *esp_lba = 2048;
    *data_lba = *esp_lba + esp_sectors;
    UINT64 end = (sectors - 1 - 32) & ~2047ull;
    if (end <= *data_lba || end - *data_lba <= 131072) return false;
    *data_sectors = end - *data_lba;
    return true;
}

/* Beside the systems on @d: NovaOS's ESP and data partition in its largest
 * free space, added to its GPT in the first unused entries; every
 * partition already there keeps its entry, place and GUIDs.  Nothing is
 * written here: *@l is the new table. */
static bool beside_layout(BlockDev *d, DiskLayout *l, UINT64 esp_sectors,
                          UINT64 *esp_lba, UINT64 *data_lba, UINT64 *data_sectors)
{
    SetupDisk s;
    memset(&s, 0, sizeof(s));
    if (!DiskReadLayout(d, l) || l->style != DISK_GPT) return false;
    MapDisk(&s, d, l);
    if (s.free_sectors < esp_sectors + 512 * MIB_SECTORS) return false;    /* (drive C: gets 512 MiB at least) */
    *esp_lba = s.free_lba;
    *data_lba = s.free_lba + esp_sectors;
    *data_sectors = s.free_lba + s.free_sectors - *data_lba;
    return add_partitions(l, *esp_lba, esp_sectors, *data_lba, *data_sectors) && DiskCheckLayout(d, l);
}

/* Zero the start of each partition's area, so that no stale volume is found
 * there, and with @tables what may be left of the old partition tables */
static bool clear_starts(BlockDev *d, UINT64 esp_lba, UINT64 data_lba, bool tables)
{
    UINT8 *z = kzalloc(64 * BLOCK_SECTOR);
    if (!z) return false;
    bool ok = (!tables || (d->write(d, 0, 64, z) && d->write(d, d->sectors - 64, 64, z))) &&
              d->write(d, esp_lba, 64, z) && d->write(d, data_lba, 64, z);
    kfree(z);
    return ok;
}

/* The files beside the kernel (kernel/fs/bootfiles.h), from drive C:, to
 * \EFI\NOVA\Files on the new ESP */
#define FILES_DIR "\\EFI\\NOVA\\Files"

static bool copy_files(FatVol *esp)
{
    char path[260];
    for (unsigned int i = 0; HostMediaFile(i, path); i++) {
        char dir[sizeof(path) + 16];
        ksnprintf(dir, sizeof(dir), "%s%s", FILES_DIR, path);
        char *slash = strrchr(dir, '\\');
        unsigned int len;
        void *data = HostReadFile(path, &len);
        if (!data) continue;                    /* (deleted since boot: not copied) */
        *slash = '\0';
        UINT32 d;
        bool ok = FatMkdirPath(esp, dir, &d) && FatWriteFile(esp, d, slash + 1, data, len);
        HostFree(data);
        if (!ok) return false;
    }
    return true;
}

/* The file @path on @v reads back as the @len bytes of @want */
static bool same_file(FatVol *v, const char *path, const UINT8 *want, UINT32 len)
{
    enum { PIECE = 1 << 20 };
    FatEntry e;
    UINT64 lba;
    if (!FatLookupPath(v, path, &e) || e.size != len) return false;
    bool whole = !FatContiguous(v, &e, &lba);       /* (on a new volume its clusters follow one another) */
    UINT8 *b = kmalloc(whole ? len + 1 : PIECE);
    bool ok = b != NULL;
    if (whole) ok = ok && FatRead(v, &e, b) && !memcmp(b, want, len);
    else for (UINT32 at = 0; ok && at < len; at += PIECE) {
        UINT32 n = len - at < PIECE ? len - at : PIECE;
        BlockDev *d = FatDevice(v);
        ok = d->read(d, lba + at / BLOCK_SECTOR, (n + BLOCK_SECTOR - 1) / BLOCK_SECTOR, b) && !memcmp(b, want + at, n);
    }
    kfree(b);
    return ok;
}

/* ---------------------------------------------------------------------------
 * The firmware's boot entry.  As Windows Setup adds "Windows Boot Manager",
 * Setup adds "NovaOS" for \EFI\BOOT\BOOTX64.EFI on the new ESP and puts it
 * first in BootOrder, keeping every other entry ("Windows Boot Manager"
 * second), so the PC starts NovaOS, whose boot menu offers Windows.  The
 * path is the short form UEFI firmware expands itself (UEFI 2.10, 3.1.2):
 * the partition by its GPT entry, place and unique GUID, then the file.
 * Not fatal: without it the boot loader adds the entry on NovaOS's first
 * start, once it is started from the firmware's boot menu.
 * ------------------------------------------------------------------------- */
#define LOAD_OPTION_ACTIVE 1u

static UINT32 boot_option(UINT8 *o, UINT32 num, UINT64 lba, UINT64 sectors, const UINT8 id[16])
{
    static const char desc[] = "NovaOS", file[] = "\\EFI\\BOOT\\BOOTX64.EFI";
    UINT32 n = 6;
    UINT32 attrs = LOAD_OPTION_ACTIVE;
    memcpy(o, &attrs, 4);
    for (int i = 0; i <= (int)sizeof(desc) - 1; i++, n += 2) { o[n] = (UINT8)desc[i]; o[n + 1] = 0; }
    UINT32 path = n;
    UINT8 *hd = o + n;                                  /* HARDDRIVE_DEVICE_PATH */
    hd[0] = 4; hd[1] = 1; hd[2] = 42; hd[3] = 0;
    memcpy(hd + 4, &num, 4);
    memcpy(hd + 8, &lba, 8);
    memcpy(hd + 16, &sectors, 8);
    memcpy(hd + 24, id, 16);
    hd[40] = 2;                                         /* GPT */
    hd[41] = 2;                                         /* a GUID signature */
    n += 42;
    UINT8 *fp = o + n;                                  /* FILEPATH_DEVICE_PATH */
    UINT16 flen = (UINT16)(4 + 2 * sizeof(file));
    fp[0] = 4; fp[1] = 4; memcpy(fp + 2, &flen, 2);
    for (int i = 0; i < (int)sizeof(file); i++) { fp[4 + 2 * i] = (UINT8)file[i]; fp[5 + 2 * i] = 0; }
    n += flen;
    o[n] = 0x7F; o[n + 1] = 0xFF; o[n + 2] = 4; o[n + 3] = 0;   /* the end */
    n += 4;
    UINT16 plen = (UINT16)(n - path);
    memcpy(o + 4, &plen, 2);
    return n;
}

/* An entry's HARDDRIVE node, or NULL */
static const UINT8 *option_hd(const UINT8 *o, UINT64 len)
{
    if (len < 6) return NULL;
    UINT16 plen;
    memcpy(&plen, o + 4, 2);
    UINT64 at = 6;
    while (at + 1 < len && (o[at] | o[at + 1])) at += 2;      /* past the description */
    at += 2;
    for (UINT64 end = at + plen; at + 4 <= end && end <= len; ) {
        UINT16 nl;
        memcpy(&nl, o + at + 2, 2);
        if (nl < 4 || o[at] == 0x7F) break;
        if (o[at] == 4 && o[at + 1] == 1 && nl == 42 && at + 42 <= end) return o + at;
        at += nl;
    }
    return NULL;
}

static void add_boot_entry(BlockDev *d, UINT32 num, UINT64 lba, UINT64 sectors, const UINT8 id[16])
{
    static UINT8 opt[256], cur[1024];
    static UINT16 order[512];
    if (!HostFirmware()) {
        kprintf("[SETUP] No firmware variable services: NovaOS adds its boot entry on its first start\n");
        return;
    }
    memset(opt, 0, sizeof(opt));
    UINT32 len = boot_option(opt, num, lba, sectors, id);

    /* The entry for this partition already there (a reinstall), else the
     * first free Boot#### */
    int use = -1, free_num = -1;
    for (int n = 0; n < 0x100 && use < 0; n++) {
        char a[16];
        ksnprintf(a, sizeof(a), "Boot%04X", n);
        unsigned int sz = sizeof(cur), st = HostGetVariable(a, cur, &sz);
        if (st == HOST_NO_VARIABLE) { if (free_num < 0) free_num = n; continue; }
        const UINT8 *hd = st == 0 ? option_hd(cur, sz) : NULL;
        if (hd && !memcmp(hd + 24, id, 16)) use = n;
    }
    if (use < 0) use = free_num;
    char entry[16];
    ksnprintf(entry, sizeof(entry), "Boot%04X", use);
    unsigned int st = use < 0 ? HOST_NO_VARIABLE : HostSetVariable(entry, opt, len);
    if (st) {
        kprintf("[SETUP] Could not add the firmware boot entry (status %x): NovaOS adds it on its first start\n", st);
        return;
    }

    /* First in BootOrder, every other entry kept after it */
    unsigned int osz = 511 * sizeof(UINT16);
    if (HostGetVariable("BootOrder", order + 1, &osz)) osz = 0;
    UINT32 k = 1;
    for (UINT32 i = 1; i <= osz / 2; i++)
        if (order[i] != use) order[k++] = order[i];
    order[0] = (UINT16)use;
    st = HostSetVariable("BootOrder", order, k * sizeof(UINT16));

    /* Read it back, and say what comes next (Windows' entry, on a PC) */
    unsigned int back = 511 * sizeof(UINT16);
    bool first = !st && !HostGetVariable("BootOrder", order, &back) && back >= 2 && order[0] == use;
    char next[64] = "";
    if (first && back >= 4) {
        char a[16];
        ksnprintf(a, sizeof(a), "Boot%04X", order[1]);
        unsigned int sz = sizeof(cur);
        if (!HostGetVariable(a, cur, &sz) && sz > 8) {
            int j = 0;
            for (unsigned int i = 6; i + 1 < sz && (cur[i] | cur[i + 1]) && j < 40; i += 2)
                next[j++] = cur[i + 1] || cur[i] < 0x20 ? '?' : (char)cur[i];
            next[j] = 0;
        }
    }
    if (first)
        kprintf("[SETUP] Added the firmware boot entry %s \"NovaOS\" for %s, first in BootOrder%s%s%s\n",
                entry, d->name, next[0] ? " (then \"" : "", next, next[0] ? "\")" : "");
    else
        kprintf("[SETUP] Added the firmware boot entry %s \"NovaOS\" for %s, but could not put it first in BootOrder\n",
                entry, d->name);
}

/* Shrink the NTFS volume ShrinkPlan picks, then its partition, so the
 * free space after it takes NovaOS (SETUP_SHRINK).  Windows' volumes on
 * the disk are detached first.  Nothing but that volume and its GPT entry
 * is written. */
static bool make_room(BlockDev *d)
{
    SetupDisk s;
    memset(&s, 0, sizeof(s));
    DiskLayout *l = kmalloc(sizeof(DiskLayout));
    if (!l || !DiskReadLayout(d, l) || l->style != DISK_GPT) {
        kfree(l);
        failed("The disk's partition table could not be read.");
        return false;
    }
    ShrinkPlan(&s, d, l);
    if (!s.can_shrink) {
        kfree(l);
        failed(s.shrink_why[0] ? s.shrink_why : "No volume on the disk can be shrunk to make room for NovaOS.");
        return false;
    }
    step(4, "Making room: shrinking Windows' volume (files past its new end are moved)");
    NtfsVol *v = NtfsMount(d, s.shrink_lba);
    const char *why = "it could not be opened";
    bool ok = v && NtfsEnableWrite(v);
    if (v && !ok) why = "Windows did not leave it closed cleanly (turn off Fast Startup, shut down fully)";
    ok = ok && NtfsShrink(v, s.shrink_to * BLOCK_SECTOR, &why);
    if (v) NtfsUnmount(v);
    if (ok) {
        for (int k = 0; k < l->count; k++)
            if (l->part[k].lba == s.shrink_lba) l->part[k].sectors = s.shrink_to;
        ok = DiskWriteLayout(d, l);
        if (!ok) why = "the partition table could not be written";
        if (d->flush) d->flush(d);
    }
    kfree(l);
    if (!ok) {
        char msg[128];
        ksnprintf(msg, sizeof(msg), "Windows' volume could not be shrunk: %s.", why);
        failed(msg);
        return false;
    }
    kprintf("[SETUP] Shrank the NTFS volume at %u MiB on %s from %u MiB to %u MiB to make room for NovaOS\n",
            (unsigned)(s.shrink_lba >> 11), d->name, (unsigned)(s.shrink_from >> 11), (unsigned)(s.shrink_to >> 11));
    return true;
}

/* Reinstalling (SETUP_REINSTALL): NovaOS's ESP (NOVA_EFI) and data
 * partition (NOVADATA) on @d; nothing is written */
static bool reinstall_layout(BlockDev *d, UINT64 *esp_lba, UINT64 *esp_sec, UINT32 *esp_num, UINT8 esp_id[16],
                             UINT64 *data_lba, UINT64 *data_sec)
{
    DiskLayout *l = kmalloc(sizeof(DiskLayout));
    bool esp = false, data = false;
    if (l && DiskReadLayout(d, l) && l->style == DISK_GPT)
        for (int i = 0; i < l->count; i++) {
            const DiskPart *p = &l->part[i];
            char label[40] = "";
            DiskVol v;
            if (DiskVolMount(d, p->lba, &v)) { ksnprintf(label, sizeof(label), "%s", DiskVolLabel(&v)); DiskVolFree(&v); }
            if (!esp && DiskIsEsp(l, p) && !strcmp(label, "NOVA_EFI")) {
                *esp_lba = p->lba; *esp_sec = p->sectors; *esp_num = p->number;
                memcpy(esp_id, p->id, 16);
                esp = true;
            } else if (!data && !strcmp(label, "NOVADATA")) {
                *data_lba = p->lba; *data_sec = p->sectors;
                data = true;
            }
        }
    kfree(l);
    return esp && data;
}

/* The whole of it; false with why in the status */
static bool run(Media *m, bool *taken)
{
    BlockDev *d = &g_disk.dev;
    step(2, "Getting the installation files ready");
    if (!load_media(m)) {
        failed("The installation files were not found (boot from the NovaOS disc).");
        return false;
    }

    UINT64 esp_lba = 0, esp_sec = SetupEspSectors(m->ksize, m->lsize, m->files), data_lba = 0, data_sec = 0;
    UINT8 esp_id[16];
    UINT32 esp_num = 1;                                          /* (the ESP's GPT entry, for its boot entry) */
    static DiskLayout layout;
    bool keep = g_how == SETUP_REINSTALL;                        /* (drive C:'s partition as it is) */
    /* C: may be saved on this very disk: that stops before it is erased */
    bool c_here = (g_disk.info.flags & SETUP_DISK_C) && !keep;
    static const char in_use[] = "The disk is in use by NovaOS, or could not be written.";
    if (c_here && (g_disk.info.flags & SETUP_DISK_C_PLACE)) {    /* (the running system's own C:, docs/design/disk-c.md) */
        failed("NovaOS is running from this disk. Start from the installation media to install on it again.");
        return false;
    }
    if (g_how == SETUP_SHRINK) {
        if (!(*taken = HostTake(d->ctx, SETUP_TAKE))) { failed(in_use); return false; }
        if (!make_room(d)) return false;
    }
    if (keep) {
        UINT64 need = esp_sec;
        if (!reinstall_layout(d, &esp_lba, &esp_sec, &esp_num, esp_id, &data_lba, &data_sec)) {
            failed("NovaOS's partitions (NOVA_EFI and NOVADATA) were not found on the disk.");
            return false;
        }
        if (esp_sec < need) {
            failed("NovaOS's EFI System Partition on the disk is too small for this version: erase the disk instead.");
            return false;
        }
        FatVol *fat_c = FatMount(d, data_lba);                   /* (an older NovaOS's FAT32 drive C: is not kept) */
        if (fat_c) {
            FatUnmount(fat_c);
            failed("Drive C: on this disk is FAT32 (an older NovaOS); it is NTFS now. Copy your files off, then erase the disk.");
            return false;
        }
        kprintf("[SETUP] Reinstalling NovaOS on %s: EFI System Partition at %u MiB (%u MiB) formatted again, "
                "NOVADATA at %u MiB (%u MiB) kept\n", d->name, (unsigned)(esp_lba >> 11), (unsigned)(esp_sec >> 11),
                (unsigned)(data_lba >> 11), (unsigned)(data_sec >> 11));
    } else {
        if (g_beside) {
            if (!beside_layout(d, &layout, esp_sec, &esp_lba, &data_lba, &data_sec)) {
                failed("There is not enough free space on the disk for NovaOS beside what is on it.");
                return false;
            }
            kprintf("[SETUP] Beside the %d partition%s on %s: EFI System Partition at %u MiB (%u MiB), "
                    "NovaOS at %u MiB (%u MiB)\n", layout.count - 2, layout.count == 3 ? "" : "s", d->name,
                    (unsigned)(esp_lba >> 11), (unsigned)(esp_sec >> 11), (unsigned)(data_lba >> 11), (unsigned)(data_sec >> 11));
        } else {
            DiskEmptyLayout(d, DISK_GPT, &layout);
            random_guid(layout.guid);
            if (!setup_layout(d->sectors, esp_sec, &esp_lba, &data_lba, &data_sec) ||
                !add_partitions(&layout, esp_lba, esp_sec, data_lba, data_sec) || !DiskCheckLayout(d, &layout)) {
                failed("The disk is too small for NovaOS and a staged update.");
                return false;
            }
        }
        esp_num = layout.part[layout.count - 2].number;
        memcpy(esp_id, layout.part[layout.count - 2].id, 16);
    }

    if (c_here) step(6, "Saving this session's files for the move");
    if (!*taken && !(*taken = HostTake(d->ctx, c_here ? SETUP_TAKE_ALL : SETUP_TAKE))) { failed(in_use); return false; }
    step(10, keep ? "Keeping the disk's partitions as they are" : "Creating partitions");
    /* (beside other systems, only the new partitions' first sectors are cleared) */
    if (!keep && !(clear_starts(d, esp_lba, data_lba, !g_beside) && DiskWriteLayout(d, &layout))) {
        failed("Could not write the partition table (a disk error, or the disk is too small).");
        return false;
    }

    step(18, keep ? "Formatting NovaOS's EFI System Partition again" : "Formatting the EFI System Partition");
    FatVol *esp = FatFormat(d, esp_lba, esp_sec, "NOVA_EFI");
    if (!esp) { failed("Could not format the EFI System Partition."); return false; }
    const char *why = NULL;
    UINT32 dir;
    step(26, "Copying the boot loader");
    if (!FatMkdirPath(esp, "\\EFI\\BOOT", &dir) || !FatWriteFile(esp, dir, "BOOTX64.EFI", m->loader, m->lsize))
        why = "Could not copy the boot loader.";
    if (!why) {
        step(34, "Copying NovaOS (the kernel and its programs)");
        if (!FatMkdirPath(esp, "\\EFI\\NOVA", &dir) || !FatWriteFile(esp, dir, "kernel.elf", m->kernel, m->ksize))
            why = "Could not copy the NovaOS system files (is the disk big enough?).";
    }
    if (!why) {
        step(52, "Copying the wallpapers, icons and pictures");
        if (!copy_files(esp)) why = "Could not copy the wallpapers, icons and pictures (is the disk big enough?).";
    }
    if (!why) {
        step(70, "Checking the copied files");
        if (!FatSync(esp) || !same_file(esp, "\\EFI\\NOVA\\kernel.elf", m->kernel, m->ksize))
            why = "The copied system files did not read back correctly.";
    }
    FatUnmount(esp);
    if (why) { failed(why); return false; }

    if (keep) {
        step(80, "Keeping drive C: (NOVADATA) and your files as they are");
        g_status.kept_c = true;
    } else {                          /* (drive C: is NTFS: the installed system mounts it in place, docs/design/disk-c.md) */
        UINT64 serial;
        HostRandom(&serial, sizeof(serial));
        step(80, "Formatting the data partition for drive C: (NTFS)");
        if (!NtfsFormat(d, data_lba, data_sec, "NOVADATA", serial)) { failed("Could not format the data partition."); return false; }
    }
    if (d->flush) d->flush(d);

    /* This session's files go to the new disk when C: has nowhere else to
     * be saved; a C: kept on another disk stays there */
    if (!keep && (c_here || !m->c_saved)) {
        step(88, "Copying your files to the new disk");
        g_status.moved_c = HostAdoptC(d->ctx, data_lba);
        if (d->flush) d->flush(d);
    }
    HostTake(d->ctx, SETUP_GIVE);                                /* (the other systems' volumes again) */
    *taken = false;
    step(95, "Adding NovaOS to the firmware's boot menu");
    add_boot_entry(d, esp_num, esp_lba, esp_sec, esp_id);
    return true;
}

void SetupRun(void)
{
    Media m;
    bool taken = false;
    bool ok = run(&m, &taken);
    free_media(&m);
    if (taken) HostTake(g_disk.dev.ctx, SETUP_GIVE);
    DiskClose(&g_disk);
    if (!ok) return;
    step(100, "NovaOS is installed");
    g_status.state = SETUP_DONE;
}

bool SetupPrepare(const SetupQuestion *q)
{
    static const char *const what[] = { "on", "beside the other systems on", "beside the other systems, making room, on",
                                        "again, keeping drive C:, on" };
    const SetupDisk *disk = &q->disk;
    if (g_status.state == SETUP_RUNNING || (unsigned)q->how > SETUP_REINSTALL) return false;
    memset((void *)&g_status, 0, sizeof(g_status));
    /* (the disk that was shown, not another that took its name since) */
    bool found = false;
    for (int i = 0; !found && DiskOpen(i, true, &g_disk); i++) {
        const BlockDev *d = &g_disk.dev;
        found = !strncmp(d->name, disk->name, sizeof(d->name)) && !strncmp(d->model, disk->model, sizeof(d->model)) &&
                d->sectors * BLOCK_SECTOR == disk->bytes;
        if (!found) DiskClose(&g_disk);
    }
    if (!found) { failed("That disk is no longer there."); return false; }
    const BlockDev *d = &g_disk.dev;
    ksnprintf((char *)g_status.disk, sizeof(g_status.disk), "%s (%s)", d->name, d->model[0] ? d->model : "disk");
    g_how = q->how;
    g_beside = g_how == SETUP_BESIDE || g_how == SETUP_SHRINK;
    g_status.state = SETUP_RUNNING;
    kprintf("[SETUP] Installing NovaOS %s %s (%s, %u MiB), drive C: on %s\n", what[g_how],
            d->name, d->model, (unsigned)(d->sectors >> 11), g_how == SETUP_REINSTALL ? "NOVADATA, kept" : "NTFS");
    return true;
}
