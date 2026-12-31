/*
 * novaupdate.exe — the update service ("NovaUpdate")
 *
 * NovaOS updates itself from an update channel (docs/updates.md): a small
 * text file on a web server (HKLM\SOFTWARE\NovaOS\Update "Channel"; the
 * GitHub release's novaos-update.txt by default) that names the newest
 * version and its files:
 *
 *     NovaOS update 1
 *     version 0.1.1
 *     kernel kernel.elf 41234567 <SHA-256 in hex>
 *     loader bootx64.efi 77455 <SHA-256 in hex>
 *     notes One line about the release
 *     signature ed25519 <public key> <signature of the lines above>
 *
 * (file names are relative to the channel's URL, or full URLs;
 * tools/mkupdate.py writes it).  With a key built in (novaupdate/key.h),
 * only a channel signed with it is used.
 *
 * The service does nothing until a program asks it to (novaupdate.h):
 * Settings' NovaOS Update page, or `update` in the Terminal.  A check or an
 * install runs on a thread of its own, one at a time, and anyone may ask
 * how it goes meanwhile.  The files go to C:\Windows\SoftwareDistribution\
 * Download, where only administrators write, and the kernel stages them for
 * the next restart if they are what the channel names (kernel/fs/update.h).
 */
#include "fetch.h"
#include <winsvc.h>
#include <winternl.h>
#include <novasys.h>
#include <novaupdate.h>
#include <stdarg.h>
#include <stdbool.h>
#include "monocypher-ed25519.h"
#include "novaupdate/key.h"

_Static_assert(sizeof(UPDATE_SIGNING_KEY) == 1 || sizeof(UPDATE_SIGNING_KEY) == 65,
               "UPDATE_SIGNING_KEY (novaupdate/key.h) is 64 hex digits or empty");

#define DEFAULT_CHANNEL "https://github.com/dean-plude/NovaOS/releases/latest/download/novaos-update.txt"
#define FOLDER          "C:\\Windows\\SoftwareDistribution"
#define DOWNLOADS       FOLDER "\\Download"
#define CHANNEL_MAX     (64 * 1024)
#define FILE_MAX_BYTES  (1024ull << 20)

typedef struct {
    char               url[1024];
    unsigned long long size;
    BYTE               sha[32];
    bool               present;
} File;

static CRITICAL_SECTION g_lock;             /* g_up */
static NovaUpdate g_up;
static File g_kernel, g_loader;             /* what the last check found (the worker's) */
static char g_checked[512];                 /* the channel it read */

static SERVICE_STATUS_HANDLE g_status;
static SERVICE_STATUS g_st;

/* -----------------------------------------------------------------------
 * The status
 * ----------------------------------------------------------------------- */
static void say(const char *fmt, ...)
{
    char line[600], out[620];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    snprintf(out, sizeof(out), "[UPDATE] %s\n", line);
    OutputDebugStringA(out);
}

static void set_state(UpdateState s)
{
    EnterCriticalSection(&g_lock);
    g_up.state = s;
    LeaveCriticalSection(&g_lock);
}

static void step(const char *fmt, ...)
{
    char text[sizeof(g_up.step)];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    say("%s", text);
    EnterCriticalSection(&g_lock);
    memcpy(g_up.step, text, sizeof(text));
    LeaveCriticalSection(&g_lock);
}

static bool fail(const char *fmt, ...)
{
    char text[sizeof(g_up.error)];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    say("Failed: %s", text);
    EnterCriticalSection(&g_lock);
    memcpy(g_up.error, text, sizeof(text));
    g_up.state = UPDATE_FAILED;
    LeaveCriticalSection(&g_lock);
    return false;
}

static NovaSysUpdate kernel_says(void)
{
    NovaSysUpdate k;
    memset(&k, 0, sizeof(k));
    NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_UPDATE, &k);
    return k;
}

static const char *this_version(void)
{
    static NovaSysInfo info;
    if (!info.version[0]) NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_INFO, &info);
    return info.version;
}

static void get_channel(char *out, DWORD cap)
{
    HKEY k;
    DWORD n = cap - 1;
    memset(out, 0, cap);
    if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, UPDATE_KEY, 0, KEY_READ, &k)) {
        if (RegQueryValueExA(k, "Channel", NULL, NULL, (BYTE *)out, &n)) out[0] = 0;
        RegCloseKey(k);
    }
    if (!out[0]) snprintf(out, cap, "%s", DEFAULT_CHANNEL);
}

/* The next dot-separated number of @p (*p moves past it and its dot);
 * -1 at the end or at a '-' suffix */
static long part(const char **p)
{
    if (!**p || **p == '-') return -1;
    long n = 0;
    while (**p >= '0' && **p <= '9') n = n * 10 + (*(*p)++ - '0');
    while (**p && **p != '.' && **p != '-') (*p)++;   /* (anything else in a part is ignored) */
    if (**p == '.') (*p)++;
    return n;
}

/* The rolling build of main is stamped "0.1.0+dev.20261004125600" (its
 * commit's UTC time, .github/workflows/ci.yml): part() skips the "+dev"
 * and reads the time as a fourth number, so it is newer than 0.1.0 and
 * than the dev builds before it, and older than 0.1.1 (as in every 0.1.0
 * kernel already installed, which compare the same way) */
/* -1, 0 or 1 as version @a is older than, the same as or newer than @b
 * ("0.1.10" > "0.1.9"; "0.1.1-test" < "0.1.1" < "0.1.1.1"; "0.1" = "0.1.0") */
static int version_compare(const char *a, const char *b)
{
    for (;;) {
        long x = part(&a), y = part(&b);
        if (x < 0 && y < 0) break;
        if (x < 0) x = 0;                            /* (a missing part is 0: "0.1" is "0.1.0") */
        if (y < 0) y = 0;
        if (x != y) return x < y ? -1 : 1;
    }
    /* the numbers are equal: a pre-release ("-test", "-rc1") comes before the release */
    int sa = *a == '-', sb = *b == '-';
    if (sa != sb) return sa ? -1 : 1;
    if (!sa) return 0;
    int c = strcmp(a, b);
    return c < 0 ? -1 : c > 0;
}

/* -----------------------------------------------------------------------
 * Downloading
 * ----------------------------------------------------------------------- */
/* GET @url, up to @max bytes, into @buf or the file @to: how many bytes, or
 * -1 with the error set.  @before: what g_up.got counted before it (-1: do
 * not count) */
static long long get(const char *url, char *buf, const char *to, unsigned long long max, long long before)
{
    static char piece[64 * 1024];           /* (the one worker) */
    FetchOptions o = { .redirects = 8, .agent = "NovaOS-Update" };
    char host[256], why[96];
    const char *h = strstr(url, "://");
    h = h ? h + 3 : url;
    snprintf(host, sizeof(host), "%.*s", (int)strcspn(h, "/?#:"), h);
    Fetch f;
    DWORD e;
    /* Just after a start the network may not have an address yet: half a minute more */
    ULONGLONG until = GetTickCount64() < 180000 ? GetTickCount64() + 30000 : 0;
    for (;;) {
        e = fetch_open(&f, url, &o);
        if ((e != ERROR_WINHTTP_NAME_NOT_RESOLVED && e != ERROR_WINHTTP_CANNOT_CONNECT) || GetTickCount64() >= until) break;
        fetch_close(&f);
        Sleep(1000);
    }
    long long got = -1;
    if (e == ERROR_WINHTTP_NAME_NOT_RESOLVED) fail("Could not find %s.", host);
    else if (e) fail("Downloading from %s failed: %s.", host, fetch_error(e, why, sizeof(why)));
    else if (f.status != 200) fail("%s replied %lu to %s.", host, f.status, url);
    else {
        HANDLE out = to ? CreateFileA(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL) : NULL;
        if (out == INVALID_HANDLE_VALUE) fail("The update could not be saved to " DOWNLOADS ".");
        else for (unsigned long long at = 0;;) {
            DWORD n = 0, put;
            e = fetch_read(&f, piece, sizeof(piece), &n);
            if (e) { fail("Downloading from %s failed: %s.", host, fetch_error(e, why, sizeof(why))); break; }
            if (!n) { got = (long long)at; break; }
            if (at + n > max) { fail("%s sent more than the update channel says.", host); break; }
            if (!out) memcpy(buf + at, piece, n);
            else if (!WriteFile(out, piece, n, &put, NULL) || put != n) {
                fail("There is not enough room on drive C: for the update.");
                break;
            }
            at += n;
            if (before >= 0) {
                EnterCriticalSection(&g_lock);
                g_up.got = (unsigned long long)before + at;
                LeaveCriticalSection(&g_lock);
            }
        }
        if (out && out != INVALID_HANDLE_VALUE) CloseHandle(out);
    }
    fetch_close(&f);
    return got;
}

/* -----------------------------------------------------------------------
 * The channel
 * ----------------------------------------------------------------------- */
static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* @n bytes from 2*@n hex digits: false if they are not */
static bool unhex(const char *hex, BYTE *out, int n)
{
    for (int i = 0; i < n; i++) {
        int hi = hexval(hex[2 * i]), lo = hi < 0 ? -1 : hexval(hex[2 * i + 1]);
        if (lo < 0) return false;
        out[i] = (BYTE)(hi << 4 | lo);
    }
    return true;
}

/* The keys a channel may be signed with: the one built in (key.h) and, in
 * QEMU, the one its host gives (the self-tests' key).  The count. */
static int trusted_keys(BYTE keys[2][32])
{
    int n = 0;
    if (unhex(UPDATE_SIGNING_KEY, keys[n], 32)) n++;
    NovaSysUpdate k = kernel_says();
    if (unhex(k.test_key, keys[n], 32)) {
        say("Also trusting the update signing key QEMU's host gave (%.16s...)", k.test_key);
        n++;
    }
    return n;
}

/* The channel file's last line, "signature ed25519 PUBLIC-KEY SIGNATURE",
 * signs every byte before it.  With a key to check it against, the
 * channel is used only when it is signed with that key: false (with the
 * error set) otherwise.  *signed_len is how much of @body to read (what
 * comes after the signature is not). */
static bool check_signature(const char *body, size_t len, size_t *signed_len)
{
    size_t at = len;
    for (size_t i = 0; i < len; ) {
        if (len - i >= 10 && !memcmp(body + i, "signature ", 10)) { at = i; break; }
        while (i < len && body[i] != '\n') i++;
        i++;
    }
    *signed_len = at;
    BYTE keys[2][32];
    int nkeys = trusted_keys(keys);
    if (!nkeys) {
        say("No update signing key is built in: the channel's signature is not checked");
        return true;
    }
    if (at == len) return fail("The update channel is not signed, and this NovaOS installs only signed updates.");
    const char *line = body + at;
    BYTE key[32], sig[64];
    if (len - at < 18 + 64 + 1 + 128 || memcmp(line, "signature ed25519 ", 18) ||
        !unhex(line + 18, key, 32) || line[18 + 64] != ' ' || !unhex(line + 18 + 65, sig, 64))
        return fail("The update channel's signature line is malformed.");
    int k = 0;
    while (k < nkeys && memcmp(keys[k], key, 32)) k++;
    if (k == nkeys) return fail("The update channel is signed with a key this NovaOS does not trust (%.16s...).", line + 18);
    if (crypto_ed25519_check(sig, key, (const BYTE *)body, at))
        return fail("The update channel's signature is not valid: the file was changed after it was signed.");
    say("The channel's signature is good (key %.16s...)", line + 18);
    return true;
}

/* "NAME SIZE SHA256" of a file; its name is relative to the channel's URL
 * (or a full URL): false if malformed */
static bool parse_file(const char *channel, char *rest, File *f)
{
    char *p = strchr(rest, ' '), *end;
    if (!p) return false;
    *p++ = 0;
    if (*p < '0' || *p > '9') return false;
    f->size = _strtoui64(p, &end, 10);
    while (*end == ' ') end++;
    if (!unhex(end, f->sha, 32)) return false;
    size_t base = strcspn(channel, "?");
    while (base && channel[base - 1] != '/') base--;
    if (strstr(rest, "://")) base = 0;
    snprintf(f->url, sizeof(f->url), "%.*s%s", (int)base, channel, rest);
    f->present = true;
    return f->size > 0;
}

/* The channel's file: the version, the files and notes into the status;
 * false (with the error set) if it is not one */
static bool parse_channel(const char *channel, const char *body, size_t len)
{
    char version[sizeof(g_up.version)] = "", notes[sizeof(g_up.notes)] = "", line[1200];
    bool header = false;
    memset(&g_kernel, 0, sizeof(g_kernel));
    memset(&g_loader, 0, sizeof(g_loader));
    for (size_t i = 0; i < len; i++) {
        size_t n = 0;
        for (; i < len && body[i] != '\n'; i++)
            if (n < sizeof(line) - 1 && body[i] != '\r') line[n++] = body[i];
        line[n] = 0;
        char *rest = line + strcspn(line, " ");
        if (*rest) *rest++ = 0;
        while (*rest == ' ') rest++;
        if (!header) {
            if (strcmp(line, "NovaOS") || strncmp(rest, "update 1", 8)) break;
            header = true;
        } else if (!strcmp(line, "version")) snprintf(version, sizeof(version), "%s", rest);
        else if (!strcmp(line, "notes")) snprintf(notes, sizeof(notes), "%s", rest);
        else if (!strcmp(line, "kernel") && !parse_file(channel, rest, &g_kernel))
            return fail("The update channel's kernel line is malformed.");
        else if (!strcmp(line, "loader") && !parse_file(channel, rest, &g_loader))
            return fail("The update channel's loader line is malformed.");
        /* (other lines: for later versions of the format) */
    }
    if (!header) return fail("%s is not a NovaOS update channel.", channel);
    if (!version[0] || !g_kernel.present) return fail("The update channel names no version or kernel.");
    if (g_kernel.size > FILE_MAX_BYTES || g_loader.size > FILE_MAX_BYTES) return fail("The update is too large to download.");
    EnterCriticalSection(&g_lock);
    memcpy(g_up.version, version, sizeof(version));
    memcpy(g_up.notes, notes, sizeof(notes));
    g_up.size = g_kernel.size + g_loader.size;
    LeaveCriticalSection(&g_lock);
    return true;
}

static bool check(void)
{
    static char body[CHANNEL_MAX];
    char channel[512];
    get_channel(channel, sizeof(channel));
    snprintf(g_checked, sizeof(g_checked), "%s", channel);
    set_state(UPDATE_CHECKING);
    say("Checking %s (this is NovaOS %s)", channel, this_version());
    long long got = get(channel, body, NULL, sizeof(body), -1);
    size_t len;
    if (got < 0 || !check_signature(body, (size_t)got, &len) || !parse_channel(channel, body, len)) return false;
    if (version_compare(g_up.version, this_version()) <= 0) {
        say("NovaOS %s is up to date (the channel has %s)", this_version(), g_up.version);
        set_state(UPDATE_CURRENT);
        return true;
    }
    say("NovaOS %s is available (%llu KB): %s", g_up.version, g_up.size >> 10, g_up.notes);
    set_state(UPDATE_AVAILABLE);
    return true;
}

/* -----------------------------------------------------------------------
 * Installing
 * ----------------------------------------------------------------------- */
static bool download(const File *f, const char *what, const char *to, unsigned long long before)
{
    step("Downloading the %s (%llu KB)", what, f->size >> 10);
    long long got = get(f->url, NULL, to, f->size, (long long)before);
    if (got >= 0 && (unsigned long long)got != f->size)
        return fail("The downloaded %s is not the one the channel names (%lld bytes, expected %llu).", what, got, f->size);
    return got >= 0;
}

static void install(void)
{
    static NovaSysStage q;
    memset(&q, 0, sizeof(q));
    snprintf(q.kernel, sizeof(q.kernel), DOWNLOADS "\\kernel.elf");
    if (g_loader.present) snprintf(q.loader, sizeof(q.loader), DOWNLOADS "\\bootx64.efi");
    snprintf(q.version, sizeof(q.version), "%s", g_up.version);
    memcpy(q.kernel_sha256, g_kernel.sha, 32);
    memcpy(q.loader_sha256, g_loader.sha, 32);
    CreateDirectoryA(FOLDER, NULL);
    CreateDirectoryA(DOWNLOADS, NULL);
    set_state(UPDATE_DOWNLOADING);
    if (download(&g_kernel, "new kernel", q.kernel, 0) &&
        (!g_loader.present || download(&g_loader, "new boot loader", q.loader, g_kernel.size))) {
        step("Writing the update to the EFI System Partition");
        if (NtNovaGuiCtl(0, SYSTEM_CTL, SYSTEM_CTL_UPDATE_STAGE, &q)) {
            step("The update is ready: restart NovaOS to finish it");
            set_state(UPDATE_READY);
        } else fail("%s", q.error[0] ? q.error : "The update could not be written.");
    }
    DeleteFileA(q.kernel);
    if (q.loader[0]) DeleteFileA(q.loader);
}

static DWORD WINAPI worker(LPVOID arg)
{
    if (!arg) check();
    else {
        /* the check first unless it just found this (and from this channel) */
        char channel[512];
        get_channel(channel, sizeof(channel));
        bool ok = (g_up.version[0] && !strcmp(channel, g_checked) && version_compare(g_up.version, this_version()) > 0 && g_kernel.present) || check();
        if (ok && version_compare(g_up.version, this_version()) <= 0) fail("There is no newer NovaOS than %s.", this_version());
        else if (ok) install();
    }
    EnterCriticalSection(&g_lock);
    g_up.busy = 0;                                       /* (last: the state is final) */
    LeaveCriticalSection(&g_lock);
    return 0;
}

/* -----------------------------------------------------------------------
 * The pipe
 * ----------------------------------------------------------------------- */
static void begin(bool with_install)
{
    NovaSysUpdate k = kernel_says();
    if (k.live[0]) {
        fail("NovaOS is running from its installation %s: install it first (a newer build is a new %s).", k.live, k.live);
        return;
    }
    EnterCriticalSection(&g_lock);
    bool go = !g_up.busy && !k.ready[0];                 /* (a staged one waits for the restart) */
    if (go) {
        g_up.busy = 1;
        g_up.state = with_install ? UPDATE_DOWNLOADING : UPDATE_CHECKING;
        g_up.error[0] = g_up.step[0] = 0;
        g_up.got = 0;
    }
    LeaveCriticalSection(&g_lock);
    HANDLE t = go ? CreateThread(NULL, 0, worker, (LPVOID)(ULONG_PTR)with_install, 0, NULL) : NULL;
    if (t) CloseHandle(t);
    else if (go) {
        fail("Could not start the updater.");
        g_up.busy = 0;
    }
}

/* The program at the other end may have things done: not one of low
 * integrity (a browser's sandbox) */
static bool may_ask(HANDLE pipe)
{
    ULONG pid = 0;
    BYTE label[64];
    DWORD n;
    HANDLE t = NULL, p = GetNamedPipeClientProcessId(pipe, &pid) ? OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid) : NULL;
    bool ok = false;
    if (p && OpenProcessToken(p, TOKEN_QUERY, &t) && GetTokenInformation(t, TokenIntegrityLevel, label, sizeof(label), &n)) {
        PSID sid = *(PSID *)label;                       /* TOKEN_MANDATORY_LABEL */
        ok = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1) >= 0x2000;   /* medium */
    }
    if (t) CloseHandle(t);
    if (p) CloseHandle(p);
    return ok;
}

static void answer(HANDLE pipe)
{
    BYTE what;
    DWORD n = 0;
    for (int i = 0; i < 100 && PeekNamedPipe(pipe, NULL, 0, NULL, &n, NULL) && !n; i++) Sleep(10);   /* (one that says nothing: a second) */
    if (!n || !ReadFile(pipe, &what, 1, &n, NULL) || n != 1) return;
    if ((what == UPDATE_ASK_CHECK || what == UPDATE_ASK_INSTALL) && may_ask(pipe)) begin(what == UPDATE_ASK_INSTALL);
    NovaSysUpdate k = kernel_says();
    NovaUpdate u;
    EnterCriticalSection(&g_lock);
    u = g_up;
    LeaveCriticalSection(&g_lock);
    if (k.ready[0] && !u.busy) {                         /* (staged before this service was started again, maybe) */
        u.state = UPDATE_READY;
        snprintf(u.version, sizeof(u.version), "%s", k.ready);
    }
    snprintf(u.notice, sizeof(u.notice), "%s", k.notice);
    get_channel(u.channel, sizeof(u.channel));
    WriteFile(pipe, &u, sizeof(u), &n, NULL);
    FlushFileBuffers(pipe);
}

static DWORD WINAPI serve(LPVOID arg)
{
    (void)arg;
    HANDLE p = CreateNamedPipeA(UPDATE_PIPE, PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                                PIPE_UNLIMITED_INSTANCES, sizeof(NovaUpdate), 16, 0, NULL);
    if (p == INVALID_HANDLE_VALUE) { say("No pipe (error %lu)", GetLastError()); return 1; }
    for (;;) {
        if (ConnectNamedPipe(p, NULL) || GetLastError() == ERROR_PIPE_CONNECTED) answer(p);
        else Sleep(100);
        DisconnectNamedPipe(p);
    }
}

/* -----------------------------------------------------------------------
 * The service
 * ----------------------------------------------------------------------- */
static void report(DWORD state)
{
    g_st.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_st.dwCurrentState = state;
    g_st.dwControlsAccepted = 0;
    SetServiceStatus(g_status, &g_st);
}

static DWORD WINAPI handler(DWORD control, DWORD type, LPVOID data, LPVOID ctx)
{
    (void)type; (void)data; (void)ctx;
    return control == SERVICE_CONTROL_INTERROGATE ? 0 : ERROR_CALL_NOT_IMPLEMENTED;
}

static void WINAPI service_main(DWORD argc, LPWSTR *argv)
{
    (void)argc;
    g_status = RegisterServiceCtrlHandlerExW(argv[0], handler, NULL);
    InitializeCriticalSection(&g_lock);
    for (int i = 0; i < 3; i++) CloseHandle(CreateThread(NULL, 0, serve, NULL, 0, NULL));
    report(SERVICE_RUNNING);
    say("NovaUpdate service running");
    serve(NULL);
}

int main(void)
{
    SERVICE_TABLE_ENTRYW table[] = { { (LPWSTR)L"NovaUpdate", service_main }, { NULL, NULL } };
    if (StartServiceCtrlDispatcherW(table)) return 0;
    printf("novaupdate: the NovaOS Update service; the service control manager starts it (error %lu)\n",
           (unsigned long)GetLastError());
    return 1;
}
