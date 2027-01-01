/* One large folder (tests/tools/test_ntfs_bigdir.py): the real
 * kernel/fs/ntfs.c on a RAM disk formatted as Setup formats drive C:.
 * FILES files are made in one folder (in hash order, as an unpacker's
 * names come), each written once; RENAMED of them are then renamed
 * (installers unpack to a temporary name first) and DELETED deleted.  It
 * prints how long that took and how much was written: once every create
 * read and rewrote the folder's whole index, so Steam's self-update (about
 * 7,000 files) took 10 minutes on a CI runner.  Every remaining file must
 * be found again after a remount, and the volume must pass
 * scripts/ntfs-check.py.
 *
 *   ntfs_bigdir CHECKER OUT [FILES]   OUT: the disk saved for the check */
#include "../../userland/fmifs/ntfs_format.c"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void *kmalloc(size_t n) { return malloc(n ? n : 1); }
void *kzalloc(size_t n) { return calloc(1, n ? n : 1); }
void kfree(void *p) { free(p); }
void kprintf(const char *f, ...)
{
    va_list a; va_start(a, f); vprintf(f, a); va_end(a);
}
static UINT64 tick = 132000000000000000ull;
static UINT64 now(void) { return tick += 10000000; }

#define DISK_BYTES (1ull << 30)

typedef struct { BlockDev d; UINT8 *data; } Ram;
static UINT64 g_read, g_written;
static bool ram_read(BlockDev *d, UINT64 lba, UINT32 n, void *buf)
{
    if ((lba + n) * BLOCK_SECTOR > DISK_BYTES) return false;
    memcpy(buf, ((Ram *)d->ctx)->data + lba * BLOCK_SECTOR, (size_t)n * BLOCK_SECTOR);
    g_read += (UINT64)n * BLOCK_SECTOR;
    return true;
}
static bool ram_write(BlockDev *d, UINT64 lba, UINT32 n, const void *buf)
{
    if ((lba + n) * BLOCK_SECTOR > DISK_BYTES) return false;
    memcpy(((Ram *)d->ctx)->data + lba * BLOCK_SECTOR, buf, (size_t)n * BLOCK_SECTOR);
    g_written += (UINT64)n * BLOCK_SECTOR;
    return true;
}
static bool ram_flush(BlockDev *d) { (void)d; return true; }

/* File i's name: hashed, so the names arrive in no order */
static void name_of(char *out, UINT32 i, const char *tag)
{
    UINT32 h = i * 2654435761u;
    snprintf(out, 96, "%08x_steam_package_file_%05u%s", h, i, tag);
}
static bool gone(UINT32 i) { return i % 13 == 5; }                 /* the deleted ones */
static bool renamed(UINT32 i) { return i % 7 == 3; }              /* the renamed ones */

static double ms(struct timespec a, struct timespec b)
{
    return (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
}

int main(int argc, char **argv)
{
    if (argc < 3) { printf("usage: ntfs_bigdir CHECKER OUT [FILES]\n"); return 2; }
    UINT32 files = argc > 3 ? (UINT32)atoi(argv[3]) : 7000;
    NtfsSetClock(now);
    static Ram r;
    r.data = calloc(1, DISK_BYTES);
    assert(r.data);
    strcpy(r.d.name, "ram0");
    r.d.sectors = DISK_BYTES / BLOCK_SECTOR;
    r.d.read = ram_read; r.d.write = ram_write; r.d.flush = ram_flush;
    r.d.ctx = &r;
    assert(NtfsFormat(&r.d, 0, DISK_BYTES / BLOCK_SECTOR, "NOVADATA", 0x1234));
    NtfsVol *v = NtfsMount(&r.d, 0);
    assert(v && NtfsEnableWrite(v));
    UINT64 dir, m;
    assert(NtfsCreate(v, NTFS_ROOT, "bigdir", true, &dir));
    static UINT8 buf[3000];
    struct timespec t0, t1, t2, t3;
    UINT64 r0 = g_read, w0 = g_written;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (UINT32 i = 0; i < files; i++) {
        char name[96];
        name_of(name, i, renamed(i) ? ".tmp" : "");
        memset(buf, (int)(i & 0xFF), sizeof(buf));
        bool is_dir;
        if (NtfsLookup(v, dir, name, &m, &is_dir)) { printf("ntfs_bigdir: %s there before it was made\n", name); return 1; }
        if (!NtfsCreate(v, dir, name, false, &m) || !NtfsWriteFile(v, m, buf, 100 + i % 2000)) {
            printf("ntfs_bigdir: %s not made (%u files)\n", name, i);
            return 1;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    UINT64 r1 = g_read, w1 = g_written;
    for (UINT32 i = 0; i < files; i++) {
        char name[96], to[96];
        bool is_dir;
        if (renamed(i)) {
            name_of(name, i, ".tmp");
            name_of(to, i, "");
            if (!NtfsLookup(v, dir, name, &m, &is_dir) || !NtfsRename(v, dir, m, name, dir, to)) {
                printf("ntfs_bigdir: %s not renamed\n", name);
                return 1;
            }
        }
        if (gone(i)) {
            name_of(name, i, "");
            if (!NtfsLookup(v, dir, name, &m, &is_dir) || !NtfsDelete(v, dir, m, name)) {
                printf("ntfs_bigdir: %s not deleted\n", name);
                return 1;
            }
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t2);
    UINT64 r2 = g_read, w2 = g_written;
    NtfsUnmount(v);

    v = NtfsMount(&r.d, 0);
    assert(v && NtfsEnableWrite(v));
    int bad = 0;
    clock_gettime(CLOCK_MONOTONIC, &t3);
    for (UINT32 i = 0; i < files; i++) {
        char name[96];
        bool is_dir;
        UINT64 size = 0;
        name_of(name, i, "");
        bool there = NtfsLookup(v, dir, name, &m, &is_dir);
        if (there != !gone(i) || (there && (!NtfsSize(v, m, &size) || size != 100 + i % 2000))) {
            printf("ntfs_bigdir: %s %s\n", name, there ? "is not whole" : "is missing");
            bad++;
        }
        name_of(name, i, ".tmp");
        if (NtfsLookup(v, dir, name, &m, &is_dir)) { printf("ntfs_bigdir: %s is still there\n", name); bad++; }
    }
    NtfsUnmount(v);
    FILE *f = fopen(argv[2], "wb");
    assert(f && fwrite(r.data, 1, DISK_BYTES, f) == DISK_BYTES);
    fclose(f);
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "%s %s", argv[1], argv[2]);
    if (system(cmd)) { printf("ntfs_bigdir: the check found errors\n"); bad++; }
    printf("ntfs_bigdir: create %u files: %.0f ms, %llu MB read, %llu MB written\n", files, ms(t0, t1),
           (unsigned long long)((r1 - r0) >> 20), (unsigned long long)((w1 - w0) >> 20));
    printf("ntfs_bigdir: rename and delete: %.0f ms, %llu MB read, %llu MB written\n", ms(t1, t2),
           (unsigned long long)((r2 - r1) >> 20), (unsigned long long)((w2 - w1) >> 20));
    printf("ntfs_bigdir: %u files, %d bad\n", files, bad);
    return bad != 0;
}
