/*
 * oledlgtest — oledlg's Insert Object and Paste Special dialogs.
 *
 * Registers three test classes (insertable, insertable but excluded by
 * the caller, not insertable) and a ProgID that marks a fourth class
 * insertable, then drives the dialog through its hook: the hook sees
 * WM_INITDIALOG with the caller's structure, posts itself WM_APP, and
 * there checks the dialog and presses its buttons.  Checks the object
 * type list, Create New, Create from File (typed name, missing file, the
 * Link check box), switching between the two, the caption, the ANSI
 * version, IOF_CREATENEWOBJECT's E_NOTIMPL and the argument checks, and
 * Display As Icon: the picture handed back (hMetaPict, a metafile of the
 * icon and its label from ole32) is played and must draw something.
 *
 * Then Paste Special (OleUIPasteSpecialW/A) over a data object of its own
 * and over the clipboard's: which entries are listed for Paste and for
 * Paste Link, %s as the source's type, the source and result lines, the
 * choice handed back, Display As Icon for an entry that allows it, the
 * argument checks.  Last, ole32's OleMetafilePictFromIconAndLabel and
 * OleGetIconOfFile directly.
 */
#include <windows.h>
#include <objbase.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

typedef UINT (CALLBACK *HOOK)(HWND, UINT, WPARAM, LPARAM);
typedef struct {
    DWORD cbStruct, dwFlags;
    HWND hWndOwner;
    LPCWSTR lpszCaption;
    HOOK lpfnHook;
    LPARAM lCustData;
    HINSTANCE hInstance;
    LPCWSTR lpszTemplate;
    HRSRC hResource;
    CLSID clsid;
    LPWSTR lpszFile;
    UINT cchFile, cClsidExclude;
    CLSID *lpClsidExclude;
    IID iid;
    DWORD oleRender;
    void *lpFormatEtc, *lpIOleClientSite, *lpIStorage;
    void **ppvObj;
    LONG sc;
    HGLOBAL hMetaPict;
} IOW;
typedef struct {
    DWORD cbStruct, dwFlags;
    HWND hWndOwner;
    LPCSTR lpszCaption;
    HOOK lpfnHook;
    LPARAM lCustData;
    HINSTANCE hInstance;
    LPCSTR lpszTemplate;
    HRSRC hResource;
    CLSID clsid;
    LPSTR lpszFile;
    UINT cchFile, cClsidExclude;
    CLSID *lpClsidExclude;
    IID iid;
    DWORD oleRender;
    void *lpFormatEtc, *lpIOleClientSite, *lpIStorage;
    void **ppvObj;
    LONG sc;
    HGLOBAL hMetaPict;
} IOA;

#define IOF_SELECTCREATENEW       0x0002
#define IOF_SELECTCREATEFROMFILE  0x0004
#define IOF_CHECKLINK             0x0008
#define IOF_CREATENEWOBJECT       0x0020
#define IOF_DISABLELINK           0x0100
#define IOF_CHECKDISPLAYASICON    0x0010
HMETAFILE WINAPI SetMetaFileBitsEx(UINT n, const BYTE *bits);
BOOL WINAPI PlayMetaFile(HDC dc, HMETAFILE mf);
BOOL WINAPI DeleteMetaFile(HMETAFILE mf);
int WINAPI SetMapMode(HDC dc, int mode);
BOOL WINAPI SetViewportExtEx(HDC dc, int x, int y, LPSIZE old);

/* a picture of an object as an icon (CF_METAFILEPICT): its header, and
 * played into 64 x 64 white pixels it draws on some of them; freed */
static void check_pict(const char *what, HGLOBAL g)
{
    char name[96];
    METAFILEPICT *p = g ? GlobalLock(g) : NULL;
    snprintf(name, sizeof name, "%s: a picture", what);
    CHECK(name, p != NULL);
    if (!p) return;
    snprintf(name, sizeof name, "%s: MM_ANISOTROPIC, its size in HIMETRIC", what);
    CHECK(name, p->mm == MM_ANISOTROPIC && p->xExt >= 600 && p->yExt >= 600 && p->hMF);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 64; bi.bmiHeader.biHeight = -64;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    DWORD *px = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    int drawn = 0;
    if (bmp && px) {
        HGDIOBJ old = SelectObject(dc, bmp);
        for (int i = 0; i < 64 * 64; i++) px[i] = 0xFFFFFFFF;
        SetMapMode(dc, MM_ANISOTROPIC);
        SetViewportExtEx(dc, 64, 64, NULL);
        PlayMetaFile(dc, p->hMF);
        GdiFlush();
        for (int i = 0; i < 64 * 64; i++) if ((px[i] & 0xFFFFFF) != 0xFFFFFF) drawn++;
        SelectObject(dc, old);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
    snprintf(name, sizeof name, "%s: it draws the icon (%d pixels)", what, drawn);
    CHECK(name, drawn > 40);
    DeleteMetaFile(p->hMF);
    GlobalUnlock(g);
    GlobalFree(g);
}

/* NovaOS's control IDs */
enum { ID_NEW = 2100, ID_FROMFILE, ID_LINK, ID_LIST, ID_ICON, ID_FILE = 2107, ID_RESULT = 2109, ID_HELP = 1038 };

#define K_INSERT  L"{0D5B9C10-6A2E-4F33-9B71-1E0C0A11D001}"
#define K_EXCLUDE L"{0D5B9C10-6A2E-4F33-9B71-1E0C0A11D002}"
#define K_PLAIN   L"{0D5B9C10-6A2E-4F33-9B71-1E0C0A11D003}"
#define K_PROGID  L"{0D5B9C10-6A2E-4F33-9B71-1E0C0A11D004}"
#define PROGID    L"NovaOS.OledlgTest.1"
static const CLSID C_INSERT  = { 0x0D5B9C10, 0x6A2E, 0x4F33, { 0x9B, 0x71, 0x1E, 0x0C, 0x0A, 0x11, 0xD0, 0x01 } };
static CLSID C_EXCLUDE       = { 0x0D5B9C10, 0x6A2E, 0x4F33, { 0x9B, 0x71, 0x1E, 0x0C, 0x0A, 0x11, 0xD0, 0x02 } };
static const CLSID C_PROGID  = { 0x0D5B9C10, 0x6A2E, 0x4F33, { 0x9B, 0x71, 0x1E, 0x0C, 0x0A, 0x11, 0xD0, 0x04 } };

static void set_key(const WCHAR *path, const WCHAR *value)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL)) {
        printf("oledlgtest: cannot create HKCR\\%ls\n", path);
        return;
    }
    if (value) RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)value, (DWORD)((wcslen(value) + 1) * sizeof(WCHAR)));
    RegCloseKey(k);
}

static void unregister(void)
{
    RegDeleteTreeW(HKEY_CLASSES_ROOT, L"CLSID\\" K_INSERT);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, L"CLSID\\" K_EXCLUDE);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, L"CLSID\\" K_PLAIN);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, L"CLSID\\" K_PROGID);
    RegDeleteTreeW(HKEY_CLASSES_ROOT, PROGID);
}

static void register_classes(void)
{
    unregister();
    set_key(L"CLSID\\" K_INSERT, L"NovaOS Test Object");
    set_key(L"CLSID\\" K_INSERT L"\\Insertable", NULL);
    set_key(L"CLSID\\" K_EXCLUDE, L"NovaOS Excluded Object");
    set_key(L"CLSID\\" K_EXCLUDE L"\\Insertable", NULL);
    set_key(L"CLSID\\" K_PLAIN, L"NovaOS Plain Object");
    set_key(L"CLSID\\" K_PROGID, L"NovaOS ProgID Object");     /* (insertable by its ProgID) */
    set_key(PROGID, L"NovaOS ProgID Object");
    set_key(PROGID L"\\Insertable", NULL);
    set_key(PROGID L"\\CLSID", K_PROGID);
}

/* ---- the scenarios, run from the hook -------------------------------------- */

enum { S_NEW, S_FILE, S_MISSING, S_SWITCH, S_ANSI, S_CREATE, S_HELP, S_ICON };
static int scenario;
static void *init_lparam;
static WCHAR exe[MAX_PATH];

static int listed(HWND dlg, const WCHAR *name)
{
    return SendDlgItemMessageW(dlg, ID_LIST, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)name) >= 0;
}

static void select_name(HWND dlg, const WCHAR *name)
{
    LRESULT i = SendDlgItemMessageW(dlg, ID_LIST, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)name);
    SendDlgItemMessageW(dlg, ID_LIST, LB_SETCURSEL, i, 0);
    SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(ID_LIST, LBN_SELCHANGE), (LPARAM)GetDlgItem(dlg, ID_LIST));
}

static void act(HWND dlg)
{
    WCHAR text[260];
    switch (scenario) {
    case S_NEW: {
        GetWindowTextW(dlg, text, 260);
        CHECK("caption", !wcscmp(text, L"Insert Thing"));
        CHECK("Create New chosen", IsDlgButtonChecked(dlg, ID_NEW) == BST_CHECKED &&
                                   IsDlgButtonChecked(dlg, ID_FROMFILE) != BST_CHECKED);
        CHECK("list shown", IsWindowVisible(GetDlgItem(dlg, ID_LIST)) && !IsWindowVisible(GetDlgItem(dlg, ID_FILE)));
        CHECK("insertable class listed", listed(dlg, L"NovaOS Test Object"));
        CHECK("ProgID's class listed", listed(dlg, L"NovaOS ProgID Object"));
        CHECK("excluded class left out", !listed(dlg, L"NovaOS Excluded Object"));
        CHECK("plain class left out", !listed(dlg, L"NovaOS Plain Object"));
        LRESULT sel = SendDlgItemMessageW(dlg, ID_LIST, LB_GETCURSEL, 0, 0);
        text[0] = 0;
        if (sel >= 0) SendDlgItemMessageW(dlg, ID_LIST, LB_GETTEXT, sel, (LPARAM)text);
        CHECK("caller's class picked", !wcscmp(text, L"NovaOS Test Object"));
        GetDlgItemTextW(dlg, ID_RESULT, text, 260);
        CHECK("result names the class", wcsstr(text, L"NovaOS Test Object") != NULL);
        CHECK("Display As Icon offered, not checked", IsWindowEnabled(GetDlgItem(dlg, ID_ICON)) &&
                                                      IsDlgButtonChecked(dlg, ID_ICON) != BST_CHECKED);
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    }
    case S_FILE:
        CHECK("Create from File chosen", IsDlgButtonChecked(dlg, ID_FROMFILE) == BST_CHECKED);
        CHECK("file box shown", IsWindowVisible(GetDlgItem(dlg, ID_FILE)) && !IsWindowVisible(GetDlgItem(dlg, ID_LIST)));
        CHECK("IOF_DISABLELINK", !IsWindowEnabled(GetDlgItem(dlg, ID_LINK)));
        SetDlgItemTextW(dlg, ID_FILE, exe);
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case S_MISSING:
        SetDlgItemTextW(dlg, ID_FILE, L"C:\\No such folder\\no such file.txt");
        SendMessageW(dlg, WM_COMMAND, IDOK, 0);
        CHECK("missing file keeps the dialog", IsWindow(dlg) && IsWindowVisible(dlg));
        GetDlgItemTextW(dlg, ID_RESULT, text, 260);
        CHECK("missing file said", wcsstr(text, L"no file") != NULL);
        PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
        break;
    case S_SWITCH:
        SendDlgItemMessageW(dlg, ID_NEW, BM_CLICK, 0, 0);
        CHECK("switched to Create New", IsDlgButtonChecked(dlg, ID_NEW) == BST_CHECKED &&
                                        IsWindowVisible(GetDlgItem(dlg, ID_LIST)));
        select_name(dlg, L"NovaOS ProgID Object");
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case S_ANSI:
        CHECK("Link checked", IsDlgButtonChecked(dlg, ID_LINK) == BST_CHECKED && IsWindowEnabled(GetDlgItem(dlg, ID_LINK)));
        GetDlgItemTextW(dlg, ID_FILE, text, 260);
        CHECK("caller's file name shown", !wcscmp(text, L"C:\\old.txt"));
        SetDlgItemTextW(dlg, ID_FILE, exe);
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case S_CREATE:
        CHECK("no Help without IOF_SHOWHELP", !IsWindowVisible(GetDlgItem(dlg, ID_HELP)));
        select_name(dlg, L"NovaOS Test Object");
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case S_ICON:
        select_name(dlg, L"NovaOS Test Object");
        SendDlgItemMessageW(dlg, ID_ICON, BM_CLICK, 0, 0);
        CHECK("Display As Icon checked", IsDlgButtonChecked(dlg, ID_ICON) == BST_CHECKED);
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case S_HELP:
        CHECK("no choice asked: Create New", IsDlgButtonChecked(dlg, ID_NEW) == BST_CHECKED);
        CHECK("IOF_SHOWHELP: Help", IsWindowVisible(GetDlgItem(dlg, ID_HELP)));
        PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
        break;
    }
}

static UINT CALLBACK hook(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (msg == WM_INITDIALOG) {
        init_lparam = (void *)lp;
        PostMessageW(dlg, WM_APP, 0, 0);
        return 0;
    }
    if (msg == WM_APP) {
        act(dlg);
        return 1;
    }
    return 0;
}

static void init_w(IOW *io, WCHAR *file, UINT cch, DWORD flags)
{
    ZeroMemory(io, sizeof *io);
    io->cbStruct = sizeof *io;
    io->dwFlags = flags;
    io->lpfnHook = hook;
    io->lpszFile = file;
    io->cchFile = cch;
    io->lpClsidExclude = &C_EXCLUDE;
    io->cClsidExclude = 1;
}

/* ---- Paste Special ----------------------------------------------------------- */

typedef struct { FORMATETC fmtetc; LPCWSTR lpstrFormatName, lpstrResultText; DWORD dwFlags, dwScratchSpace; } PEW;
typedef struct { FORMATETC fmtetc; LPCSTR lpstrFormatName, lpstrResultText; DWORD dwFlags, dwScratchSpace; } PEA;
typedef struct {
    DWORD cbStruct, dwFlags;
    HWND hWndOwner;
    LPCWSTR lpszCaption;
    HOOK lpfnHook;
    LPARAM lCustData;
    HINSTANCE hInstance;
    LPCWSTR lpszTemplate;
    HRSRC hResource;
    IDataObject *lpSrcDataObj;
    PEW *arrPasteEntries;
    int cPasteEntries;
    UINT *arrLinkTypes;
    int cLinkTypes;
    UINT cClsidExclude;
    CLSID *lpClsidExclude;
    int nSelectedIndex;
    BOOL fLink;
    HGLOBAL hMetaPict;
    SIZE sizel;
} PSW;
typedef struct {
    DWORD cbStruct, dwFlags;
    HWND hWndOwner;
    LPCSTR lpszCaption;
    HOOK lpfnHook;
    LPARAM lCustData;
    HINSTANCE hInstance;
    LPCSTR lpszTemplate;
    HRSRC hResource;
    IDataObject *lpSrcDataObj;
    PEA *arrPasteEntries;
    int cPasteEntries;
    UINT *arrLinkTypes;
    int cLinkTypes;
    UINT cClsidExclude;
    CLSID *lpClsidExclude;
    int nSelectedIndex;
    BOOL fLink;
    HGLOBAL hMetaPict;
    SIZE sizel;
} PSA;

#define PSF_SELECTPASTE      0x0002
#define PSF_SELECTPASTELINK  0x0004
#define PSF_CHECKDISPLAYASICON 0x0008
#define OLEUIPASTE_PASTE     512
#define OLEUIPASTE_ENABLEICON 2048
#define OLEUIPASTE_LINKTYPE1 1
enum { PS_PASTE = 500, PS_LINK, PS_LIST = 504, PS_SOURCE = 506, PS_RESULT = 508, PS_ICON = 509 };

/* a data object offering the test format, the link source, text and an
 * Object Descriptor (type "Test Doc", copied from "C:\Docs\a.tdoc") */
static UINT cf_test, cf_link, cf_desc;
static LONG obj_refs;
static HGLOBAL make_global(const void *p, SIZE_T n)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
    if (g) { memcpy(GlobalLock(g), p, n); GlobalUnlock(g); }
    return g;
}
static HRESULT STDMETHODCALLTYPE do_qi(IDataObject *This, REFIID riid, void **out) { (void)riid; *out = This; obj_refs++; return S_OK; }
static ULONG STDMETHODCALLTYPE do_addref(IDataObject *This) { (void)This; return (ULONG)++obj_refs; }
static ULONG STDMETHODCALLTYPE do_release(IDataObject *This) { (void)This; return (ULONG)--obj_refs; }
static HRESULT STDMETHODCALLTYPE do_querygetdata(IDataObject *This, FORMATETC *f)
{
    (void)This;
    if (!(f->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
    return f->cfFormat == cf_test || f->cfFormat == cf_link || f->cfFormat == cf_desc || f->cfFormat == CF_UNICODETEXT ? S_OK : DV_E_FORMATETC;
}
static HRESULT STDMETHODCALLTYPE do_getdata(IDataObject *This, FORMATETC *f, STGMEDIUM *m)
{
    if (do_querygetdata(This, f)) return DV_E_FORMATETC;
    m->tymed = TYMED_HGLOBAL;
    m->pUnkForRelease = NULL;
    if (f->cfFormat == cf_desc) {
        BYTE block[200];
        memset(block, 0, sizeof block);
        static const WCHAR type[] = L"Test Doc", src[] = L"C:\\Docs\\a.tdoc";
        *(DWORD *)block = sizeof block;
        *(DWORD *)(block + 44) = 52;
        *(DWORD *)(block + 48) = 52 + sizeof type;
        memcpy(block + 52, type, sizeof type);
        memcpy(block + 52 + sizeof type, src, sizeof src);
        m->hGlobal = make_global(block, sizeof block);
    } else m->hGlobal = make_global(L"x", 4);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE do_notimpl(void) { return E_NOTIMPL; }
static struct {
    void *qi, *addref, *release, *getdata, *getdatahere, *querygetdata, *canonical, *setdata, *enumfmt, *dadvise, *dunadvise, *enumdadvise;
} do_vtbl = { (void *)do_qi, (void *)do_addref, (void *)do_release, (void *)do_getdata, (void *)do_notimpl, (void *)do_querygetdata,
              (void *)do_notimpl, (void *)do_notimpl, (void *)do_notimpl, (void *)do_notimpl, (void *)do_notimpl, (void *)do_notimpl };
static struct { void *vtbl; } test_obj = { &do_vtbl };

enum { P_PASTE, P_LINK, P_CLIP, P_ANSI, P_ICON };
static int pscenario;

static int ps_listed(HWND dlg, const WCHAR *name)
{
    return SendDlgItemMessageW(dlg, PS_LIST, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)name) >= 0;
}

static void ps_act(HWND dlg)
{
    WCHAR text[300];
    switch (pscenario) {
    case P_PASTE: {
        GetDlgItemTextW(dlg, PS_SOURCE, text, 300);
        CHECK("PS: source shown", !wcscmp(text, L"Source: C:\\Docs\\a.tdoc"));
        CHECK("PS: Paste chosen", IsDlgButtonChecked(dlg, PS_PASTE) == BST_CHECKED);
        CHECK("PS: Paste Link offered", IsWindowEnabled(GetDlgItem(dlg, PS_LINK)));
        CHECK("PS: %s is the type", ps_listed(dlg, L"Test Doc Object"));
        CHECK("PS: text listed", ps_listed(dlg, L"Unformatted Text"));
        CHECK("PS: missing format left out", !ps_listed(dlg, L"Bitmap"));
        CHECK("PS: link-only entry left out", !ps_listed(dlg, L"Test Doc (link)"));
        GetDlgItemTextW(dlg, PS_RESULT, text, 300);
        CHECK("PS: result text", !wcscmp(text, L"Inserts the Test Doc here."));
        CHECK("PS: Display As Icon for an entry that allows it", IsWindowEnabled(GetDlgItem(dlg, PS_ICON)));
        LRESULT i = SendDlgItemMessageW(dlg, PS_LIST, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)L"Unformatted Text");
        SendDlgItemMessageW(dlg, PS_LIST, LB_SETCURSEL, i, 0);
        SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(PS_LIST, LBN_SELCHANGE), (LPARAM)GetDlgItem(dlg, PS_LIST));
        GetDlgItemTextW(dlg, PS_RESULT, text, 300);
        CHECK("PS: result follows the pick", !wcscmp(text, L"Inserts plain text."));
        CHECK("PS: no Display As Icon for text", !IsWindowEnabled(GetDlgItem(dlg, PS_ICON)));
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    }
    case P_LINK:
        CHECK("PS: Paste Link chosen", IsDlgButtonChecked(dlg, PS_LINK) == BST_CHECKED);
        CHECK("PS: link entry listed", ps_listed(dlg, L"Test Doc (link)"));
        CHECK("PS: paste-only entry not linked", !ps_listed(dlg, L"Unformatted Text"));
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case P_CLIP:
        CHECK("PS: clipboard text listed", ps_listed(dlg, L"Unformatted Text"));
        CHECK("PS: no link types, no Paste Link", !IsWindowEnabled(GetDlgItem(dlg, PS_LINK)));
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case P_ICON:
        SendDlgItemMessageW(dlg, PS_ICON, BM_CLICK, 0, 0);
        CHECK("PS: Display As Icon checked", IsDlgButtonChecked(dlg, PS_ICON) == BST_CHECKED);
        PostMessageW(dlg, WM_COMMAND, IDOK, 0);
        break;
    case P_ANSI:
        CHECK("PS A: entry converted", ps_listed(dlg, L"Test Doc Object"));
        PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
        break;
    }
}

static UINT CALLBACK ps_hook(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp; (void)lp;
    if (msg == WM_INITDIALOG) { PostMessageW(dlg, WM_APP, 0, 0); return 0; }
    if (msg == WM_APP) { ps_act(dlg); return 1; }
    return 0;
}

static void paste_special_tests(HMODULE m)
{
    UINT (WINAPI *ps)(PSW *) = (UINT (WINAPI *)(PSW *))GetProcAddress(m, "OleUIPasteSpecialW");
    UINT (WINAPI *ps_a)(PSA *) = (UINT (WINAPI *)(PSA *))GetProcAddress(m, "OleUIPasteSpecialA");
    CHECK("oledlg's Paste Special", ps && ps_a);
    if (!ps || !ps_a) return;
    cf_test = RegisterClipboardFormatW(L"NovaOS Test Format");
    cf_link = RegisterClipboardFormatW(L"NovaOS Link Source");
    cf_desc = RegisterClipboardFormatW(L"Object Descriptor");
    PEW e[4];
    memset(e, 0, sizeof e);
    FORMATETC f = { 0, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    f.cfFormat = (CLIPFORMAT)cf_test;
    e[0].fmtetc = f; e[0].lpstrFormatName = L"%s Object"; e[0].lpstrResultText = L"Inserts the %s here."; e[0].dwFlags = OLEUIPASTE_PASTE | OLEUIPASTE_ENABLEICON;
    f.cfFormat = CF_UNICODETEXT;
    e[1].fmtetc = f; e[1].lpstrFormatName = L"Unformatted Text"; e[1].lpstrResultText = L"Inserts plain text."; e[1].dwFlags = 0;
    f.cfFormat = CF_DIB;
    e[2].fmtetc = f; e[2].lpstrFormatName = L"Bitmap"; e[2].lpstrResultText = L"Inserts a picture."; e[2].dwFlags = 0;
    f.cfFormat = (CLIPFORMAT)cf_test;
    e[3].fmtetc = f; e[3].lpstrFormatName = L"%s (link)"; e[3].lpstrResultText = L"Links to the %s."; e[3].dwFlags = OLEUIPASTE_LINKTYPE1;
    UINT links[1] = { cf_link };
    PSW p;

    memset(&p, 0, sizeof p);
    p.cbStruct = sizeof p;
    CHECK("PS: NULL", ps(NULL) == 101);
    p.cbStruct = 8;
    CHECK("PS: cbStruct", ps(&p) == 103);
    p.cbStruct = sizeof p;
    CHECK("PS: no entries", ps(&p) == 117 /* OLEUI_IOERR_ARRPASTEENTRIESINVALID */);
    p.arrPasteEntries = e; p.cPasteEntries = 4;
    p.cLinkTypes = 9; p.arrLinkTypes = links;
    CHECK("PS: too many link types", ps(&p) == 118 /* OLEUI_IOERR_ARRLINKTYPESINVALID */);

    p.cLinkTypes = 1;
    p.lpSrcDataObj = (IDataObject *)&test_obj;
    p.lpfnHook = ps_hook;
    p.nSelectedIndex = -1;
    pscenario = P_PASTE;
    obj_refs = 1;
    UINT r = ps(&p);
    CHECK("PS: OK", r == 1);
    CHECK("PS: the text entry", p.nSelectedIndex == 1 && !p.fLink && (p.dwFlags & PSF_SELECTPASTE) && !(p.dwFlags & PSF_SELECTPASTELINK));
    CHECK("PS: caller's object kept", p.lpSrcDataObj == (IDataObject *)&test_obj && obj_refs == 1);

    p.dwFlags = PSF_SELECTPASTELINK;
    pscenario = P_LINK;
    r = ps(&p);
    CHECK("PS link: OK", r == 1);
    CHECK("PS link: the link entry", p.nSelectedIndex == 3 && p.fLink && (p.dwFlags & PSF_SELECTPASTELINK));

    p.dwFlags = 0;
    p.hMetaPict = NULL;
    pscenario = P_ICON;
    r = ps(&p);
    CHECK("PS icon: OK", r == 1 && p.nSelectedIndex == 0 && (p.dwFlags & PSF_CHECKDISPLAYASICON));
    check_pict("PS icon", p.hMetaPict);

    /* the clipboard's own data object */
    if (OpenClipboard(NULL)) {
        EmptyClipboard();
        SetClipboardData(CF_UNICODETEXT, make_global(L"clip", 10));
        CloseClipboard();
    }
    memset(&p, 0, sizeof p);
    p.cbStruct = sizeof p;
    p.arrPasteEntries = e + 1; p.cPasteEntries = 1;
    p.lpfnHook = ps_hook;
    pscenario = P_CLIP;
    r = ps(&p);
    CHECK("PS clipboard: OK", r == 1 && p.nSelectedIndex == 0);
    CHECK("PS clipboard: the data object handed back", p.lpSrcDataObj != NULL);
    if (p.lpSrcDataObj) p.lpSrcDataObj->lpVtbl->Release(p.lpSrcDataObj);

    /* the ANSI version */
    PEA ea[1];
    memset(ea, 0, sizeof ea);
    ea[0].fmtetc = e[0].fmtetc; ea[0].lpstrFormatName = "%s Object"; ea[0].lpstrResultText = "Inserts the %s here."; ea[0].dwFlags = OLEUIPASTE_PASTE;
    PSA pa;
    memset(&pa, 0, sizeof pa);
    pa.cbStruct = sizeof pa;
    pa.lpSrcDataObj = (IDataObject *)&test_obj;
    pa.arrPasteEntries = ea; pa.cPasteEntries = 1;
    pa.lpfnHook = ps_hook;
    pscenario = P_ANSI;
    CHECK("PS A: Cancel", ps_a(&pa) == 2 && pa.lpSrcDataObj == (IDataObject *)&test_obj);
}

int main(void)
{
    HMODULE m = LoadLibraryA("oledlg.dll");
    UINT (WINAPI *insert)(IOW *) = m ? (UINT (WINAPI *)(IOW *))GetProcAddress(m, "OleUIInsertObjectW") : NULL;
    UINT (WINAPI *insert_a)(IOA *) = m ? (UINT (WINAPI *)(IOA *))GetProcAddress(m, "OleUIInsertObjectA") : NULL;
    CHECK("oledlg's Insert Object", insert && insert_a);
    if (!insert || !insert_a) {
        printf("oledlgtest: %d passed, %d failed (%d-bit)\n", pass, fail, (int)sizeof(void *) * 8);
        return 1;
    }
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    WCHAR file[MAX_PATH];
    IOW io;

    /* ---- the argument checks (no dialog) ---- */
    CHECK("NULL", insert(NULL) == 101 /* OLEUI_ERR_STRUCTURENULL */);
    init_w(&io, file, MAX_PATH, 0);
    io.cbStruct = 12;
    CHECK("cbStruct", insert(&io) == 103 /* OLEUI_ERR_CBSTRUCTINCORRECT */);
    init_w(&io, NULL, MAX_PATH, 0);
    CHECK("no file buffer", insert(&io) == 116 /* OLEUI_IOERR_LPSZFILEINVALID */);
    init_w(&io, file, 0, 0);
    CHECK("cchFile 0", insert(&io) == 125 /* OLEUI_IOERR_CCHFILEINVALID */);
    init_w(&io, file, MAX_PATH, 0);
    io.lpClsidExclude = NULL;
    CHECK("exclusions without a list", insert(&io) == 124 /* OLEUI_IOERR_LPCLSIDEXCLUDEINVALID */);

    register_classes();

    /* ---- Create New ---- */
    file[0] = 0;
    init_w(&io, file, MAX_PATH, IOF_SELECTCREATENEW);
    io.lpszCaption = L"Insert Thing";
    io.clsid = C_INSERT;
    io.lCustData = 0x1234;
    scenario = S_NEW;
    UINT r = insert(&io);
    CHECK("Create New: OK", r == 1 /* OLEUI_OK */);
    CHECK("hook got the structure", init_lparam == &io && io.lCustData == 0x1234);
    CHECK("Create New: the class", !memcmp(&io.clsid, &C_INSERT, sizeof(CLSID)));
    CHECK("Create New: flags", (io.dwFlags & IOF_SELECTCREATENEW) && !(io.dwFlags & IOF_SELECTCREATEFROMFILE));

    /* ---- Create from File ---- */
    init_w(&io, file, MAX_PATH, IOF_SELECTCREATEFROMFILE | IOF_DISABLELINK);
    scenario = S_FILE;
    r = insert(&io);
    CHECK("from file: OK", r == 1);
    CHECK("from file: the name", !wcscmp(file, exe));
    CHECK("from file: flags", (io.dwFlags & IOF_SELECTCREATEFROMFILE) && !(io.dwFlags & (IOF_SELECTCREATENEW | IOF_CHECKLINK)) &&
                              (io.dwFlags & IOF_DISABLELINK));

    /* ---- a missing file, then Cancel ---- */
    lstrcpyW(file, L"untouched");
    init_w(&io, file, MAX_PATH, IOF_SELECTCREATEFROMFILE);
    scenario = S_MISSING;
    r = insert(&io);
    CHECK("missing file: Cancel", r == 2 /* OLEUI_CANCEL */);
    CHECK("Cancel leaves the buffer", !wcscmp(file, L"untouched"));

    /* ---- from file to Create New ---- */
    init_w(&io, file, MAX_PATH, IOF_SELECTCREATEFROMFILE | IOF_CHECKLINK);
    scenario = S_SWITCH;
    r = insert(&io);
    CHECK("switch: OK", r == 1);
    CHECK("switch: the ProgID's class", !memcmp(&io.clsid, &C_PROGID, sizeof(CLSID)));
    CHECK("switch: flags", (io.dwFlags & IOF_SELECTCREATENEW) && !(io.dwFlags & (IOF_SELECTCREATEFROMFILE | IOF_CHECKLINK)));

    /* ---- the ANSI version, linked ---- */
    char afile[MAX_PATH] = "C:\\old.txt", aexe[MAX_PATH];
    IOA a;
    ZeroMemory(&a, sizeof a);
    a.cbStruct = sizeof a;
    a.dwFlags = IOF_SELECTCREATEFROMFILE | IOF_CHECKLINK;
    a.lpfnHook = hook;
    a.lpszFile = afile;
    a.cchFile = MAX_PATH;
    scenario = S_ANSI;
    init_lparam = NULL;
    r = insert_a(&a);
    WideCharToMultiByte(CP_ACP, 0, exe, -1, aexe, MAX_PATH, NULL, NULL);
    CHECK("A: OK", r == 1);
    CHECK("A: hook got the A structure", init_lparam == &a);
    CHECK("A: the name", !strcmp(afile, aexe));
    CHECK("A: linked", (a.dwFlags & IOF_SELECTCREATEFROMFILE) && (a.dwFlags & IOF_CHECKLINK));
    CHECK("A: the A size kept", a.cbStruct == sizeof a);
    CHECK("A: bad size", (a.cbStruct = 8, insert_a(&a)) == 103);

    /* ---- IOF_CREATENEWOBJECT: the object is not made here ---- */
    init_w(&io, file, MAX_PATH, IOF_SELECTCREATENEW | IOF_CREATENEWOBJECT);
    scenario = S_CREATE;
    r = insert(&io);
    CHECK("create object: SCODEHASERROR", r == 123 /* OLEUI_IOERR_SCODEHASERROR */);
    CHECK("create object: E_NOTIMPL", io.sc == (LONG)0x80004001);
    CHECK("create object: the class", !memcmp(&io.clsid, &C_INSERT, sizeof(CLSID)));

    /* ---- flags 1 (IOF_SHOWHELP) alone, as OpenOffice's code passes them ---- */
    char hfile[MAX_PATH] = "";
    ZeroMemory(&a, sizeof a);
    a.cbStruct = sizeof a;
    a.dwFlags = 1;
    a.lpfnHook = hook;
    a.lpszFile = hfile;
    a.cchFile = MAX_PATH;
    scenario = S_HELP;
    CHECK("Help shown, Cancel", insert_a(&a) == 2);

    /* ---- Display As Icon ---- */
    init_w(&io, file, MAX_PATH, IOF_SELECTCREATENEW);
    scenario = S_ICON;
    r = insert(&io);
    CHECK("icon: OK", r == 1 && (io.dwFlags & IOF_CHECKDISPLAYASICON) && !memcmp(&io.clsid, &C_INSERT, sizeof(CLSID)));
    check_pict("Insert Object icon", io.hMetaPict);

    unregister();
    paste_special_tests(m);

    /* ---- ole32's pictures, directly ---- */
    HMODULE ole = LoadLibraryA("ole32.dll");
    HGLOBAL (WINAPI *from_icon)(HICON, LPOLESTR, LPOLESTR, UINT) = ole ?
        (HGLOBAL (WINAPI *)(HICON, LPOLESTR, LPOLESTR, UINT))GetProcAddress(ole, "OleMetafilePictFromIconAndLabel") : NULL;
    HGLOBAL (WINAPI *of_file)(LPOLESTR, BOOL) = ole ? (HGLOBAL (WINAPI *)(LPOLESTR, BOOL))GetProcAddress(ole, "OleGetIconOfFile") : NULL;
    CHECK("ole32's icon pictures", from_icon && of_file);
    if (from_icon) check_pict("OleMetafilePictFromIconAndLabel", from_icon(LoadIconW(NULL, MAKEINTRESOURCEW(32512)), L"Label", NULL, 0));
    if (of_file) check_pict("OleGetIconOfFile", of_file(exe, TRUE));
    printf("oledlgtest: %d passed, %d failed (%d-bit)\n", pass, fail, (int)sizeof(void *) * 8);
    return fail ? 1 : 0;
}
