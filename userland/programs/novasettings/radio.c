/*
 * radio.c — Settings' Wi-Fi and Bluetooth (sys.h): each has one thread at a
 * time for what takes seconds, so the window goes on drawing
 */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>
#include "sys.h"

/* -----------------------------------------------------------------------
 * Wi-Fi (novawlan.h, as wlanapi.dll and netsh ask)
 * ----------------------------------------------------------------------- */
enum { IDLE, RUNNING, ENDED };

static volatile LONG   g_wlan;                             /* IDLE, RUNNING or ENDED */
static int             g_wlan_op, g_wlan_result;
static NovaWlanConnect g_join;
static NovaWlanBss     g_found[NOVAWLAN_MAX_BSS];

static void wlan_run(void *arg)
{
    (void)arg;
    int r;
    if (g_wlan_op == NOVAWLAN_SCAN) {
        r = (int)NtNovaSockCtl(0, NOVAWLAN_SCAN, NOVAWLAN_MAX_BSS << 8, g_found);
    } else {
        r = (int)NtNovaSockCtl(0, (ULONG)g_wlan_op, 0, g_wlan_op == NOVAWLAN_CONNECT ? &g_join : NULL);
        SecureZeroMemory(&g_join, sizeof(g_join));         /* (the passphrase is not kept) */
    }
    g_wlan_result = r;
    InterlockedExchange(&g_wlan, ENDED);
}

static bool wlan_start(int op)
{
    if (InterlockedCompareExchange(&g_wlan, RUNNING, IDLE) != IDLE) return false;
    g_wlan_op = op;
    if (SysThread(wlan_run, NULL)) return true;
    InterlockedExchange(&g_wlan, IDLE);
    return false;
}

bool SysWlan(NovaWlanIf *out)
{
    static NovaWlanIf last;
    static bool have;
    if (g_wlan != RUNNING) {                               /* (it would wait for the scan or connection) */
        have = (int)NtNovaSockCtl(0, NOVAWLAN_IF, 0, NULL) > 0 &&
               NtNovaSockCtl(0, NOVAWLAN_IF, 0, &last) == (LONG_PTR)sizeof(last);
        if (!have) memset(&last, 0, sizeof(last));
    }
    *out = last;
    return have;
}

bool SysWlanScan(void)       { return wlan_start(NOVAWLAN_SCAN); }
bool SysWlanDisconnect(void) { return wlan_start(NOVAWLAN_DISCONNECT); }

bool SysWlanConnect(const NovaWlanConnect *c)
{
    if (g_wlan != IDLE) return false;                      /* (this thread alone starts them) */
    g_join = *c;
    return wlan_start(NOVAWLAN_CONNECT);
}

bool SysWlanDone(int *result)
{
    if (g_wlan != ENDED) return false;
    *result = g_wlan_result;
    InterlockedExchange(&g_wlan, IDLE);
    return true;
}

const NovaWlanBss *SysWlanFound(void) { return g_found; }

/* -----------------------------------------------------------------------
 * Bluetooth
 * ----------------------------------------------------------------------- */
typedef struct { DWORD dwSize; } FindRadio;                /* bluetoothapis.h's structures */
typedef struct {
    DWORD dwSize;
    ULONGLONG address;
    WCHAR szName[248];
    ULONG ulClassofDevice;
    USHORT lmpSubversion, manufacturer;
} RadioInfo;
typedef struct {
    DWORD dwSize;
    ULONGLONG Address;
    ULONG ulClassofDevice;
    BOOL fConnected, fRemembered, fAuthenticated;
    SYSTEMTIME stLastSeen, stLastUsed;
    WCHAR szName[248];
} DeviceInfo;
typedef struct {
    DWORD dwSize;
    BOOL fReturnAuthenticated, fReturnRemembered, fReturnUnknown, fReturnConnected, fIssueInquiry;
    UCHAR cTimeoutMultiplier;
    HANDLE hRadio;
} Search;
#ifndef ERROR_DEVICE_NOT_CONNECTED
#define ERROR_DEVICE_NOT_CONNECTED 1167
#endif
#define BTH __declspec(dllimport)
BTH HANDLE WINAPI BluetoothFindFirstRadio(const FindRadio *p, HANDLE *radio);
BTH BOOL   WINAPI BluetoothFindRadioClose(HANDLE find);
BTH DWORD  WINAPI BluetoothGetRadioInfo(HANDLE radio, RadioInfo *info);
BTH BOOL   WINAPI BluetoothIsDiscoverable(HANDLE radio);
BTH HANDLE WINAPI BluetoothFindFirstDevice(const Search *p, DeviceInfo *info);
BTH BOOL   WINAPI BluetoothFindNextDevice(HANDLE find, DeviceInfo *info);
BTH BOOL   WINAPI BluetoothFindDeviceClose(HANDLE find);
BTH DWORD  WINAPI BluetoothRemoveDevice(const ULONGLONG *addr);
BTH DWORD  WINAPI BluetoothAuthenticateDeviceEx(HWND parent, HANDLE radio, DeviceInfo *info, void *oob, int requirements);
BTH DWORD  WINAPI BluetoothEnumerateInstalledServices(HANDLE radio, const DeviceInfo *info, DWORD *count, GUID *out);
BTH DWORD  WINAPI BluetoothSetServiceState(HANDLE radio, const DeviceInfo *info, const GUID *service, DWORD flags);

/* {0000xxxx-0000-1000-8000-00805F9B34FB}, by its 16-bit number */
#define SERVICE(n) { (n), 0x0000, 0x1000, { 0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB } }
static const GUID g_services[] = { SERVICE(0x1124), SERVICE(0x111E), SERVICE(0x110B) };   /* HID, Hands-Free, Audio Sink */

static HANDLE radio(void)
{
    FindRadio p = { sizeof(p) };
    HANDLE r = NULL, f = BluetoothFindFirstRadio(&p, &r);
    if (f) BluetoothFindRadioClose(f);
    return f ? r : NULL;
}

bool SysBluetooth(SysBthRadio *out)
{
    HANDLE r = radio();
    RadioInfo i;
    memset(out, 0, sizeof(*out));
    memset(&i, 0, sizeof(i));
    i.dwSize = sizeof(i);
    bool ok = r && !BluetoothGetRadioInfo(r, &i);
    if (ok) {
        if (!WideCharToMultiByte(CP_UTF8, 0, i.szName, -1, out->name, sizeof(out->name), NULL, NULL)) out->name[sizeof(out->name) - 1] = 0;
        unsigned long long a = i.address;
        snprintf(out->addr, sizeof(out->addr), "%02X:%02X:%02X:%02X:%02X:%02X", (unsigned)(a >> 40) & 0xFF, (unsigned)(a >> 32) & 0xFF,
                 (unsigned)(a >> 24) & 0xFF, (unsigned)(a >> 16) & 0xFF, (unsigned)(a >> 8) & 0xFF, (unsigned)a & 0xFF);
        out->discoverable = BluetoothIsDiscoverable(r);
    }
    if (r) CloseHandle(r);
    return ok;
}

static bool service_on(HANDLE r, const DeviceInfo *d, unsigned number)
{
    GUID on[16];
    DWORD n = 16;
    if (BluetoothEnumerateInstalledServices(r, d, &n, on)) return false;
    for (DWORD i = 0; i < n && i < 16; i++) if (on[i].Data1 == number) return true;
    return false;
}

int SysBthDevices(SysBthDevice *out, int max)
{
    HANDLE r = radio();
    int n = 0;
    for (int pass = 0; r && pass < 2; pass++) {            /* the paired ones, then those in range */
        Search s;
        DeviceInfo d;
        memset(&s, 0, sizeof(s));
        memset(&d, 0, sizeof(d));
        s.dwSize = sizeof(s);
        s.fReturnAuthenticated = s.fReturnRemembered = !pass;
        s.fReturnUnknown = pass;
        s.hRadio = r;
        d.dwSize = sizeof(d);
        HANDLE f = BluetoothFindFirstDevice(&s, &d);
        if (!f) continue;
        do {
            if (n >= max) break;
            SysBthDevice *o = &out[n++];
            memset(o, 0, sizeof(*o));
            o->addr = d.Address;
            if (!WideCharToMultiByte(CP_UTF8, 0, d.szName, -1, o->name, sizeof(o->name), NULL, NULL)) o->name[sizeof(o->name) - 1] = 0;
            o->cod = d.ulClassofDevice;
            o->paired = d.fAuthenticated;
            o->connected = d.fConnected;
            if (o->paired) {
                o->hid = service_on(r, &d, 0x1124);
                o->audio = service_on(r, &d, 0x111E) || service_on(r, &d, 0x110B);
            }
        } while (BluetoothFindNextDevice(f, &d));
        BluetoothFindDeviceClose(f);
    }
    if (r) CloseHandle(r);
    return n;
}

static volatile LONG g_bth;
static int           g_bth_job;
static ULONGLONG     g_bth_addr;
static DWORD         g_bth_error, g_bth_found;

static void bth_run(void *arg)
{
    (void)arg;
    HANDLE r = radio();
    DWORD e = r ? 0 : ERROR_DEVICE_NOT_CONNECTED, n = 0;
    DeviceInfo d;
    memset(&d, 0, sizeof(d));
    d.dwSize = sizeof(d);
    d.Address = g_bth_addr;
    if (r && g_bth_job == SYS_BTH_SCAN) {
        Search s;
        memset(&s, 0, sizeof(s));
        s.dwSize = sizeof(s);
        s.fReturnUnknown = s.fIssueInquiry = TRUE;
        s.cTimeoutMultiplier = 8;                          /* (10 s) */
        s.hRadio = r;
        HANDLE f = BluetoothFindFirstDevice(&s, &d);
        if (f) {
            do n++; while (BluetoothFindNextDevice(f, &d));
            BluetoothFindDeviceClose(f);
        } else if (GetLastError() != ERROR_NO_MORE_ITEMS) e = GetLastError();
    } else if (r && g_bth_job == SYS_BTH_PAIR) {
        e = BluetoothAuthenticateDeviceEx(NULL, r, &d, NULL, 0);
        /* (as Windows does once a device pairs: the services it has are
         * switched on, so a mouse moves and a headset plays without
         * another step) */
        for (int i = 0; !e && i < (int)(sizeof(g_services) / sizeof(g_services[0])); i++)
            BluetoothSetServiceState(r, &d, &g_services[i], 1 /* BLUETOOTH_SERVICE_ENABLE */);
    } else if (r) {
        e = BluetoothRemoveDevice(&g_bth_addr);
    }
    if (r) CloseHandle(r);
    g_bth_error = e;
    g_bth_found = n;
    InterlockedExchange(&g_bth, ENDED);
}

bool SysBthStart(int job, U64 addr)
{
    if (g_bth != IDLE) return false;
    g_bth_job = job;
    g_bth_addr = addr;
    g_bth = RUNNING;
    if (SysThread(bth_run, NULL)) return true;
    g_bth = IDLE;
    return false;
}

bool SysBthDone(unsigned *error, unsigned *found)
{
    if (g_bth != ENDED) return false;
    *error = g_bth_error;
    *found = g_bth_found;
    g_bth = IDLE;
    return true;
}
