/*
 * nova.exe: NovaOS's own commands, the ones Windows has no program for
 *
 *   nova sysinfo | uptime        this PC in eight lines; how long it has been on
 *   nova mem                     memory, and what drive C: takes of it
 *   nova devices                 the PCI devices and the driver each one has
 *   nova dmesg                   the end of the kernel's log
 *   nova crashes [last]          the crash reports; the newest one
 *   nova vol | sync              where drive C: is saved; save it now
 *   nova update [check | install | open | channel [URL | default]]
 *   nova install [DISK ...]      NovaOS onto a disk (nova/install.c)
 *   nova systemreset /keep       reset this PC, keeping the files
 *   nova watchdog [test]         the hardware watchdog
 *   nova hwcheck [mic [sleep]] | usbcheck      drivers against modelled devices
 *   nova profile [on [DELAY LENGTH]] | trace NAME|off   for finding what is slow or fails
 *
 * The Terminal runs them by their short names ("mem").  What only the kernel
 * knows comes from it as text (novasys.h's SYSTEM_CTL_REPORT); updating,
 * installing and resetting are the calls Settings and the installer's window
 * make.
 */
#include <windows.h>
#include <winternl.h>
#include <novasys.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nova/install.h"
#include "novasettings/pc.h"

#define NEEDS_ADMIN     "The requested operation requires elevation: run it with sudo."
#define CTL_SHELL_OPEN  66                          /* kernel/um/um_gui.c: 1,024 bytes with what to open */
#define UPDATE_KEY      "SOFTWARE\\NovaOS\\Update"    /* kernel/fs/update.h */
#define CRASHES         "C:\\NovaOS\\Crashes"

static int is(const char *a, const char *b) { return !_stricmp(a, b); }

/* A file's text, or a report's, to the console */
static void show(const char *text, DWORD n)
{
    fflush(stdout);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    for (DWORD at = 0, k; at < n; at += k)
        if (!WriteFile(out, text + at, n - at, &k, NULL) || !k) break;
}

/* The kernel's report on @argv's words */
static int report(int argc, char **argv)
{
    static char text[64 * 1024];
    NovaSysReport q;
    memset(&q, 0, sizeof(q));
    for (int i = 0; i < argc; i++) {
        size_t n = strlen(q.what);
        snprintf(q.what + n, sizeof(q.what) - n, "%s%s", i ? " " : "", argv[i]);
    }
    _strlwr(q.what);
    q.text = (unsigned long long)(ULONG_PTR)text;
    q.cap = sizeof(text);
    switch (NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_REPORT, &q)) {
    case NOVASYS_REPORT_OK:     show(text, q.len); return 0;
    case NOVASYS_REPORT_DENIED: puts(NEEDS_ADMIN); return 1;
    default:                    printf("'%s' is not a command of nova.exe.\n", q.what); return 1;
    }
}

/* The reports in C:\NovaOS\Crashes (kernel/um/um_crash.c) */
static int crashes(int last)
{
    WIN32_FIND_DATAA f, newest;
    HANDLE h = FindFirstFileA(CRASHES "\\*", &f);
    int n = 0;
    for (BOOL more = h != INVALID_HANDLE_VALUE; more; more = FindNextFileA(h, &f)) {
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        LONG later = n ? CompareFileTime(&f.ftLastWriteTime, &newest.ftLastWriteTime) : 1;
        if (later > 0 || (!later && strcmp(f.cFileName, newest.cFileName) > 0)) newest = f;
        n++;
    }
    if (h != INVALID_HANDLE_VALUE) FindClose(h);
    if (!n) { puts("There are no crash reports."); return 0; }
    if (last) {
        char path[MAX_PATH + 32];
        snprintf(path, sizeof(path), CRASHES "\\%s", newest.cFileName);
        printf("%s:\n", path);
        HANDLE r = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (r == INVALID_HANDLE_VALUE) { puts("The file could not be read."); return 1; }
        static char buf[4096];
        for (DWORD k; ReadFile(r, buf, sizeof(buf), &k, NULL) && k;) show(buf, k);
        CloseHandle(r);
        puts("");
        return 0;
    }
    printf("%d crash report%s in " CRASHES ":\n", n, n == 1 ? "" : "s");
    h = FindFirstFileA(CRASHES "\\*", &f);
    for (BOOL more = h != INVALID_HANDLE_VALUE; more; more = FindNextFileA(h, &f))
        if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) printf("  %s  (%lu bytes)\n", f.cFileName, f.nFileSizeLow);
    if (h != INVALID_HANDLE_VALUE) FindClose(h);
    puts("'crashes last' shows the newest; attach the file to an issue when reporting a bug.");
    return 0;
}

static NovaSysUpdate g_up;
static void read_update(void)
{
    if (!NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_UPDATE, &g_up)) memset(&g_up, 0, sizeof(g_up));
}

/* Where updates come from: @url (NULL: the default) from now on */
static int set_channel(const char *url)
{
    HKEY k;
    LSTATUS e = RegCreateKeyExA(HKEY_LOCAL_MACHINE, UPDATE_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL);
    if (!e) {
        e = RegSetValueExA(k, "Channel", 0, REG_SZ, (const BYTE *)(url ? url : ""), url ? (DWORD)strlen(url) + 1 : 1);
        RegCloseKey(k);
    }
    if (e) puts(e == ERROR_ACCESS_DENIED ? NEEDS_ADMIN : "The update channel could not be saved.");
    return e == 0;
}

static void ready(void) { printf("NovaOS %s is ready: restart to finish the update (shutdown /r).\n", g_up.version); }

static int update(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "check";
    if (is(sub, "channel")) {
        if (argc > 2 && !set_channel(is(argv[2], "default") ? NULL : argv[2])) return 1;
        read_update();
        printf("Update channel: %s\n", g_up.channel);
        return 0;
    }
    if (is(sub, "open")) {                              /* Settings' NovaOS Update page */
        char what[1024] = "ms-settings:windowsupdate";
        if (!NtNovaGuiCtl(0, CTL_SHELL_OPEN, 0, what)) { puts("Settings did not open."); return 1; }
        puts("Opened Settings' NovaOS Update page.");
        return 0;
    }
    int install = is(sub, "install");
    if (!install && !is(sub, "check")) {
        puts("Usage: update [check | install | open | channel [<url> | default]]");
        return 1;
    }
    read_update();
    if (g_up.notice[0]) puts(g_up.notice);
    if (g_up.state == NOVASYS_UPDATE_READY) { ready(); return 0; }
    if (!NtNovaGuiCtl(0, SYSTEM_CTL, install ? SYSTEM_CTL_UPDATE_INSTALL : SYSTEM_CTL_UPDATE_CHECK, NULL)) {
        read_update();
        puts(g_up.error[0] ? g_up.error : "The updater is busy.");
        return 1;
    }
    NovaSysInfo info;
    memset(&info, 0, sizeof(info));
    NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_INFO, &info);
    printf("This is NovaOS %s. Checking %s ...\n", info.version, g_up.channel);
    char shown[sizeof(g_up.step)] = "";
    for (read_update(); g_up.busy; read_update()) {
        if (g_up.state == NOVASYS_UPDATE_DOWNLOADING && g_up.step[0] && strcmp(g_up.step, shown)) {
            memcpy(shown, g_up.step, sizeof(shown));
            puts(g_up.step);
            fflush(stdout);
        }
        Sleep(100);
    }
    switch (g_up.state) {
    case NOVASYS_UPDATE_CURRENT:
        printf("NovaOS %s is up to date.\n", info.version);
        return 0;
    case NOVASYS_UPDATE_AVAILABLE:
        printf("NovaOS %s is available (%llu.%llu MB)%s%s\n", g_up.version, g_up.size >> 20,
               (g_up.size & 0xFFFFF) * 10 >> 20, g_up.notes[0] ? ": " : ".", g_up.notes);
        puts("Type 'update install' to install it.");
        return 0;
    case NOVASYS_UPDATE_READY:
        ready();
        return 0;
    default:
        puts(g_up.error[0] ? g_up.error : "The update failed.");
        return 1;
    }
}

/* As Windows' systemreset.exe names it; it restarts at once */
static int systemreset(int argc, char **argv)
{
    if (argc != 2 || (!is(argv[1], "/keep") && !is(argv[1], "-keep"))) {
        puts("Usage: systemreset /keep   (removes the apps and settings, keeps your files; restarts now)");
        return 1;
    }
    HANDLE t;
    TOKEN_ELEVATION up = { 0 };
    DWORD n;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
        if (!GetTokenInformation(t, TokenElevation, &up, sizeof(up), &n)) up.TokenIsElevated = 0;
        CloseHandle(t);
    }
    if (!up.TokenIsElevated) { puts(NEEDS_ADMIN); return 1; }
    if (!NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_RESET, NULL)) {
        puts("Drive C: is not kept on a disk (NovaOS runs live): there is nothing to reset.");
        return 1;
    }
    puts("Restarting to reset this PC. Your files and accounts stay.");
    fflush(stdout);
    if (ExitWindowsEx(EWX_REBOOT, 0)) return 0;
    puts("The PC did not restart: restart it to finish the reset.");
    return 1;
}

static int uptime(void)
{
    char up[32];
    SysUptime(up, sizeof(up));
    printf("Up %s\n", up);
    return 0;
}

/* A four-pane "window" beside the details, in the Terminal's accent */
static int sysinfo(void)
{
    char user[64] = "user", pc[64] = "pc", cpu[64], up[32], b[8][96];
    DWORD un = sizeof(user), pn = sizeof(pc), mode;
    NovaSysInfo info;
    SYSTEM_INFO si;
    DEVMODEA dm;
    unsigned long long total, used;
    GetUserNameA(user, &un);
    GetComputerNameA(pc, &pn);
    memset(&info, 0, sizeof(info));
    NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_INFO, &info);
    GetSystemInfo(&si);
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm);
    int w = GetSystemMetrics(SM_CXSCREEN);              /* (this program is not DPI aware: at 100%) */
    SysCpuName(cpu, sizeof(cpu));
    SysUptime(up, sizeof(up));
    SysMemory(&total, &used);
    int n = snprintf(b[0], 96, "%s@%s", _strlwr(user), _strlwr(pc));
    memset(b[1], '-', 95);
    b[1][n < 95 ? n : 95] = 0;
    snprintf(b[2], 96, "OS:      NovaOS %s x86_64", info.version);
    snprintf(b[3], 96, "Kernel:  Nova (NT-compatible), SMP %s, %lu CPU%s", si.dwNumberOfProcessors > 1 ? "on" : "off",
             si.dwNumberOfProcessors, si.dwNumberOfProcessors == 1 ? "" : "s");
    snprintf(b[4], 96, "Uptime:  %s", up);
    snprintf(b[5], 96, "Display: %lux%lu @ %lu%%", dm.dmPelsWidth, dm.dmPelsHeight, w ? dm.dmPelsWidth * 100 / (DWORD)w : 100);
    snprintf(b[6], 96, "CPU:     %s", cpu);
    snprintf(b[7], 96, "Memory:  %llu MB / %llu MB", used >> 20, total >> 20);
    BOOL colour = GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode);
    for (int i = 0; i < 8; i++) {
        BOOL pane = i == 1 || i == 2 || i == 4 || i == 5;
        printf("%s%s%s%s\n", colour ? "\x1b[96m" : "", pane ? "  ######  ######    " : "                    ",
               colour ? "\x1b[0m" : "", b[i]);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2 || is(argv[1], "/?") || is(argv[1], "help")) {
        puts("Usage: nova <command>\n"
             "  sysinfo  uptime  mem  devices  dmesg  crashes [last]  vol  sync\n"
             "  update [check | install | open | channel [<url> | default]]\n"
             "  install [disk [/beside | /shrink | /reinstall]]\n"
             "  systemreset /keep\n"
             "  watchdog [test]  hwcheck [mic [sleep]]  usbcheck\n"
             "  profile [on [delay length]]  trace name|off");
        return argc < 2 ? 1 : 0;
    }
    argc--;
    argv++;
    if (is(argv[0], "uptime")) return uptime();
    if (is(argv[0], "sysinfo") || is(argv[0], "neofetch")) return sysinfo();
    if (is(argv[0], "crashes")) return crashes(argc > 1 && is(argv[1], "last"));
    if (is(argv[0], "update")) return update(argc, argv);
    if (is(argv[0], "install")) return NovaInstall(argc, argv);
    if (is(argv[0], "systemreset")) return systemreset(argc, argv);
    if (is(argv[0], "lspci")) argv[0] = "devices";
    return report(argc, argv);
}
