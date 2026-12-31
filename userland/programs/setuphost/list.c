/*
 * list.c — the disks NovaOS could be installed on, and how (host.h)
 */
#include "engine.h"

/* ---------------------------------------------------------------------------
 * A disk, as the file system code wants it
 * ------------------------------------------------------------------------- */
static bool dev_read(BlockDev *d, UINT64 lba, UINT32 n, void *buf)        { return HostRead(d->ctx, lba, n, buf); }
static bool dev_write(BlockDev *d, UINT64 lba, UINT32 n, const void *buf) { return HostWrite(d->ctx, lba, n, buf); }
static bool dev_flush(BlockDev *d)                                        { return HostFlush(d->ctx); }

bool DiskOpen(int i, bool write, Disk *d)
{
    memset(d, 0, sizeof(*d));
    if (!HostDisk(i, &d->info, write, &d->dev.ctx)) return false;
    memcpy(d->dev.name, d->info.name, sizeof(d->dev.name));
    memcpy(d->dev.model, d->info.model, sizeof(d->dev.model));
    d->dev.sectors = d->info.sectors;
    d->dev.removable = (d->info.flags & SETUP_DISK_REMOVABLE) != 0;
    d->dev.read = dev_read;
    d->dev.write = dev_write;
    d->dev.flush = dev_flush;
    return true;
}

void DiskClose(Disk *d) { HostClose(d->dev.ctx); }

static UINT64 now(void) { return HostNow(); }
void SetupInit(void) { NtfsSetClock(now); }

/* ---------------------------------------------------------------------------
 * What is on them
 * ------------------------------------------------------------------------- */
/* What Setup calls partition @p: its volume's label and file system, or
 * its kind ("Windows (NTFS)", "SYSTEM (EFI System)", "Microsoft reserved") */
static void part_name(BlockDev *d, const DiskLayout *l, const DiskPart *p, char *out, int cap)
{
    DiskVol v;
    const char *fs = NULL;
    char label[64] = "";
    if (DiskVolMount(d, p->lba, &v)) {
        fs = v.ntfs ? "NTFS" : FatType(v.vol) == 32 ? "FAT32" : "FAT16";
        ksnprintf(label, sizeof(label), "%s", DiskVolLabel(&v));
        DiskVolFree(&v);
    } else {
        UINT8 s[BLOCK_SECTOR];
        if (d->read(d, p->lba, 1, s) && !memcmp(s + 3, "EXFAT   ", 8)) fs = "exFAT";
    }
    const char *kind = DiskIsEsp(l, p) ? "EFI System"
                     : l->style == DISK_GPT && !memcmp(p->type, DISK_TYPE_MSR, 16) ? "Microsoft reserved"
                     : l->style == DISK_GPT && !memcmp(p->type, DISK_TYPE_RECOVERY, 16) ? "Windows recovery"
                     : fs;
    if (label[0])  ksnprintf(out, (size_t)cap, "%s (%s)", label, kind ? kind : "unknown");
    else if (kind) ksnprintf(out, (size_t)cap, "%s", kind);
    else           ksnprintf(out, (size_t)cap, "Partition %u", p->number);
}

/* @l's partitions and free spaces in disk order into @s, and its largest
 * free space (whole MiB) */
void MapDisk(SetupDisk *s, BlockDev *d, const DiskLayout *l)
{
    int order[DISK_MAX_PARTS], n = 0;
    for (int i = 0; i < l->count; i++) {                  /* (sorted by where they start) */
        int k = n++;
        while (k > 0 && l->part[order[k - 1]].lba > l->part[i].lba) { order[k] = order[k - 1]; k--; }
        order[k] = i;
    }
    UINT64 at = align_up(l->first);
    for (int i = 0; i <= n; i++) {
        const DiskPart *p = i < n ? &l->part[order[i]] : NULL;
        UINT64 end = p ? align_down(p->lba) : align_down(l->last + 1);
        if (end > at && end - at >= 16 * MIB_SECTORS) {   /* free space worth showing */
            if (end - at > s->free_sectors) { s->free_lba = at; s->free_sectors = end - at; }
            if (s->nparts < SETUP_MAX_PARTS) {
                SetupPart *f = &s->parts[s->nparts++];
                f->lba = at; f->sectors = end - at; f->free = true;
                ksnprintf(f->name, sizeof(f->name), "Free space");
            }
        }
        if (!p) break;
        if (s->nparts < SETUP_MAX_PARTS) {
            SetupPart *q = &s->parts[s->nparts++];
            q->lba = p->lba; q->sectors = p->sectors;
            part_name(d, l, p, q->name, sizeof(q->name));
        }
        if (align_up(p->lba + p->sectors) > at) at = align_up(p->lba + p->sectors);
    }
}

/* Reserve the installed payload and a complete staged update, the files
 * beside the kernel, plus FAT metadata/configuration. Match the
 * installation image's 32 MiB rounding. */
UINT64 SetupEspSectors(UINT64 kernel_size, UINT64 loader_size, UINT64 files_size)
{
    UINT64 payload_mb = (kernel_size + loader_size + 1048575) >> 20;
    UINT64 files_mb = (files_size + 1048575) >> 20;       /* \EFI\NOVA\Files: not staged twice */
    UINT64 mb = ((2 * payload_mb + files_mb + 32 + 31) / 32) * 32;
    if (mb < 128) mb = 128;
    return mb * 2048;
}

/* The free space NovaOS needs beside other systems: its ESP (the system
 * twice, for a staged update, and the boot files) and 512 MiB for drive C: */
unsigned long long SetupBesideBytes(void)
{
    SetupMedia m;
    if (!HostMedia(&m)) return 0;
    /* (installed, not live: the system's size as the disc's, about 256 MiB) */
    UINT64 k = m.kernel ? m.kernel : 256ull << 20, l = m.kernel ? m.loader : 1ull << 20;
    return (SetupEspSectors(k, l, m.files) + 512 * MIB_SECTORS) * BLOCK_SECTOR;
}

/* Room for NovaOS by shrinking an NTFS volume (Windows' C:), when the free
 * space is too small: NovaOS gets half the volume's free space (at least
 * what it needs, at most 64 GiB, less if the volume can't give that much),
 * taken from its end, so the free space after it grows; of the NTFS
 * volumes on the disk, the one that leaves the most room.  Read-only. */
#define SHRINK_MAX_SECTORS ((64ull << 30) / BLOCK_SECTOR)

void ShrinkPlan(SetupDisk *s, BlockDev *d, const DiskLayout *l)
{
    UINT64 need = (SetupBesideBytes() + BLOCK_SECTOR - 1) / BLOCK_SECTOR, best = 0;
    for (int i = 0; i < l->count; i++) {
        const DiskPart *p = &l->part[i];
        if (memcmp(p->type, DISK_TYPE_BASIC, 16)) continue;
        NtfsVol *v = NtfsMount(d, p->lba);
        if (!v) continue;
        UINT64 min = 0, used = 0, total = NtfsTotalBytes(v);
        const char *why = NULL;
        bool ok = NtfsShrinkLimit(v, &min, &used, &why);
        NtfsUnmount(v);
        if (!ok) {
            ksnprintf(s->shrink_why, sizeof(s->shrink_why), "Windows' volume can't be shrunk: %s.", why);
            continue;
        }
        UINT64 next = l->last + 1;                        /* (the room ends where the next partition starts) */
        for (int k = 0; k < l->count; k++)
            if (l->part[k].lba > p->lba && l->part[k].lba < next) next = l->part[k].lba;
        UINT64 end = align_down(next), to = 0;
        UINT64 want = total > used ? (total - used) / 2 / BLOCK_SECTOR : 0;
        if (want > SHRINK_MAX_SECTORS) want = SHRINK_MAX_SECTORS;
        if (want < need) want = need;
        for (int pass = 0; pass < 2 && !to; pass++, want = need) {
            UINT64 at = end > want ? align_down(end - want) : 0;
            if (at > p->lba && (at - p->lba) * BLOCK_SECTOR >= min && at - p->lba < p->sectors) to = at - p->lba;
        }
        if (!to) {
            ksnprintf(s->shrink_why, sizeof(s->shrink_why), "Windows' volume is too full to make room for NovaOS.");
            continue;
        }
        UINT64 room = end - align_up(p->lba + to);
        if (room <= best) continue;
        best = room;
        s->can_shrink = true;
        s->shrink_lba = p->lba;
        s->shrink_from = p->sectors;
        s->shrink_to = to;
        s->shrink_used = used;
    }
}

int SetupListDisks(SetupDisk *out, int max)
{
    int n = 0;
    SetupMedia media;
    DiskLayout *l = kmalloc(sizeof(DiskLayout));
    if (!l || !HostMedia(&media)) { kfree(l); return 0; }
    Disk disk;
    for (int i = 0; n < max && DiskOpen(i, false, &disk); i++) {
        BlockDev *d = &disk.dev;
        SetupDisk *s = &out[n++];
        memset(s, 0, sizeof(*s));
        memcpy(s->name, d->name, sizeof(s->name));
        memcpy(s->model, d->model, sizeof(s->model));
        s->bytes = d->sectors * BLOCK_SECTOR;
        s->too_small = s->bytes < SETUP_MIN_BYTES;
        s->holds_c = (disk.info.flags & SETUP_DISK_C) != 0;
        s->boot = (disk.info.flags & SETUP_DISK_BOOT) != 0;      /* the USB stick NovaOS is running from */
        FatVol *v[8];
        bool blank = false;
        int nf = DiskFatVolumes(d, v, 8, &blank);
        for (int k = 0; k < nf; k++) {
            FatEntry e;
            /* (from the disc, a disk with NovaOS on it is not what booted) */
            if (!media.live && FatLookupPath(v[k], "\\EFI\\NOVA\\kernel.elf", &e) && !e.dir) s->boot = true;
            if (FatLookupPath(v[k], "\\EFI\\Microsoft\\Boot\\bootmgfw.efi", &e) && !e.dir) s->windows = true;
            if (!strcmp(FatLabel(v[k]), "NOVADATA")) s->fat_c = true;
            FatUnmount(v[k]);
        }
        char labels[48];
        int nv = DiskLabels(d, labels, sizeof(labels), &blank);
        s->nova = strstr(labels, "NOVA_EFI") && strstr(labels, "NOVADATA");
        if (blank)             ksnprintf(s->contents, sizeof(s->contents), "Empty");
        else if (s->nova)      ksnprintf(s->contents, sizeof(s->contents), "NovaOS is installed on it");
        else if (nv)           ksnprintf(s->contents, sizeof(s->contents), "Volumes: %s", labels[0] ? labels : "no label");
        else                   ksnprintf(s->contents, sizeof(s->contents), "Unknown contents");
        if (l && !blank && DiskReadLayout(d, l) && l->style == DISK_GPT) {
            s->gpt = true;
            for (int k = 0; k < l->count; k++)
                if (!memcmp(l->part[k].type, DISK_TYPE_MSR, 16)) s->windows = true;
            MapDisk(s, d, l);
            s->can_beside = !s->boot && !s->holds_c && !s->nova &&
                            s->free_sectors * BLOCK_SECTOR >= SetupBesideBytes();
            if (!s->boot && !s->holds_c && !s->nova && !s->can_beside) ShrinkPlan(s, d, l);
            /* (drive C: may be kept there: it stays; a FAT32 one cannot be kept, as
             * drive C: is NTFS now, docs/design/disk-c.md) */
            s->can_reinstall = s->nova && !s->boot && !s->fat_c;
        }
        DiskClose(&disk);
    }
    kfree(l);
    return n;
}
