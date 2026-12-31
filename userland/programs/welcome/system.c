/* system.c — Welcome's Win32 half (system.h) */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <kbdlayouts.h>
#include "system.h"

#define SETUP_KEY  L"SOFTWARE\\NovaOS\\Setup"                  /* kernel/um/um.h's UM_SETUP_KEY */
#define OWNER_KEY  L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"
#define ZONES_KEY  L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\"
#define ZONES_MAX  256
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

__declspec(dllimport) DWORD WINAPI NetUserSetInfo(LPCWSTR server, LPCWSTR user, DWORD level, LPBYTE buf, LPDWORD bad);

/* -----------------------------------------------------------------------
 * Time zones
 * ----------------------------------------------------------------------- */
typedef struct { DYNAMIC_TIME_ZONE_INFORMATION z; char key[128 * 3], name[256]; } Zone;
static Zone *g_zone;
static int   g_nzones = -1;

static int west_first(const void *a, const void *b)
{
    const Zone *x = a, *y = b;
    return x->z.Bias != y->z.Bias ? (x->z.Bias > y->z.Bias ? -1 : 1) : strcmp(x->name, y->name);
}

int SysZones(void)
{
    if (g_nzones >= 0) return g_nzones;
    g_nzones = 0;
    g_zone = calloc(ZONES_MAX, sizeof(Zone));
    for (DWORD i = 0; g_zone && g_nzones < ZONES_MAX; i++) {
        Zone *z = &g_zone[g_nzones];
        if (EnumDynamicTimeZoneInformation(i, &z->z) != ERROR_SUCCESS) break;
        WCHAR key[COUNT(ZONES_KEY) + 128], name[128];
        DWORD n = sizeof(name);
        wcscpy(key, ZONES_KEY);
        wcscat(key, z->z.TimeZoneKeyName);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"Display", RRF_RT_REG_SZ, NULL, name, &n)) continue;
        WideCharToMultiByte(CP_UTF8, 0, name, -1, z->name, sizeof(z->name), NULL, NULL);
        WideCharToMultiByte(CP_UTF8, 0, z->z.TimeZoneKeyName, -1, z->key, sizeof(z->key), NULL, NULL);
        g_nzones++;
    }
    if (g_nzones) qsort(g_zone, (size_t)g_nzones, sizeof(Zone), west_first);
    return g_nzones;
}

const char *SysZoneName(int i) { return i >= 0 && i < SysZones() ? g_zone[i].name : ""; }
const char *SysZoneKey(int i)  { return i >= 0 && i < SysZones() ? g_zone[i].key : ""; }

int SysZoneCurrent(void)
{
    DYNAMIC_TIME_ZONE_INFORMATION now;
    int utc = 0;
    if (GetDynamicTimeZoneInformation(&now) == TIME_ZONE_ID_INVALID) now.TimeZoneKeyName[0] = 0;
    for (int i = 0; i < SysZones(); i++) {
        if (!wcscmp(g_zone[i].z.TimeZoneKeyName, now.TimeZoneKeyName)) return i;
        if (!strcmp(g_zone[i].key, "UTC")) utc = i;
    }
    return utc;
}

void SysZoneNow(int i, int *hour, int *minute, bool *dst)
{
    SYSTEMTIME u, l;
    FILETIME fu, fl;
    ULARGE_INTEGER a, b;
    GetSystemTime(&u);
    l = u;
    *dst = false;
    if (i >= 0 && i < SysZones()) {
        const DYNAMIC_TIME_ZONE_INFORMATION *z = &g_zone[i].z;
        SystemTimeToTzSpecificLocalTime((const TIME_ZONE_INFORMATION *)z, &u, &l);
        SystemTimeToFileTime(&u, &fu);
        SystemTimeToFileTime(&l, &fl);
        a.LowPart = fu.dwLowDateTime; a.HighPart = fu.dwHighDateTime;
        b.LowPart = fl.dwLowDateTime; b.HighPart = fl.dwHighDateTime;
        *dst = (LONGLONG)(b.QuadPart - a.QuadPart) / 600000000 != -(LONGLONG)(z->Bias + z->StandardBias);
    }
    *hour = l.wHour;
    *minute = l.wMinute;
}

static bool set_text(REGSAM view, const WCHAR *key, const WCHAR *name, const WCHAR *v)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_SET_VALUE | view, NULL, &k, NULL)) return false;
    LSTATUS e = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)(wcslen(v) + 1) * sizeof(WCHAR));
    RegCloseKey(k);
    return !e;
}

bool SysZoneSet(int i)
{
    if (i < 0 || i >= SysZones() || !SetDynamicTimeZoneInformation(&g_zone[i].z)) return false;
    set_text(0, SETUP_KEY, L"TimeZone", g_zone[i].z.TimeZoneKeyName);
    return true;
}

/* -----------------------------------------------------------------------
 * Keyboard layouts: the table user32 and the kernel type with
 * ----------------------------------------------------------------------- */
int         SysKeyboards(void)         { return KBD_NLAYOUTS; }
const char *SysKeyboardName(int i)     { return i >= 0 && i < KBD_NLAYOUTS ? kbd_layouts[i].name : ""; }
const char *SysKeyboardId(int i)       { return i >= 0 && i < KBD_NLAYOUTS ? kbd_layouts[i].klid : ""; }

int SysKeyboardCurrent(void)
{
    HKL hkl = NULL;
    SystemParametersInfoW(SPI_GETDEFAULTINPUTLANG, 0, &hkl, 0);
    for (int i = 0; i < KBD_NLAYOUTS; i++)
        if (kbd_layouts[i].hkl == (DWORD)(ULONG_PTR)hkl) return i;
    return 0;
}

bool SysKeyboardSet(int i)
{
    if (i < 0 || i >= KBD_NLAYOUTS) return false;
    HKL hkl = (HKL)(LONG_PTR)(int)kbd_layouts[i].hkl;
    return SystemParametersInfoW(SPI_SETDEFAULTINPUTLANG, 0, &hkl, 3 /* SPIF_UPDATEINIFILE | SPIF_SENDCHANGE */);
}

bool SysDecompose(unsigned short c, unsigned short *base, unsigned short *accent)
{
    for (int i = 0; i < KBD_NCOMPOSE; i++) {
        if (kbd_compose[i].out != c || kbd_compose[i].base == ' ') continue;
        *base = kbd_compose[i].base;
        *accent = kbd_compose[i].dead;
        return true;
    }
    return false;
}

/* -----------------------------------------------------------------------
 * The display
 * ----------------------------------------------------------------------- */
static bool mode(DWORD i, int *w, int *h)
{
    DEVMODEW m;
    memset(&m, 0, sizeof(m));
    m.dmSize = sizeof(m);
    if (!EnumDisplaySettingsW(NULL, i, &m)) return false;
    *w = (int)m.dmPelsWidth;
    *h = (int)m.dmPelsHeight;
    return true;
}

bool SysModeAt(int i, int *w, int *h) { return i >= 0 && mode((DWORD)i, w, h); }
void SysModeNow(int *w, int *h)       { *w = *h = 0; mode(ENUM_CURRENT_SETTINGS, w, h); }

bool SysModeSet(int w, int h)
{
    DEVMODEW m;
    memset(&m, 0, sizeof(m));
    m.dmSize = sizeof(m);
    m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    m.dmPelsWidth = (DWORD)w;
    m.dmPelsHeight = (DWORD)h;
    return ChangeDisplaySettingsW(&m, CDS_UPDATEREGISTRY) == DISP_CHANGE_SUCCESSFUL;
}

/* -----------------------------------------------------------------------
 * The user's name
 * ----------------------------------------------------------------------- */
bool SysUserName(char *out, int cap)
{
    WCHAR name[128];
    DWORD n = sizeof(name);
    return !RegGetValueW(HKEY_LOCAL_MACHINE, SETUP_KEY, L"UserName", RRF_RT_REG_SZ, NULL, name, &n) &&
           WideCharToMultiByte(CP_UTF8, 0, name, -1, out, cap, NULL, NULL) > 1;
}

bool SysFinish(const char *name)
{
    WCHAR to[64], from[64];
    DWORD n = COUNT(from), done = 1;
    HKEY k;
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, to, COUNT(to)) || !set_text(0, SETUP_KEY, L"UserName", to)) return false;
    if (GetUserNameW(from, &n) && wcscmp(from, to)) {
        LPWSTR info = to;                                     /* USER_INFO_0 */
        NetUserSetInfo(NULL, from, 0, (LPBYTE)&info, NULL);   /* (the account signed in: the first) */
    }
    set_text(KEY_WOW64_64KEY, OWNER_KEY, L"RegisteredOwner", to);
    set_text(KEY_WOW64_32KEY, OWNER_KEY, L"RegisteredOwner", to);
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, SETUP_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL)) return false;
    LSTATUS e = RegSetValueExW(k, L"FirstBootDone", 0, REG_DWORD, (const BYTE *)&done, sizeof(done));
    RegCloseKey(k);
    return !e;
}
