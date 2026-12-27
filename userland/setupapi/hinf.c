/*
 * setupapi.dll — InstallHinfSection, what "rundll32 setupapi.dll,
 * InstallHinfSection DefaultInstall 128 x.inf" runs: one install section
 * of an INF, outside device installation.  Wine Mono's installer runs it
 * for its dotnetfakedlls.inf (installinf-x86.exe).
 *
 * The command line is "section mode path".  The section is taken in its
 * decorated form when the INF has one (.ntamd64 in a 64-bit process,
 * .ntx86 in a 32-bit one, then .nt), as Windows picks it, and its
 * AddReg and DelReg directives are carried out (HKLM, HKCU, HKCR and HKU
 * lines; string, expandable string, multi-string, DWORD and binary values;
 * FLG_ADDREG_NOCLOBBER, FLG_ADDREG_KEYONLY).  Other directives (CopyFiles,
 * services, a Wine-only directive such as WineFakeDlls) are left out, as
 * Windows leaves out directives it doesn't know.
 */
#include "inf.h"

#define SETUPAPI __declspec(dllexport)

static BOOL ieq(const WCHAR *a, const WCHAR *b) { return !lstrcmpiW(a, b); }

static DWORD num(const WCHAR *s)
{
    DWORD v = 0;
    while (*s == ' ') s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        for (s += 2; *s; s++) {
            int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10
                  : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
            if (d < 0) break;
            v = v * 16 + (DWORD)d;
        }
    } else
        for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (DWORD)(*s - '0');
    return v;
}

static HKEY root_of(const WCHAR *r)
{
    if (ieq(r, L"HKLM") || ieq(r, L"HKEY_LOCAL_MACHINE")) return HKEY_LOCAL_MACHINE;
    if (ieq(r, L"HKCU") || ieq(r, L"HKEY_CURRENT_USER")) return HKEY_CURRENT_USER;
    if (ieq(r, L"HKCR") || ieq(r, L"HKEY_CLASSES_ROOT")) return HKEY_CLASSES_ROOT;
    if (ieq(r, L"HKU") || ieq(r, L"HKEY_USERS")) return HKEY_USERS;
    return NULL;
}

/* "root, [subkey], [value], [flags], [data...]" */
static BOOL hinf_addreg(const WCHAR *key, const WCHAR *value, void *ctx)
{
    (void)ctx;
    WCHAR line[1024], root[32], sub[512], name[256], fl[32], data[512];
    lstrcpynW(line, key, 1024);                     /* (a line without '=' comes whole as the value) */
    if (value[0]) { if (line[0]) lstrcatW(line, L","); lstrcatW(line, value); }
    inf_field(line, 0, root, 32);
    HKEY r = root_of(root);
    if (!r) return TRUE;
    inf_field(line, 1, sub, 512);
    inf_field(line, 2, name, 256);
    inf_field(line, 3, fl, 32);
    DWORD flags = num(fl);
    HKEY k;
    if (RegCreateKeyExW(r, sub, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL)) return TRUE;
    const WCHAR *vn = name[0] ? name : NULL;
    if ((flags & 0x00000010) ||                     /* FLG_ADDREG_KEYONLY */
        ((flags & 0x00000002) && !RegQueryValueExW(k, vn, NULL, NULL, NULL, NULL))) {  /* NOCLOBBER */
        RegCloseKey(k);
        return TRUE;
    }
    if ((flags & 0x00010001) == 0x00010001) {       /* FLG_ADDREG_TYPE_DWORD */
        inf_field(line, 4, data, 512);
        DWORD d = num(data);
        RegSetValueExW(k, vn, 0, REG_DWORD, (const BYTE *)&d, sizeof d);
    } else if (flags & 0x00000001) {                /* FLG_ADDREG_BINVALUETYPE: hex bytes */
        BYTE b[256];
        DWORD n = 0;
        for (int i = 4; n < sizeof b; i++) {
            inf_field(line, i, data, 512);
            if (!data[0]) break;
            WCHAR hx[8] = L"0x";
            lstrcpynW(hx + 2, data, 6);
            b[n++] = (BYTE)num(hx);
        }
        RegSetValueExW(k, vn, 0, REG_BINARY, b, n);
    } else if (flags & 0x00010000) {                /* FLG_ADDREG_TYPE_MULTI_SZ: one string per field */
        WCHAR ms[1024];
        int o = 0;
        for (int i = 4; ; i++) {
            inf_field(line, i, data, 512);
            if (!data[0]) break;
            int n = lstrlenW(data);
            if (o + n + 2 > 1024) break;
            lstrcpyW(ms + o, data);
            o += n + 1;
        }
        ms[o++] = 0;
        if (o == 1) ms[o++] = 0;
        RegSetValueExW(k, vn, 0, REG_MULTI_SZ, (const BYTE *)ms, (DWORD)(o * sizeof(WCHAR)));
    } else {
        inf_field(line, 4, data, 512);
        DWORD type = (flags & 0x00020000) ? REG_EXPAND_SZ : REG_SZ;
        RegSetValueExW(k, vn, 0, type, (const BYTE *)data, (DWORD)((lstrlenW(data) + 1) * sizeof(WCHAR)));
    }
    RegCloseKey(k);
    return TRUE;
}

/* "root, subkey, [value]": the value, or with none the key */
static BOOL hinf_delreg(const WCHAR *key, const WCHAR *value, void *ctx)
{
    (void)ctx;
    WCHAR line[1024], root[32], sub[512], name[256];
    lstrcpynW(line, key, 1024);
    if (value[0]) { if (line[0]) lstrcatW(line, L","); lstrcatW(line, value); }
    inf_field(line, 0, root, 32);
    HKEY r = root_of(root);
    if (!r) return TRUE;
    inf_field(line, 1, sub, 512);
    inf_field(line, 2, name, 256);
    if (!name[0]) { if (sub[0]) RegDeleteTreeW(r, sub); return TRUE; }
    HKEY k;
    if (!RegOpenKeyExW(r, sub, 0, KEY_SET_VALUE, &k)) { RegDeleteValueW(k, name); RegCloseKey(k); }
    return TRUE;
}

typedef struct { const Inf *inf; } Install;

/* "AddReg = A[, B...]" and "DelReg = ..." */
static BOOL hinf_directive(const WCHAR *key, const WCHAR *value, void *ctx)
{
    Install *in = ctx;
    BOOL add = ieq(key, L"AddReg"), del = ieq(key, L"DelReg");
    if (!add && !del) return TRUE;
    WCHAR s[256];
    for (int i = 0; ; i++) {
        inf_field(value, i, s, 256);
        if (!s[0]) break;
        inf_lines(in->inf, s, add ? hinf_addreg : hinf_delreg, NULL);
    }
    return TRUE;
}

static BOOL any_line(const WCHAR *k, const WCHAR *v, void *ctx) { (void)k; (void)v; *(BOOL *)ctx = TRUE; return FALSE; }

SETUPAPI void WINAPI InstallHinfSectionW(HWND owner, HINSTANCE inst, LPCWSTR cmd, INT show)
{
    (void)owner; (void)inst; (void)show;
    WCHAR section[200], path[MAX_PATH], dec[220];
    const WCHAR *c = cmd ? cmd : L"";
    int n = 0;
    while (*c == ' ') c++;
    while (*c && *c != ' ' && n < 199) section[n++] = *c++;
    section[n] = 0;
    while (*c == ' ') c++;
    while (*c && *c != ' ') c++;                    /* (the mode: reboot flags) */
    while (*c == ' ') c++;
    lstrcpynW(path, c, MAX_PATH);
    if (!section[0] || !path[0]) return;
    if (path[0] == '"') {
        int l = lstrlenW(path);
        for (int i = 0; i < l; i++) path[i] = path[i + 1];
        if (l > 1 && path[l - 2] == '"') path[l - 2] = 0;
    }
    BOOL bare = TRUE;
    for (const WCHAR *p = path; *p; p++) if (*p == '\\' || *p == ':') bare = FALSE;
    if (bare) {                      /* a bare name is in %WINDIR%\inf */
        WCHAR full[MAX_PATH];
        UINT w = GetWindowsDirectoryW(full, MAX_PATH);
        lstrcpynW(full + w, L"\\inf\\", MAX_PATH - w);
        lstrcatW(full, path);
        lstrcpyW(path, full);
    }
    Inf *inf = inf_open(path);
    if (!inf) return;
#ifdef _WIN64
    static const WCHAR *decor[] = { L".ntamd64", L".nt", L"" };
#else
    static const WCHAR *decor[] = { L".ntx86", L".nt", L"" };
#endif
    for (int i = 0; i < 3; i++) {
        BOOL has = FALSE;
        lstrcpyW(dec, section);
        lstrcatW(dec, decor[i]);
        inf_lines(inf, dec, any_line, &has);
        if (has || !decor[i][0]) break;
    }
    Install in = { inf };
    inf_lines(inf, dec, hinf_directive, &in);
    inf_close(inf);
}

SETUPAPI void WINAPI InstallHinfSectionA(HWND owner, HINSTANCE inst, LPCSTR cmd, INT show)
{
    WCHAR w[MAX_PATH + 256];
    if (!MultiByteToWideChar(CP_ACP, 0, cmd ? cmd : "", -1, w, MAX_PATH + 256)) w[0] = 0;
    InstallHinfSectionW(owner, inst, w, show);
}
