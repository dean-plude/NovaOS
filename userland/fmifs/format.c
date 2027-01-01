/*
 * format.c — writing a new file system on a volume (format.h), with the
 * kernel's FAT and NTFS code
 *
 * That code works on a block device, which here is the volume as the kernel
 * lends it (IOCTL_NOVA_VOLUME_TAKE).  Only an administrator may read what
 * was there before, and formatting has no need to: it reads back nothing
 * but what it wrote, so that is kept here meanwhile and read from here.
 */
#include "../../kernel/fs/block.h"
#include "../../kernel/fs/fat.h"
#include "../../kernel/fs/ntfs.h"
#include "../../kernel/ke/printf.h"
#include "../../kernel/lib/string.h"
#include "../../kernel/mm/vmm.h"
#include "ntfs_format.h"
#include "format.h"

#define KEPT_MAX 128u                       /* longer writes (in sectors) are empty tables and the log: never read back */

typedef struct Kept { struct Kept *next; UINT64 lba; UINT32 count; UINT8 data[]; } Kept;
typedef struct { void *volume; UINT64 lba; Kept *kept; } Volume;

/* From what was written, the newest first */
static bool vol_read(BlockDev *d, UINT64 lba, UINT32 count, void *buf)
{
    const Volume *v = d->ctx;
    for (UINT32 i = 0; i < count; i++) {
        const Kept *k = v->kept;
        while (k && !(lba + i >= k->lba && lba + i < k->lba + k->count)) k = k->next;
        if (!k) return false;
        memcpy((UINT8 *)buf + i * BLOCK_SECTOR, k->data + (lba + i - k->lba) * BLOCK_SECTOR, BLOCK_SECTOR);
    }
    return true;
}

static bool vol_write(BlockDev *d, UINT64 lba, UINT32 count, const void *buf)
{
    Volume *v = d->ctx;
    if (count <= KEPT_MAX) {
        Kept *k = v->kept;
        if (!k || k->lba != lba || k->count != count) {      /* (else the same sectors once more) */
            if (!(k = kmalloc(sizeof(Kept) + count * BLOCK_SECTOR))) return false;
            *k = (Kept){ v->kept, lba, count };
            v->kept = k;
        }
        memcpy(k->data, buf, count * BLOCK_SECTOR);
    }
    return lba >= v->lba && VolumeWrite(v->volume, lba - v->lba, count, buf);
}

static bool vol_flush(BlockDev *d) { return VolumeFlush(((Volume *)d->ctx)->volume); }

static UINT64 now(void) { return FileTimeNow(); }

bool FormatVolume(void *volume, const char *name, bool ntfs, const char *label, unsigned long long lba,
                  unsigned long long sectors, unsigned long long serial)
{
    Volume v = { volume, lba, NULL };
    BlockDev d = { .sectors = lba + sectors, .read = vol_read, .write = vol_write, .flush = vol_flush, .ctx = &v };
    ksnprintf(d.name, sizeof(d.name), "%s", name);
    NtfsSetClock(now);
    bool ok = ntfs ? NtfsFormat(&d, lba, sectors, label, serial) : FatMake(&d, lba, sectors, label);
    for (Kept *k = v.kept, *next; k; k = next) { next = k->next; kfree(k); }
    return ok;
}
