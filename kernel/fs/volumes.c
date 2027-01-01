/*
 * volumes.c — the FAT and NTFS volumes on a disk (see volumes.h)
 */

#include "volumes.h"
#include "../mm/vmm.h"
#include "../lib/string.h"
#include "../ke/printf.h"

static bool is_zero(const UINT8 *p, int n)
{
    for (int i = 0; i < n; i++) if (p[i]) return false;
    return true;
}

bool DiskVolMount(BlockDev *d, UINT64 lba, DiskVol *c)
{
    FatVol *v = FatMount(d, lba);
    if (v) { *c = (DiskVol){ v, NULL, d, lba }; return true; }
    NtfsVol *n = NtfsMount(d, lba);
    if (n) { *c = (DiskVol){ NULL, n, d, lba }; return true; }
    return false;
}

void DiskVolFree(DiskVol *c)
{
    if (c->vol) FatUnmount(c->vol);
    if (c->ntfs) NtfsUnmount(c->ntfs);
}

const char *DiskVolLabel(const DiskVol *c) { return c->vol ? FatLabel(c->vol) : NtfsLabel(c->ntfs); }

int DiskVolumes(BlockDev *d, DiskVol *out, int max, bool *blank)
{
    UINT8 *s = kmalloc(2 * BLOCK_SECTOR);
    int n = 0;
    *blank = false;
    if (!s || !d->read(d, 0, 2, s)) { kfree(s); return 0; }
    if (DiskVolMount(d, 0, &out[n])) {                                /* a whole-disk volume */
        n++;
    } else if (is_zero(s, 2 * BLOCK_SECTOR)) {
        *blank = true;
    } else if (s[510] == 0x55 && s[511] == 0xAA) {
        bool gpt = false;
        for (int i = 0; i < 4 && n < max; i++) {
            const UINT8 *e = s + 446 + 16 * i;
            UINT32 lba = *(const UINT32 *)(e + 8);
            if (e[4] == 0xEE) gpt = true;
            else if (e[4] && lba && DiskVolMount(d, lba, &out[n])) n++;
        }
        if (gpt && !memcmp(s + BLOCK_SECTOR, "EFI PART", 8)) {
            UINT64 table = *(UINT64 *)(s + BLOCK_SECTOR + 72);
            UINT32 count = *(UINT32 *)(s + BLOCK_SECTOR + 80), esize = *(UINT32 *)(s + BLOCK_SECTOR + 84);
            UINT8 *ent = kmalloc(BLOCK_SECTOR);
            if (esize >= 128 && esize <= BLOCK_SECTOR && count <= 1024 && ent) {   /* (128 entries is usual; xorriso writes 248) */
                UINT32 per = BLOCK_SECTOR / esize;
                for (UINT32 i = 0; i < count && n < max; i++) {
                    if (i % per == 0 && !d->read(d, table + i / per, 1, ent)) break;
                    const UINT8 *e = ent + (i % per) * esize;
                    if (is_zero(e, 16)) continue;
                    UINT64 first = *(const UINT64 *)(e + 32);
                    if (DiskVolMount(d, first, &out[n])) n++;
                }
            }
            kfree(ent);
        }
    }
    kfree(s);
    return n;
}

int DiskFatVolumes(BlockDev *d, FatVol **out, int max, bool *blank)
{
    DiskVol c[16];
    int n = DiskVolumes(d, c, 16, blank), k = 0;
    for (int i = 0; i < n; i++) {
        if (c[i].vol && k < max) { out[k++] = c[i].vol; c[i].vol = NULL; }
        DiskVolFree(&c[i]);
    }
    return k;
}

int DiskLabels(BlockDev *d, char *out, int cap, bool *blank)
{
    DiskVol c[16];
    int n = DiskVolumes(d, c, 16, blank), len = 0;
    if (cap) out[0] = '\0';
    for (int i = 0; i < n; i++) {
        const char *l = DiskVolLabel(&c[i]);
        if (*l && len < cap - 16)
            len += ksnprintf(out + len, (size_t)(cap - len), "%s%s", len ? ", " : "", l);
        DiskVolFree(&c[i]);
    }
    return n;
}
