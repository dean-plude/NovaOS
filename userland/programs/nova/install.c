/*
 * install.c — "nova install", what the installer's window does, from the
 * keyboard:
 *
 *   install                          the disks, and what is on them
 *   install DISK [/beside | /shrink | /reinstall]
 *
 * onto DISK, erasing it; with /beside in its free space next to the systems
 * already there (/shrink: after shrinking Windows' volume to make that
 * space), or with /reinstall over NovaOS, keeping drive C:.  setuphost.exe
 * does the work (novasetup.h), and goes on if this ends.
 */
#include <stdio.h>
#include <string.h>
#include <novasetup.h>
#include "install.h"

__declspec(dllimport) void Sleep(unsigned long ms);
__declspec(dllimport) int _stricmp(const char *a, const char *b);

static SetupDisk g_disk[SETUP_MAX_DISKS];

static unsigned mib(unsigned long long sectors) { return (unsigned)(sectors >> 11); }

static void list(int n, const SetupInfo *info)
{
    for (int i = 0; i < n; i++) {
        const SetupDisk *d = &g_disk[i];
        const char *beside = d->windows ? "Windows" : "what is there";
        printf("  %s  %u MiB  %s  %s%s%s\n", d->name, (unsigned)(d->bytes >> 20), d->model, d->contents,
               d->boot ? "  (NovaOS is running from it)" : "", d->too_small ? "  (too small)" : "");
        for (int k = 0; k < d->nparts; k++)
            printf("      %s: %u MiB at %u MiB\n", d->parts[k].name, mib(d->parts[k].sectors), mib(d->parts[k].lba));
        if (d->can_beside)
            printf("      NovaOS can go beside %s in %u MiB of free space (install %s /beside)\n", beside,
                   mib(d->free_sectors), d->name);
        if (d->can_shrink)
            printf("      NovaOS can go beside %s by shrinking its volume from %u MiB to %u MiB (%u MiB used) "
                   "(install %s /shrink)\n", beside, mib(d->shrink_from), mib(d->shrink_to),
                   (unsigned)(d->shrink_used >> 20), d->name);
        else if (d->shrink_why[0] && !d->can_beside)
            printf("      %s\n", d->shrink_why);
        if (d->can_reinstall)
            printf("      NovaOS can be reinstalled there, keeping drive C: and your files (install %s /reinstall)\n", d->name);
        else if (d->nova && d->fat_c)
            puts("      Drive C: there is FAT32 (an older NovaOS): it cannot be kept, as drive C: is NTFS now");
    }
    if (!n) puts("There are no disks to install on.");
    if (info->vmd) puts("Intel VMD (RST) hides the NVMe disks: turn it off in the firmware setup.");
    puts("Usage: install <disk> [/beside | /shrink | /reinstall]   (drive C: is a new NTFS volume;\n"
         "       /beside keeps what is on the disk and uses its free space, /shrink first shrinks Windows'\n"
         "       volume to make that space, /reinstall replaces NovaOS keeping drive C:; else the disk is erased)");
}

/* Why NovaOS cannot go on @d that way, or NULL */
static const char *refused(const SetupDisk *d, SetupHow how, bool fat)
{
    bool beside = how == SETUP_BESIDE || how == SETUP_SHRINK;
    if (d->boot) return "NovaOS is running from that disk.";
    if (d->too_small) return "That disk is too small for NovaOS.";
    if (beside && !d->gpt) return "That disk has no GPT: NovaOS goes beside other systems on GPT disks only.";
    if (beside && d->nova) return "NovaOS is already installed on that disk.";
    if (beside && d->holds_c) return "Drive C: is kept on that disk now.";
    if (how == SETUP_BESIDE && !d->can_beside) return "That disk has too little free space for NovaOS (see 'install').";
    if (how == SETUP_SHRINK && !d->can_shrink)
        return d->shrink_why[0] ? d->shrink_why : "No volume on that disk can be shrunk to make room (see 'install').";
    if (fat) return "Drive C: is NTFS now: Setup no longer formats it FAT32 (leave out /fat).";
    if (how == SETUP_REINSTALL && d->nova && d->fat_c)
        return "Drive C: on that disk is FAT32 (an older NovaOS) and cannot be kept: copy your files off, then erase it.";
    if (how == SETUP_REINSTALL && !d->can_reinstall) return "NovaOS is not installed on that disk.";
    return NULL;
}

/* An option, with its / or without */
static bool opt(const char *a, const char *name) { return !_stricmp(*a == '/' ? a + 1 : a, name); }

int NovaInstall(int argc, char **argv)
{
    static SetupInfo info;
    static SetupStatus st;
    static SetupQuestion q;
    static SetupAnswer a;
    q.what = SETUP_ASK_INFO;
    if (!SetupAsk(&q, &a)) {
        puts(a.ok < 0 ? "The requested operation requires elevation: run it with sudo." : a.status.error);
        return 1;
    }
    info = a.info;
    q.what = SETUP_ASK_DISKS;
    if (!SetupAsk(&q, &a)) { puts(a.status.error); return 1; }
    int n = a.ok;
    memcpy(g_disk, a.disk, sizeof(g_disk));
    if (argc < 2) { list(n, &info); return 0; }
    bool fat = false;                           /* (/fat: refused, drive C: is NTFS now) */
    q.how = SETUP_ERASE;
    for (int i = 2; i < argc; i++) {
        if (opt(argv[i], "beside")) q.how = SETUP_BESIDE;
        else if (opt(argv[i], "shrink")) q.how = SETUP_SHRINK;
        else if (opt(argv[i], "reinstall")) q.how = SETUP_REINSTALL;
        else if (opt(argv[i], "fat")) fat = true;
        else { printf("'%s' is not an option of install (see 'install').\n", argv[i]); return 1; }
    }
    const SetupDisk *d = NULL;
    for (int i = 0; i < n && !d; i++) if (!_stricmp(argv[1], g_disk[i].name)) d = &g_disk[i];
    if (!d) { printf("There is no disk named %s. Type 'install' to list them.\n", argv[1]); return 1; }
    const char *why = refused(d, q.how, fat);
    if (why) { puts(why); return 1; }
    q.disk = *d;
    q.what = SETUP_ASK_START;
    if (!SetupAsk(&q, &a) || !a.ok) {
        puts(a.status.error[0] ? a.status.error : "The installer is already running.");
        return 1;
    }
    printf(q.how == SETUP_REINSTALL ? "Reinstalling NovaOS on %s (drive C: and your files are kept)...\n"
         : q.how == SETUP_SHRINK ? "Installing NovaOS beside the other systems on %s, shrinking Windows' volume to make room...\n"
         : q.how == SETUP_BESIDE ? "Installing NovaOS beside the other systems on %s (their partitions are kept)...\n"
         : "Installing NovaOS on %s (everything on it is erased)...\n", d->name);
    char shown[sizeof(st.step)] = "";
    for (;;) {
        q.what = SETUP_ASK_STATUS;
        if (!SetupAsk(&q, &a)) { puts("The installation cannot be followed."); return 1; }
        st = a.status;
        if (st.state != SETUP_RUNNING) break;
        if (st.step[0] && strcmp(st.step, shown)) {
            memcpy(shown, st.step, sizeof(shown));
            printf("%d%%  %s\n", st.percent, st.step);
            fflush(stdout);
        }
        Sleep(100);
    }
    if (st.state != SETUP_DONE) { puts(st.error[0] ? st.error : "The installation failed."); return 1; }
    puts("NovaOS is installed. Restart without the USB stick or disc to start it from the disk.");
    return 0;
}
