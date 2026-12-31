/* reg.c — the firewall service's registry (mpssvc.h) */
#include "mpssvc.h"

#define TEXT_MAX 2048

static void wide(const char *s, WCHAR *w, int cap)
{
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap)) w[cap - 1] = 0;
}

static void narrow(const WCHAR *w, char *s, int cap)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, s, cap, NULL, NULL)) s[cap - 1] = 0;
}

static HKEY open_key(const char *key, bool make)
{
    HKEY k = NULL;
    if (make) return RegCreateKeyExA(HKEY_LOCAL_MACHINE, key, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &k, NULL) ? NULL : k;
    return RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) ? NULL : k;
}

bool RegHas(const char *key)
{
    HKEY k = open_key(key, false);
    if (k) RegCloseKey(k);
    return k != NULL;
}

bool RegGetNum(const char *key, const char *name, DWORD *v)
{
    HKEY k = open_key(key, false);
    DWORD got = 0, type = 0, n = sizeof(got);
    bool ok = k && !RegQueryValueExA(k, name, NULL, &type, (BYTE *)&got, &n) && type == REG_DWORD;
    if (ok) *v = got;
    if (k) RegCloseKey(k);
    return ok;
}

bool RegGetText(const char *key, const char *name, char *out, int cap)
{
    HKEY k = open_key(key, false);
    WCHAR wname[64], w[256];
    DWORD type = 0, n = sizeof(w) - sizeof(WCHAR);
    wide(name, wname, 64);
    out[0] = 0;
    bool ok = k && !RegQueryValueExW(k, wname, NULL, &type, (BYTE *)w, &n) && type == REG_SZ;
    if (ok) { w[n / sizeof(WCHAR)] = 0; narrow(w, out, cap); }
    if (k) RegCloseKey(k);
    return ok && out[0];
}

static void set(const char *key, const char *name, DWORD type, const void *v, DWORD n)
{
    HKEY k = open_key(key, true);
    if (!k) return;
    WCHAR w[64];
    wide(name, w, 64);
    RegSetValueExW(k, w, 0, type, v, n);
    RegCloseKey(k);
}

void RegSetNum(const char *key, const char *name, DWORD v) { set(key, name, REG_DWORD, &v, sizeof(v)); }
void RegSetBytes(const char *key, const char *name, const void *v, DWORD n) { set(key, name, REG_BINARY, v, n); }
void RegSetText(const char *key, const char *name, const char *v)
{
    static WCHAR w[TEXT_MAX];
    wide(v, w, TEXT_MAX);
    set(key, name, REG_SZ, w, (DWORD)(wcslen(w) + 1) * sizeof(WCHAR));
}

void RegDeleteText(const char *key, const char *name)
{
    HKEY k = open_key(key, true);
    if (!k) return;
    RegDeleteValueA(k, name);
    RegCloseKey(k);
}

bool RegTextAt(const char *key, DWORD i, char *name, int name_cap, char *out, int cap)
{
    static WCHAR w[TEXT_MAX];
    WCHAR wname[256];
    HKEY k = open_key(key, false);
    if (!k) return false;
    DWORD nn = 256, type = 0, n = sizeof(w) - sizeof(WCHAR);
    LSTATUS r = RegEnumValueW(k, i, wname, &nn, NULL, &type, (BYTE *)w, &n);
    RegCloseKey(k);
    name[0] = 0;
    if (r == ERROR_MORE_DATA) return true;
    if (r) return false;
    if (type != REG_SZ) return true;
    w[n / sizeof(WCHAR)] = 0;
    narrow(wname, name, name_cap);
    narrow(w, out, cap);
    return true;
}

int RegCountKeys(const char *key)
{
    HKEY k = open_key(key, false);
    DWORD n = 0;
    if (k && RegQueryInfoKeyW(k, NULL, NULL, NULL, &n, NULL, NULL, NULL, NULL, NULL, NULL, NULL)) n = 0;
    if (k) RegCloseKey(k);
    return (int)n;
}
