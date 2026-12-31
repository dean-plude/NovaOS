/*
 * commands.c — what a line typed in the Terminal does: a few commands about
 * files, which run here; everything else starts a program (nova.exe has
 * NovaOS's own commands) or an app
 */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "term.h"

__declspec(dllimport) void UiFreshEnvironment(void);          /* novaui.h's */

#define MAX_ARGS       32                /* a Windows program can take a long argument list (VLC takes nine) */
#define CTL_SHELL_OPEN 66                /* kernel/um/um_gui.c: 1,024 bytes with what to open */
#define NOT_FOUND      "The system cannot find the path specified."
#define SYNTAX         "The syntax of the command is incorrect."

static void wide(const char *s, WCHAR *out, int cap)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap)) out[cap - 1] = 0;
}

static void utf8(const WCHAR *w, char *out, int cap)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL)) out[cap - 1] = 0;
}

/* What the user typed as a full path; false if it is no path */
static bool full(const char *arg, WCHAR *out)
{
    WCHAR w[MAX_PATH];
    wide(arg, w, MAX_PATH);
    for (WCHAR *c = w; *c; c++) if (*c == '/') *c = '\\';
    DWORD n = GetFullPathNameW(w, MAX_PATH, out, NULL);
    if (!n || n >= MAX_PATH) return false;
    if (n > 3 && out[n - 1] == '\\') out[n - 1] = 0;
    return true;
}

static DWORD attributes(const WCHAR *path) { return GetFileAttributesW(path); }
static bool is_dir(const WCHAR *path)  { DWORD a = attributes(path); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
static bool is_file(const WCHAR *path) { DWORD a = attributes(path); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }

/* @path with its names spelled as they are on the disk */
static void as_on_disk(const WCHAR *path, char *out, int cap)
{
    WCHAR r[MAX_PATH], part[MAX_PATH];
    if (path[1] != ':') { utf8(path, out, cap); return; }
    wcscpy(part, path);
    part[0] = (WCHAR)towupper(part[0]);
    swprintf(r, MAX_PATH, L"%c:\\", part[0]);
    for (WCHAR *c = wcschr(part, '\\'); c && c[1];) {
        WCHAR *next = wcschr(c + 1, '\\'), *name = c + 1;
        if (next) *next = 0;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(part, &fd);
        if (h != INVALID_HANDLE_VALUE) FindClose(h);
        size_t n = wcslen(r);
        swprintf(r + n, MAX_PATH - n, L"%s%s", n > 3 ? L"\\" : L"", h != INVALID_HANDLE_VALUE ? fd.cFileName : name);
        if (next) *next = '\\';
        c = next;
    }
    utf8(r, out, cap);
}

void current_folder(char *path, int cap)
{
    static WCHAR last[MAX_PATH];                /* (asked for at every drawing of the prompt) */
    static char shown[T_PATH_MAX];
    WCHAR now[MAX_PATH];
    DWORD n = GetCurrentDirectoryW(MAX_PATH, now);
    if (!n || n >= MAX_PATH) wcscpy(now, L"C:\\");
    if (wcscmp(now, last)) {
        wcscpy(last, now);
        as_on_disk(now, shown, sizeof(shown));
    }
    snprintf(path, (size_t)cap, "%s", shown);
}

/* Split into arguments; "double quotes" group words with spaces */
static int split_args(char *s, char **argv)
{
    int argc = 0;
    while (*s && argc < MAX_ARGS) {
        while (*s == ' ') s++;
        if (!*s) break;
        if (*s == '"') {
            argv[argc++] = ++s;
            while (*s && *s != '"') s++;
        } else {
            argv[argc++] = s;
            while (*s && *s != ' ') s++;
        }
        if (*s) *s++ = '\0';
    }
    return argc;
}

static bool is(const char *a, const char *b) { return !_stricmp(a, b); }

static void cmd_help(Term *t)
{
    tprint(t,
        "Commands:\n"
        "  dir [path]          list a folder (also: ls)\n"
        "  cd [path]           change folder; 'cd ..' goes up\n"
        "  type <file>         show a text file (also: cat)\n"
        "  echo <text> [> f]   print text, or write it to a file\n"
        "  mkdir <name>        create a folder\n"
        "  del <name>          delete a file or empty folder (also: rm)\n"
        "  copy <src> <dst>    copy a file (also: cp)\n"
        "  start <app> [file]  open notepad, explorer, settings, calendar, browser\n"
        "  store install <name>  get a program from the App Store\n"
        "  store open          open the App Store window\n"
        "  store refresh       update the JSON app catalog\n"
        "  store close         close the App Store window\n"
        "  store updates       open the App Store's app updates\n"
        "  winget search|install|list|upgrade|uninstall  the Windows Package Manager\n"
        "  sudo <command>      run a program as administrator (UAC asks first)\n"
        "  mem  uptime  date  time  ver  whoami  sysinfo  dmesg\n"
        "  devices             the PCI devices and the driver each one has (also: lspci)\n"
        "  hwcheck             test the laptop drivers on modelled devices (codec, DSP, touchpad)\n"
        "  hwcheck mic [sleep] a modelled audio DSP as a live microphone array (then a sleep)\n"
        "  vol  sync           where drive C: is saved; save it now\n"
        "  install [disk]      install NovaOS on a disk (no disk: list them; with sudo)\n"
        "  update [install]    check for a newer NovaOS (and install it)\n"
        "  update channel [url]  where updates come from (with sudo to change it)\n"
        "  update open         open Settings' NovaOS Update page\n"
        "  systemreset /keep   reset this PC: remove apps and settings, keep your files (restarts; with sudo)\n"
        "  watchdog [test]     the hardware watchdog NovaOS uses (sudo watchdog test: let it reset the PC)\n"
        "  ipconfig [/all]     show the network configuration (sudo ipconfig /release6, /renew6: the DHCPv6 lease)\n"
        "  netsh interface ipv4 set address|dnsservers ...  set the address or DNS by hand or by dhcp (with sudo)\n"
        "  netsh wlan show interfaces | networks [mode=bssid]  the Wi-Fi adapters, the networks in range\n"
        "  netsh wlan connect name=SSID [key=PASSPHRASE] [user=NAME] | disconnect  join a Wi-Fi network (user=: WPA2/WPA3-Enterprise,\n"
        "                      user= without key=: with that user's certificate, EAP-TLS), or leave it\n"
        "  netsh advfirewall firewall add|delete|show rule ... | set allprofiles state on|off  the firewall's rules and profiles\n"
        "  ping [-4|-6] <host> [-n N]  test a connection (ICMP echo)\n"
        "  nslookup <host>     look up a host name (DNS)\n"
        "  wget <url> [url...] download web pages to C:\\Downloads\n"
        "  curl <url> [url...] fetch web pages and print them (curl --help)\n"
        "  certutil            list trusted root certificates\n"
        "  tasklist            list running programs\n"
        "  crashes [last]      list the crash reports; show the newest one\n"
        "  taskkill /PID <n>   close a program (/IM name.exe: every one of that name; /F: stop it at once)\n"
        "  <program> [args]    run a Windows program (C:\\Programs: hello, mandel,\n"
        "                      primes, guess, wc, crttest, filetest, crash, spin)\n"
        "  netsurf [url]       the NetSurf web browser (http, https)\n"
        "  sudo certutil -addstore root <file>   trust a CA certificate (PEM/DER)\n"
        "  sudo certutil [-p PASSWORD] -importpfx <file.pfx>  add a certificate and its key to the personal store\n"
        "  certutil -store my  list the personal certificates (Wi-Fi Enterprise's EAP-TLS signs in with them)\n"
        "  sudo certutil -delstore root|my <name>  remove an imported root, or a personal certificate and its key\n"
        "  cls                 clear the screen (also: clear, Ctrl+L)\n"
        "  exit                close this window\n"
        "Keys: Up/Down history, PgUp/PgDn scroll, Ctrl+C cancel.");
}

/* @v as "1,234,567" */
static void thousands(unsigned long long v, char *out)
{
    char tmp[32];
    int n = 0, k = 0;
    do { if (n && n % 3 == 0) tmp[k++] = ','; tmp[k++] = (char)('0' + v % 10); v /= 10; n++; } while (v);
    for (int i = 0; i < k; i++) out[i] = tmp[k - 1 - i];
    out[k] = 0;
}

static void cmd_dir(Term *t, const char *arg)
{
    WCHAR d[MAX_PATH], w[MAX_PATH + 2], label[64] = L"";
    if (!full(arg ? arg : ".", d) || attributes(d) == INVALID_FILE_ATTRIBUTES) { terr(t, NOT_FOUND); return; }
    if (!is_dir(d)) {                                    /* (a file: its folder) */
        WCHAR *slash = wcsrchr(d, '\\');
        slash[slash - d <= 2 ? 1 : 0] = 0;
    }
    swprintf(w, MAX_PATH + 2, L"%s%s*", d, d[wcslen(d) - 1] == '\\' ? L"" : L"\\");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w, &fd);
    if (h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_NOT_FOUND) { terr(t, "The disk could not be read."); return; }
    char path[T_PATH_MAX], name[MAX_PATH * 3];
    as_on_disk(d, path, sizeof(path));
    WCHAR root[] = { d[0], ':', '\\', 0 };
    GetVolumeInformationW(root, label, 64, NULL, NULL, NULL, NULL, 0);
    utf8(label, name, sizeof(name));
    if (name[0]) tprintf(t, " Volume in drive %c is %s", path[0], name);
    else tprintf(t, " Volume in drive %c has no label.", path[0]);
    tprintf(t, " Directory of %s\n", path);
    int files = 0, dirs = 0;
    unsigned long long bytes = 0;
    for (BOOL more = h != INVALID_HANDLE_VALUE; more; more = FindNextFileW(h, &fd)) {
        char col[32];
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { strcpy(col, "  <DIR>"); dirs++; }
        else {
            unsigned long long n = (unsigned long long)fd.nFileSizeHigh << 32 | fd.nFileSizeLow;
            snprintf(col, sizeof(col), "  %llu", n);
            files++;
            bytes += n;
        }
        utf8(fd.cFileName, name, sizeof(name));
        tprintf(t, "%-16s%s", col, name);
    }
    if (h != INVALID_HANDLE_VALUE) FindClose(h);
    ULARGE_INTEGER left;
    char b[32], f[32];
    if (!GetDiskFreeSpaceExW(root, &left, NULL, NULL)) left.QuadPart = 0;
    thousands(bytes, b);
    thousands(left.QuadPart, f);
    tprintf(t, "%16d File(s) %14s bytes", files, b);
    tprintf(t, "%16d Dir(s) %15s bytes free", dirs, f);
}

static void cmd_cd(Term *t, const char *arg)
{
    WCHAR d[MAX_PATH];
    if (!arg) {
        char path[T_PATH_MAX];
        current_folder(path, sizeof(path));
        tprint(t, path);
    } else if (!full(arg, d) || !is_dir(d) || !SetCurrentDirectoryW(d)) terr(t, NOT_FOUND);
}

static void cmd_type(Term *t, const char *arg)
{
    WCHAR p[MAX_PATH];
    if (!arg) { terr(t, SYNTAX); return; }
    if (!full(arg, p) || !is_file(p)) { terr(t, "The system cannot find the file specified."); return; }
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER size;
    char *buf = NULL;
    DWORD got = 0;
    bool ok = f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &size);
    if (ok && size.QuadPart < 0x40000000) buf = malloc((size_t)size.QuadPart + 1);
    ok = ok && buf && ReadFile(f, buf, (DWORD)size.QuadPart, &got, NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (ok) { buf[got] = 0; tprint(t, buf); }
    else terr(t, "The file could not be read.");
    free(buf);
}

static void cmd_mkdir(Term *t, const char *arg)
{
    WCHAR p[MAX_PATH];
    if (!arg) { terr(t, SYNTAX); return; }
    if (full(arg, p) && attributes(p) != INVALID_FILE_ATTRIBUTES) terr(t, "A file or folder with that name already exists.");
    else if (!full(arg, p) || !CreateDirectoryW(p, NULL)) terr(t, "The folder could not be created.");
}

static void cmd_del(Term *t, const char *arg)
{
    WCHAR p[MAX_PATH], here[MAX_PATH];
    if (!arg) { terr(t, SYNTAX); return; }
    if (!full(arg, p) || attributes(p) == INVALID_FILE_ATTRIBUTES) { terr(t, "Could not find it."); return; }
    if (wcslen(p) <= 3 || (GetCurrentDirectoryW(MAX_PATH, here) && !_wcsicmp(p, here))) {
        terr(t, "Cannot delete the current folder.");
        return;
    }
    if (is_dir(p) ? RemoveDirectoryW(p) : DeleteFileW(p)) return;
    DWORD e = GetLastError();
    terr(t, e == ERROR_DIR_NOT_EMPTY ? "The folder is not empty."
          : e == ERROR_ACCESS_DENIED ? "Access is denied."
                                     : "It is in use (open in a window or a program).");
}

/* copy <source> <destination>: the destination may be a folder */
static void cmd_copy(Term *t, const char *src, const char *dst)
{
    WCHAR from[MAX_PATH], to[MAX_PATH], folder[MAX_PATH];
    if (!src || !dst) { terr(t, "Usage: copy <source> <destination>"); return; }
    if (!full(src, from) || attributes(from) == INVALID_FILE_ATTRIBUTES) { terr(t, "Could not find the source file."); return; }
    if (is_dir(from)) { terr(t, "Folders cannot be copied."); return; }
    bool ok = full(dst, to);
    if (ok && is_dir(to)) {
        size_t n = wcslen(to);
        const WCHAR *name = wcsrchr(from, '\\');
        ok = n + wcslen(name) < MAX_PATH;
        if (ok) wcscpy(to + n - (to[n - 1] == '\\'), name);
    } else if (ok) {                                     /* "folder\newname" */
        wcscpy(folder, to);
        WCHAR *slash = wcsrchr(folder, '\\');
        slash[1] = 0;
        ok = is_dir(folder);
    }
    if (!ok) { terr(t, "The destination folder does not exist."); return; }
    if (!_wcsicmp(from, to)) { terr(t, "The file cannot be copied onto itself."); return; }
    if (is_dir(to)) { terr(t, "A folder with that name is in the way."); return; }
    if (!CopyFileW(from, to, FALSE)) { terr(t, "Could not write the copy."); return; }
    tprint(t, "        1 file(s) copied.");
}

/* -----------------------------------------------------------------------
 * Programs and apps
 * ----------------------------------------------------------------------- */
bool AppByName(const char *name, int *app);                /* novaui.dll's (appinfo.h) */

/* What a double click on the desktop does with a file or folder, or an app
 * by name ("nova-app:calendar"); false if there is no such thing */
static bool shell_open(const char *scheme, const char *what)
{
    char q[1024];
    int n = snprintf(q, sizeof(q), "%s%s", scheme, what);
    return n > 0 && n < (int)sizeof(q) && NtNovaGuiCtl(0, CTL_SHELL_OPEN, 0, q);
}

static bool open_path(const WCHAR *p)
{
    char s[T_PATH_MAX];
    utf8(p, s, sizeof(s));
    return shell_open("", s);
}

/* Find a program by name: a path, or a bare name searched for in the
 * current folder, C:\Programs and C:\Windows\System32 (".com", then ".exe",
 * added if missing, as cmd's PATHEXT has them), then as
 * C:\Programs\NAME\NAME.exe */
static bool find_program(const char *name, WCHAR *out)
{
    static const char *const dirs[] = { "", "C:\\Programs\\", "C:\\Windows\\System32\\" }, *const ends[] = { "", ".com", ".exe" };
    bool has_ext = strchr(name, '.') != NULL, path = strchr(name, '\\') || strchr(name, '/') || strchr(name, ':');
    char buf[T_PATH_MAX];
    for (int d = 0; d < (path ? 1 : 3); d++)
        for (int e = 0; e < (has_ext ? 1 : 3); e++)
            if (snprintf(buf, sizeof(buf), "%s%s%s", dirs[d], name, ends[e]) < (int)sizeof(buf) && full(buf, out) && is_file(out))
                return true;
    /* programs installed in a folder of their own */
    if (path || has_ext || strlen(name) >= 64) return false;
    snprintf(buf, sizeof(buf), "C:\\Programs\\%s\\%s.exe", name, name);
    return full(buf, out) && is_file(out);
}

static void run_program(Term *t, const WCHAR *exe, const char *cmdline, bool sudo)
{
    char p[T_PATH_MAX];
    utf8(exe, p, sizeof(p));
    term_run(t, p, cmdline, sudo);
}

/* A program of C:\Windows\System32, whatever the current folder holds */
static void run_system(Term *t, const char *name, const char *cmdline, bool sudo)
{
    char path[64];
    WCHAR exe[MAX_PATH];
    snprintf(path, sizeof(path), "C:\\Windows\\System32\\%s", name);
    if (full(path, exe) && is_file(exe)) run_program(t, exe, cmdline, sudo);
    else tprintf(t, "%s is missing.", name);
}

/* A program on its own, with no console: @argv's words as its command line */
static void start_detached(Term *t, WCHAR *exe, int argc, char **argv)
{
    size_t cap = 1;
    for (int i = 0; i < argc; i++) cap += strlen(argv[i]) + 3;
    char *line = malloc(cap);
    WCHAR *w = malloc(cap * sizeof(*w));
    if (line && w) {
        size_t n = 0;
        for (int i = 0; i < argc; i++) {
            const char *q = strchr(argv[i], ' ') ? "\"" : "";
            n += (size_t)snprintf(line + n, cap - n, "%s%s%s%s", i ? " " : "", q, argv[i], q);
        }
        wide(line, w, (int)cap);
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        UiFreshEnvironment();
        if (CreateProcessW(exe, w, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else terr(t, "The program could not be started.");
    } else terr(t, "Not enough memory.");
    free(line);
    free(w);
}

/* The apps' names: as commands, and after "start" */
static bool is_explorer(const char *c) { return is(c, "explorer") || is(c, "files"); }
static bool is_settings(const char *c) { return is(c, "settings") || is(c, "control"); }

/* An app by name with the document, folder or page it opens (@arg, or
 * NULL); false if @name is no app's */
static bool start_app(Term *t, const char *name, const char *arg)
{
    WCHAR p[MAX_PATH];
    if (arg && is_settings(name)) { shell_open("ms-settings:", arg); return true; }   /* "settings display" */
    if (arg && (is(name, "notepad") || is_explorer(name))) {
        bool ok = full(arg, p);
        if (ok && is(name, "notepad") && attributes(p) == INVALID_FILE_ATTRIBUTES) {   /* a new document */
            HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
            if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        }
        if (ok && is_explorer(name) && is_file(p)) {
            WCHAR *slash = wcsrchr(p, '\\');
            slash[slash - p <= 2 ? 1 : 0] = 0;
        }
        if (!ok || !open_path(p)) terr(t, "The system cannot find the file specified.");
        return true;
    }
    for (const char *c = name; *c; c++) if ((*c | 0x20) < 'a' || (*c | 0x20) > 'z') return false;
    int app;
    return AppByName(name, &app) && shell_open("nova-app:", name);
}

static bool ends(const char *s, const char *end)
{
    size_t n = strlen(s), k = strlen(end);
    return n > k && is(s + n - k, end);
}

static void cmd_start(Term *t, int argc, char **argv)
{
    static const char usage[] = "Usage: start notepad|explorer|settings|calendar|browser|terminal|PROGRAM [file|args]";
    WCHAR p[MAX_PATH];
    if (argc < 2) { terr(t, usage); return; }
    const char *what = argv[1];
    if (!_strnicmp(what, "ms-settings:", 12)) { shell_open("ms-settings:", what + 12); return; }
    if (start_app(t, what, argc > 2 ? argv[2] : NULL)) return;
    /* a document, folder, shortcut or package */
    bool program = ends(what, ".exe") || ends(what, ".com");
    if (!program && (argc == 2 || ends(what, ".msi")) && full(what, p) && attributes(p) != INVALID_FILE_ATTRIBUTES) { open_path(p); return; }
    if (find_program(what, p)) start_detached(t, p, argc - 1, argv + 1);
    else terr(t, usage);
}

/* The commands nova.exe has (userland/programs/nova.c), run by their own names */
static bool nova_command(const char *c)
{
    static const char *const names[] = { "mem", "devices", "lspci", "dmesg", "crashes", "vol", "sync", "update", "install",
                                         "systemreset", "watchdog", "hwcheck", "usbcheck", "profile", "trace",
                                         "sysinfo", "neofetch", "uptime" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (is(c, names[i])) return true;
    return false;
}

/* Pipes, redirections and command chains (| < > & && ||) outside quotes:
 * the line is for the command interpreter */
static bool needs_shell(const char *s)
{
    bool q = false;
    for (; *s; s++) {
        if (*s == '"') q = !q;
        else if (!q && (*s == '|' || *s == '<' || *s == '>' || *s == '&')) return true;
    }
    return false;
}

/* A batch file named by the first word (with or without .bat/.cmd) */
static bool is_batch(const char *s)
{
    char first[T_PATH_MAX - 8], buf[T_PATH_MAX];
    WCHAR p[MAX_PATH];
    size_t k = 0;
    bool q = false;
    for (; *s && (q || *s != ' ') && k < sizeof(first) - 1; s++) {
        if (*s == '"') q = !q;
        else first[k++] = *s;
    }
    first[k] = 0;
    if (!k) return false;
    if (ends(first, ".bat") || ends(first, ".cmd")) return full(first, p) && is_file(p);
    for (int i = 0; i < 2; i++) {
        snprintf(buf, sizeof(buf), "%s%s", first, i ? ".cmd" : ".bat");
        if (full(buf, p) && is_file(p)) return true;
    }
    return false;
}

/* "@before@line", run as a program of System32 */
static void run_with(Term *t, const char *program, const char *before, const char *line, bool sudo)
{
    size_t cap = strlen(before) + strlen(line) + 1;
    char *all = malloc(cap);
    if (!all) { terr(t, "Not enough memory."); return; }
    snprintf(all, cap, "%s%s", before, line);
    run_system(t, program, all, sudo);
    free(all);
}

/* "sudo COMMAND": COMMAND's program runs as administrator once UAC's
 * prompt agrees, in this window, as Windows 11's sudo does inline */
static char *sudo_rest(char *line)
{
    if (_strnicmp(line, "sudo", 4) || (line[4] && line[4] != ' ')) return NULL;
    line += 4;
    while (*line == ' ') line++;
    return line;
}

/* The commands here that change files: this program has the user's own
 * rights, so with sudo the command interpreter does them */
static bool file_command(const char *c)
{
    static const char *const names[] = { "copy", "cp", "del", "rm", "rmdir", "mkdir", "md", "type", "cat", "dir" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (is(c, names[i])) return true;
    return false;
}

static void run_line(Term *t, char *cmdline, const char *original, bool sudo)
{
    if (needs_shell(original) || is_batch(original)) { run_with(t, "cmd.exe", "cmd.exe /d /c ", original, sudo); return; }
    char *argv[MAX_ARGS];
    int argc = split_args(cmdline, argv);
    if (!argc) return;
    if (sudo && file_command(argv[0])) { run_with(t, "cmd.exe", "cmd.exe /d /c ", original, true); return; }
    const char *a1 = argc > 1 ? argv[1] : NULL;
    const char *c  = argv[0];
    WCHAR exe[MAX_PATH];
    SYSTEMTIME now;
    GetLocalTime(&now);

    if      (is(c, "help") || is(c, "?"))       cmd_help(t);
    else if (is(c, "dir") || is(c, "ls"))       cmd_dir(t, a1);
    else if (is(c, "cd") || is(c, "chdir"))     cmd_cd(t, a1);
    else if (is(c, "cd.."))                     cmd_cd(t, "..");
    else if (is(c, "type") || is(c, "cat"))     cmd_type(t, a1);
    else if (is(c, "echo"))                     tprint(t, original + 4 + (original[4] == ' '));   /* (as typed, however many words) */
    else if (is(c, "mkdir") || is(c, "md"))     cmd_mkdir(t, a1);
    else if (is(c, "del") || is(c, "rm") || is(c, "rmdir")) cmd_del(t, a1);
    else if (is(c, "copy") || is(c, "cp"))      cmd_copy(t, a1, argc > 2 ? argv[2] : NULL);
    else if (is(c, "date")) tprintf(t, "The current date is: %04u-%02u-%02u", now.wYear, now.wMonth, now.wDay);
    else if (is(c, "time")) tprintf(t, "The current time is: %02u:%02u:%02u", now.wHour, now.wMinute, now.wSecond);
    else if (is(c, "ver")) {
        char v[32];
        SysVersion(v, sizeof(v));
        tprintf(t, "NovaOS [Version %s]", v);
    }
    else if (is(c, "start") || is(c, "open"))   cmd_start(t, argc, argv);
    else if (is(c, "store"))                    run_system(t, "store.exe", original, sudo);
    else if (nova_command(c))                   run_with(t, "nova.exe", "nova ", original, sudo);
    else if (is(c, "cls") || is(c, "clear"))    term_clear(t);
    else if (is(c, "exit"))                     term_close(t);
    else if (start_app(t, c, a1))               {}                           /* "notepad file.txt" */
    else if (find_program(c, exe))              run_program(t, exe, original, sudo);
    else {
        char msg[T_COLS + 64];
        snprintf(msg, sizeof(msg), "'%s' is not recognized as a command. Type 'help'.", c);
        terr(t, msg);
    }
}

void command_line(Term *t, char *line)
{
    while (*line == ' ') line++;
    char *rest = sudo_rest(line);
    if (rest && !*rest) { terr(t, "Usage: sudo <command>  (runs it as administrator, after UAC's prompt)"); return; }
    if (rest) line = rest;
    char *original = _strdup(line);             /* (the line as typed, for programs) */
    if (!original) { terr(t, "Not enough memory."); return; }
    run_line(t, line, original, rest != NULL);
    free(original);
}
