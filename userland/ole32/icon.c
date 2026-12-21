/*
 * icon.c — an object shown as an icon: OleMetafilePictFromIconAndLabel,
 * OleGetIconOfClass and OleGetIconOfFile.
 *
 * The picture is a Windows metafile (CF_METAFILEPICT): the icon centred
 * above its label in the icon title font, in a window of their size in
 * pixels, its extent in HIMETRIC (MM_ANISOTROPIC), as oledlg's Display As
 * Icon and an OLE container's DVASPECT_ICON want it.  gdi32 records the
 * metafile as a picture of what was drawn (metafile.c).
 *
 * A class's icon is its DefaultIcon ("file,index", through shell32's
 * ExtractIconW), a file's its shell icon (SHGetFileInfoW); without one,
 * the application icon.  shell32 is loaded only when an icon is asked
 * for, as ole32 does not otherwise need it.
 */
#define NOVA_BUILD_OLE32
#include <windows.h>
#include <objbase.h>

GDIAPI HDC CreateMetaFileW(LPCWSTR file);
GDIAPI HMETAFILE CloseMetaFile(HDC dc);
GDIAPI int SetMapMode(HDC dc, int mode);
GDIAPI BOOL SetWindowExtEx(HDC dc, int x, int y, LPSIZE old);
GDIAPI BOOL SetWindowOrgEx(HDC dc, int x, int y, LPPOINT old);

#define ICON_SIDE 32

WINOLEAPI_(HGLOBAL) OleMetafilePictFromIconAndLabel(HICON icon, LPOLESTR label, LPOLESTR source, UINT index)
{
    (void)source; (void)index;
    if (!icon) return NULL;
    HDC dc = CreateMetaFileW(NULL);
    if (!dc) return NULL;
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof lf);
    if (!SystemParametersInfoW(SPI_GETICONTITLELOGFONT, sizeof lf, &lf, 0) || !lf.lfFaceName[0]) {
        lf.lfHeight = -12;
        lf.lfWeight = FW_NORMAL;
        lstrcpyW(lf.lfFaceName, L"MS Shell Dlg");
    }
    HFONT font = CreateFontIndirectW(&lf);
    HGDIOBJ old = font ? SelectObject(dc, font) : NULL;
    int n = label ? lstrlenW(label) : 0;
    SIZE ts = { 0, 0 };
    if (n) GetTextExtentPoint32W(dc, label, n, &ts);
    int w = ts.cx > ICON_SIDE ? ts.cx : ICON_SIDE, h = ICON_SIDE + (n ? ts.cy + 2 : 0);
    SetMapMode(dc, MM_ANISOTROPIC);
    SetWindowOrgEx(dc, 0, 0, NULL);
    SetWindowExtEx(dc, w, h, NULL);
    DrawIcon(dc, (w - ICON_SIDE) / 2, 0, icon);
    if (n) {
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0, 0, 0));
        TextOutW(dc, (w - ts.cx) / 2, ICON_SIDE + 2, label, n);
    }
    if (font) { SelectObject(dc, old); DeleteObject(font); }
    HMETAFILE mf = CloseMetaFile(dc);
    if (!mf) return NULL;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(METAFILEPICT));
    METAFILEPICT *p = g ? GlobalLock(g) : NULL;
    if (!p) {
        if (g) GlobalFree(g);
        return NULL;
    }
    HDC screen = GetDC(NULL);
    int dx = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96, dy = screen ? GetDeviceCaps(screen, LOGPIXELSY) : 96;
    if (screen) ReleaseDC(NULL, screen);
    if (dx <= 0) dx = 96;
    if (dy <= 0) dy = 96;
    p->mm = MM_ANISOTROPIC;
    p->xExt = MulDiv(w, 2540, dx);                 /* HIMETRIC */
    p->yExt = MulDiv(h, 2540, dy);
    p->hMF = mf;
    GlobalUnlock(g);
    return g;
}

/* shell32, for icons */
static HMODULE shell(void)
{
    static HMODULE m;
    if (!m) m = LoadLibraryW(L"shell32.dll");
    return m;
}

static HICON class_icon(REFCLSID clsid, BOOL *owned)
{
    *owned = FALSE;
    WCHAR key[80] = L"CLSID\\", value[MAX_PATH + 16];
    StringFromGUID2(clsid, key + 6, 39);
    lstrcatW(key, L"\\DefaultIcon");
    HKEY k;
    DWORD size = sizeof value - sizeof(WCHAR), type = 0;
    value[0] = 0;
    if (!RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k)) {
        if (RegQueryValueExW(k, NULL, NULL, &type, (BYTE *)value, &size) || (type != REG_SZ && type != REG_EXPAND_SZ)) value[0] = 0;
        else value[size / sizeof(WCHAR)] = 0;
        RegCloseKey(k);
    }
    HICON (WINAPI *extract)(HINSTANCE, LPCWSTR, UINT) = value[0] && shell() ?
        (HICON (WINAPI *)(HINSTANCE, LPCWSTR, UINT))GetProcAddress(shell(), "ExtractIconW") : NULL;
    if (extract) {
        int index = 0;
        WCHAR *comma = NULL;
        for (WCHAR *c = value; *c; c++) if (*c == ',') comma = c;
        if (comma) {
            *comma = 0;
            BOOL neg = comma[1] == '-';
            for (WCHAR *c = comma + 1 + neg; *c >= '0' && *c <= '9'; c++) index = index * 10 + (*c - '0');
            if (neg) index = -index;
        }
        WCHAR *path = value;
        if (path[0] == '"') { path++; WCHAR *q = path; while (*q && *q != '"') q++; *q = 0; }
        HICON icon = extract(GetModuleHandleW(NULL), path, (UINT)index);
        if (icon && icon != (HICON)1) { *owned = TRUE; return icon; }
    }
    return LoadIconW(NULL, MAKEINTRESOURCEW(32512));       /* IDI_APPLICATION */
}

/* a class's short name (AuxUserType\3), or else its name */
static void class_name(REFCLSID clsid, WCHAR *out, DWORD cch)
{
    WCHAR key[80] = L"CLSID\\";
    StringFromGUID2(clsid, key + 6, 39);
    int base = lstrlenW(key);
    const WCHAR *tries[2] = { L"\\AuxUserType\\3", L"" };
    out[0] = 0;
    for (int i = 0; i < 2 && !out[0]; i++) {
        key[base] = 0;
        lstrcatW(key, tries[i]);
        HKEY k;
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k)) continue;
        DWORD size = (cch - 1) * sizeof(WCHAR), type = 0;
        if (RegQueryValueExW(k, NULL, NULL, &type, (BYTE *)out, &size) || type != REG_SZ) out[0] = 0;
        else out[size / sizeof(WCHAR)] = 0;
        RegCloseKey(k);
    }
}

WINOLEAPI_(HGLOBAL) OleGetIconOfClass(REFCLSID clsid, LPOLESTR label, BOOL use_type)
{
    BOOL owned;
    HICON icon = class_icon(clsid, &owned);
    WCHAR name[128];
    if (!label) {
        name[0] = 0;
        if (use_type) class_name(clsid, name, 128);
        if (!name[0]) lstrcpyW(name, L"Document");
        label = name;
    }
    HGLOBAL g = OleMetafilePictFromIconAndLabel(icon, label, NULL, 0);
    if (owned) DestroyIcon(icon);
    return g;
}

typedef struct { HICON hIcon; int iIcon; DWORD dwAttributes; WCHAR szDisplayName[MAX_PATH]; WCHAR szTypeName[80]; } SFI;

WINOLEAPI_(HGLOBAL) OleGetIconOfFile(LPOLESTR path, BOOL use_file)
{
    if (!path) return NULL;
    HICON icon = NULL;
    SFI sfi;
    ZeroMemory(&sfi, sizeof sfi);
    DWORD_PTR (WINAPI *info)(LPCWSTR, DWORD, SFI *, UINT, UINT) = shell() ?
        (DWORD_PTR (WINAPI *)(LPCWSTR, DWORD, SFI *, UINT, UINT))GetProcAddress(shell(), "SHGetFileInfoW") : NULL;
    if (info && info(path, 0, &sfi, sizeof sfi, 0x100 /* SHGFI_ICON */)) icon = sfi.hIcon;
    BOOL owned = icon != NULL;
    if (!icon) icon = LoadIconW(NULL, MAKEINTRESOURCEW(32512));
    const WCHAR *name = L"Document";
    if (use_file) {
        name = path;
        for (const WCHAR *c = path; *c; c++) if (*c == '\\' || *c == '/') name = c + 1;
    }
    HGLOBAL g = OleMetafilePictFromIconAndLabel(icon, (LPOLESTR)name, path, 0);
    if (owned) DestroyIcon(icon);
    return g;
}
