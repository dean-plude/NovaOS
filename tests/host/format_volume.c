/* Formatting a volume as fmifs.dll does, on the host
 * (tests/tools/test_format_volume.py): the real userland/fmifs/format.c,
 * ntfs_format.c and the kernel's FAT code write an NTFS and a FAT32 volume
 * inside a disk image full of old data, with writes alone (nothing old may
 * be asked for: format.c refuses).  Nothing outside the volume may change.
 * Then the kernel's code mounts each, writes a file and reads it back.
 *
 *   format_volume IMAGE */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../kernel/fs/block.h"
#include "../../kernel/fs/fat.h"
#include "../../kernel/fs/ntfs.h"
#include "../../kernel/hal/rtc.h"
#include "../../userland/fmifs/format.h"

#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define START   2048ull
#define SECTORS (64ull * 2048)
#define TOTAL   (START + SECTORS + 2048)

void *kmalloc(size_t n) { return malloc(n ? n : 1); }
void *kzalloc(size_t n) { return calloc(1, n ? n : 1); }
void kfree(void *p) { free(p); }
void kprintf(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
int ksnprintf(char *b, size_t n, const char *f, ...)
{
    va_list a;
    va_start(a, f);
    int r = vsnprintf(b, n, f, a);
    va_end(a);
    return r;
}
void rtc_read(RtcTime *t) { memset(t, 0, sizeof(*t)); t->day = t->month = 1; t->year = 2026; }

static UINT8 *g_disk;
static bool g_fail;

bool VolumeWrite(void *v, unsigned long long at, unsigned int n, const void *buf)
{
    CHECK(v == g_disk);
    CHECK(at + n <= SECTORS);
    if (g_fail) return false;
    memcpy(g_disk + (START + at) * 512, buf, n * 512ull);
    return true;
}
bool VolumeFlush(void *v) { (void)v; return !g_fail; }
unsigned long long FileTimeNow(void) { return 0x1DC000000000000ull; }

static bool rd(BlockDev *d, UINT64 lba, UINT32 n, void *b) { (void)d; if (lba + n > TOTAL) return false; memcpy(b, g_disk + lba * 512, n * 512ull); return true; }
static bool wr(BlockDev *d, UINT64 lba, UINT32 n, const void *b) { (void)d; if (lba + n > TOTAL) return false; memcpy(g_disk + lba * 512, b, n * 512ull); return true; }

static void outside_untouched(void)
{
    for (UINT64 i = 0; i < TOTAL * 512; i++)
        if (i < START * 512 || i >= (START + SECTORS) * 512) CHECK(g_disk[i] == 0xA5);
}

int main(int argc, char **argv)
{
    BlockDev d = { .name = "disk", .sectors = TOTAL, .read = rd, .write = wr };
    char text[] = "written after formatting", back[64];
    CHECK(argc == 2);
    g_disk = malloc(TOTAL * 512);

    memset(g_disk, 0xA5, TOTAL * 512);
    CHECK(FormatVolume(g_disk, "volume 7", true, "NOVANTFS", START, SECTORS, 0x123456789ABCDEFull));
    outside_untouched();
    NtfsVol *n = NtfsMount(&d, START);
    CHECK(n && !strcmp(NtfsLabel(n), "NOVANTFS") && NtfsEnableWrite(n));
    UINT64 ref, size;
    CHECK(NtfsCreate(n, NTFS_ROOT, "a.txt", false, &ref) && NtfsWriteFile(n, ref, text, sizeof(text)) && NtfsSync(n));
    CHECK(NtfsSize(n, ref, &size) && size == sizeof(text) && NtfsRead(n, ref, 0, back, sizeof(text)) && !strcmp(back, text));
    CHECK(NtfsMarkClean(n));
    NtfsUnmount(n);
    FILE *f = fopen(argv[1], "wb");
    CHECK(f && fwrite(g_disk + START * 512, 512, SECTORS, f) == SECTORS && !fclose(f));

    memset(g_disk, 0xA5, TOTAL * 512);
    CHECK(FormatVolume(g_disk, "volume 7", false, "NOVAFAT", START, SECTORS, 1));
    outside_untouched();
    FatVol *v = FatMount(&d, START);
    CHECK(v && FatType(v) == 32 && !strcmp(FatLabel(v), "NOVAFAT"));
    FatUnmount(v);

    CHECK(!FormatVolume(g_disk, "volume 7", true, "X", START, FORMAT_NTFS_MIN - 1, 1));
    CHECK(!FormatVolume(g_disk, "volume 7", false, "X", START, FORMAT_FAT_MIN / 2, 1));
    g_fail = true;                                           /* the disk takes no more writes */
    CHECK(!FormatVolume(g_disk, "volume 7", true, "X", START, SECTORS, 1));
    CHECK(!FormatVolume(g_disk, "volume 7", false, "X", START, SECTORS, 1));
    puts("format_volume: NTFS and FAT32, nothing old read, nothing outside the volume written");
    return 0;
}
