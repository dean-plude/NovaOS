/*
 * oledlg.dll — the OLE user-interface dialogs.
 *
 * Insert Object (OleUIInsertObjectW/A) is a dialog: "Create New" lists
 * the object types registered as insertable (an HKEY_CLASSES_ROOT\CLSID
 * key with an Insertable subkey, or a ProgID with Insertable and CLSID
 * subkeys; its name is the key's default value), less the caller's
 * excluded classes, and hands back the chosen class's CLSID; "Create from
 * File" hands back a file's path, typed or picked with Browse (the
 * GetOpenFileName dialog).  The caller's flags pick the starting choice
 * and disable Link, and a hook (lpfnHook) sees the dialog's messages
 * first, with the caller's structure in WM_INITDIALOG.  Display As Icon
 * hands back the object's icon and name as a metafile picture
 * (hMetaPict, from ole32's OleGetIconOfClass or OleGetIconOfFile) with
 * IOF_CHECKDISPLAYASICON.  Not done yet: a custom template (lpszTemplate,
 * hResource; the built-in dialog is shown), Change Icon, and creating
 * the object for the caller (IOF_CREATENEWOBJECT, IOF_CREATEFILEOBJECT,
 * IOF_CREATELINKOBJECT: sc says E_NOTIMPL and the answer is
 * OLEUI_IOERR_SCODEHASERROR).  A program that creates the object itself
 * from the CLSID or the file needs none of that: OpenOffice's
 * embeddedobj/source/msole/xdialogcreator.cxx, for one, calls
 * OleUIInsertObjectA with only the file buffer set, reads clsid or the
 * file name after OLEUI_OK, and makes the object with its own code.  (Its
 * dwFlags is IOF_SELECTCREATENEW || IOF_DISABLELINK, a logical or: 1,
 * IOF_SHOWHELP; with neither choice asked for, the dialog starts on
 * Create New.)
 *
 * Paste Special (OleUIPasteSpecialW/A) is a dialog too: Paste lists the
 * caller's entries (arrPasteEntries) whose format the source data object
 * offers (QueryGetData), Paste Link those marked for a link type
 * (OLEUIPASTE_LINKTYPEn, or LINKANYTYPE) that the source offers
 * (arrLinkTypes); "%s" in an entry's name and result text is the source's
 * full user type name, from its Object Descriptor, which also gives the
 * Source line.  OK hands back the entry's index (nSelectedIndex), fLink
 * and PSF_SELECTPASTE or PSF_SELECTPASTELINK.  With no lpSrcDataObj the
 * clipboard's data object (OleGetClipboard) is used and handed back for
 * the caller to release.  Display As Icon, for an entry marked
 * OLEUIPASTE_ENABLEICON, hands back the source's icon (its class's, from
 * the Object Descriptor) and type name as hMetaPict with
 * PSF_CHECKDISPLAYASICON.  Not done: excluding classes, and watching the
 * clipboard while the dialog is up.
 *
 * The other dialogs (Change Icon, Edit Links, Convert, Busy, Object
 * Properties, Change Source) still answer as if the user pressed Cancel,
 * which every caller handles.
 */
#include <windows.h>
#include <objbase.h>

#define OLEDLG __declspec(dllexport)

#define OLEUI_OK_                           1
#define OLEUI_CANCEL_                       2
#define OLEUI_ERR_STRUCTURENULL_            101
#define OLEUI_ERR_CBSTRUCTINCORRECT_        103
#define OLEUI_ERR_STANDARDMAX_              116
#define OLEUI_IOERR_LPSZFILEINVALID_        (OLEUI_ERR_STANDARDMAX_ + 0)
#define OLEUI_IOERR_SCODEHASERROR_          (OLEUI_ERR_STANDARDMAX_ + 7)
#define OLEUI_IOERR_LPCLSIDEXCLUDEINVALID_  (OLEUI_ERR_STANDARDMAX_ + 8)
#define OLEUI_IOERR_CCHFILEINVALID_         (OLEUI_ERR_STANDARDMAX_ + 9)

#define IOF_SHOWHELP              0x0001
#define IOF_SELECTCREATENEW       0x0002
#define IOF_SELECTCREATEFROMFILE  0x0004
#define IOF_CHECKLINK             0x0008
#define IOF_CHECKDISPLAYASICON    0x0010
#define IOF_CREATENEWOBJECT       0x0020
#define IOF_CREATEFILEOBJECT      0x0040
#define IOF_CREATELINKOBJECT      0x0080
#define IOF_DISABLELINK           0x0100
#define IOF_VERIFYSERVERSEXIST    0x0200
#define IOF_DISABLEDISPLAYASICON  0x0400

/* ole32's pictures of an object as an icon (loaded when asked for) */
static HGLOBAL icon_of(const CLSID *clsid, const WCHAR *file, const WCHAR *label)
{
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    if (!ole) return NULL;
    if (file) {
        HGLOBAL (WINAPI *of_file)(LPOLESTR, BOOL) = (HGLOBAL (WINAPI *)(LPOLESTR, BOOL))GetProcAddress(ole, "OleGetIconOfFile");
        return of_file ? of_file((LPOLESTR)file, TRUE) : NULL;
    }
    HGLOBAL (WINAPI *of_class)(REFCLSID, LPOLESTR, BOOL) = (HGLOBAL (WINAPI *)(REFCLSID, LPOLESTR, BOOL))GetProcAddress(ole, "OleGetIconOfClass");
    return of_class ? of_class(clsid, (LPOLESTR)label, TRUE) : NULL;
}

typedef UINT (CALLBACK *HOOK)(HWND, UINT, WPARAM, LPARAM);

/* OLEUIINSERTOBJECTW and OLEUIINSERTOBJECTA (oledlg.h): the same but for
 * their strings */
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

/* the dialog's controls (NovaOS's own IDs) */
enum { ID_NEW = 2100, ID_FROMFILE, ID_LINK, ID_LIST, ID_ICON, ID_BROWSE = 2106, ID_FILE, ID_RESULT = 2109,
       ID_LISTLABEL = 2111, ID_FILELABEL, ID_HELP = 1038 };

typedef struct {
    IOW *io;                /* (the W structure, or the W copy of an A one) */
    void *orig;             /* the caller's, for the hook */
    CLSID *classes;
    int nclasses;
    WCHAR file[MAX_PATH];
} DLG;

/* ---- the insertable classes ---------------------------------------------- */

static BOOL same_guid(const GUID *a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (unsigned i = 0; i < sizeof *a; i++) if (x[i] != y[i]) return FALSE;
    return TRUE;
}

static int hex(WCHAR c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" */
static BOOL parse_guid(const WCHAR *s, CLSID *g)
{
    static const signed char at[16] = { 1, 3, 5, 7, 10, 12, 15, 17, 20, 22, 25, 27, 29, 31, 33, 35 };
    BYTE b[16];
    if (lstrlenW(s) != 38 || s[0] != '{' || s[9] != '-' || s[14] != '-' || s[19] != '-' || s[24] != '-' || s[37] != '}')
        return FALSE;
    for (int i = 0; i < 16; i++) {
        int h = hex(s[at[i]]), l = hex(s[at[i] + 1]);
        if (h < 0 || l < 0) return FALSE;
        b[i] = (BYTE)(h << 4 | l);
    }
    g->Data1 = (DWORD)b[0] << 24 | (DWORD)b[1] << 16 | (DWORD)b[2] << 8 | b[3];
    g->Data2 = (WORD)(b[4] << 8 | b[5]);
    g->Data3 = (WORD)(b[6] << 8 | b[7]);
    for (int i = 0; i < 8; i++) g->Data4[i] = b[8 + i];
    return TRUE;
}

static BOOL has_subkey(HKEY k, const WCHAR *name)
{
    HKEY s;
    if (RegOpenKeyExW(k, name, 0, KEY_READ, &s)) return FALSE;
    RegCloseKey(s);
    return TRUE;
}

static BOOL default_value(HKEY k, WCHAR *out, DWORD cch)
{
    DWORD type, n = (cch - 1) * sizeof(WCHAR);
    if (RegQueryValueExW(k, NULL, NULL, &type, (BYTE *)out, &n) || type != REG_SZ || n < 2 * sizeof(WCHAR)) return FALSE;
    out[n / sizeof(WCHAR)] = 0;
    return out[0] != 0;
}

static BOOL excluded(const IOW *io, const CLSID *c)
{
    for (UINT i = 0; i < io->cClsidExclude; i++)
        if (same_guid(&io->lpClsidExclude[i], c)) return TRUE;
    return FALSE;
}

static void add_class(HWND list, DLG *d, const CLSID *c, const WCHAR *name)
{
    for (int i = 0; i < d->nclasses; i++) if (same_guid(&d->classes[i], c)) return;
    CLSID *more = HeapReAlloc(GetProcessHeap(), 0, d->classes, (d->nclasses + 1) * sizeof(CLSID));
    if (!more) return;
    d->classes = more;
    d->classes[d->nclasses] = *c;
    LRESULT at = SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)name);
    if (at >= 0) SendMessageW(list, LB_SETITEMDATA, at, d->nclasses);
    d->nclasses++;
}

/* a class's server, for IOF_VERIFYSERVERSEXIST: a LocalServer32 or
 * InprocServer32 key under its CLSID key */
static BOOL has_server(HKEY clsid_key)
{
    return has_subkey(clsid_key, L"LocalServer32") || has_subkey(clsid_key, L"InprocServer32") ||
           has_subkey(clsid_key, L"LocalServer");
}

static void list_classes(HWND list, DLG *d)
{
    HKEY root, k;
    WCHAR key[260], name[260], path[300];
    BOOL verify = (d->io->dwFlags & IOF_VERIFYSERVERSEXIST) != 0;
    /* HKCR\CLSID\{...} with Insertable */
    if (!RegOpenKeyExW(HKEY_CLASSES_ROOT, L"CLSID", 0, KEY_READ, &root)) {
        for (DWORD i = 0; ; i++) {
            DWORD n = 260;
            if (RegEnumKeyExW(root, i, key, &n, NULL, NULL, NULL, NULL)) break;
            CLSID c;
            if (!parse_guid(key, &c) || excluded(d->io, &c)) continue;
            if (RegOpenKeyExW(root, key, 0, KEY_READ, &k)) continue;
            if (has_subkey(k, L"Insertable") && (!verify || has_server(k)) && default_value(k, name, 260))
                add_class(list, d, &c, name);
            RegCloseKey(k);
        }
        RegCloseKey(root);
    }
    /* HKCR\ProgID with Insertable and CLSID */
    for (DWORD i = 0; ; i++) {
        DWORD n = 260;
        if (RegEnumKeyExW(HKEY_CLASSES_ROOT, i, key, &n, NULL, NULL, NULL, NULL)) break;
        if (key[0] == '.' || key[0] == '*' || !lstrcmpiW(key, L"CLSID")) continue;
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k)) continue;
        WCHAR id[64];
        CLSID c;
        HKEY ck, sk;
        if (has_subkey(k, L"Insertable") && !RegOpenKeyExW(k, L"CLSID", 0, KEY_READ, &ck)) {
            if (default_value(ck, id, 64) && parse_guid(id, &c) && !excluded(d->io, &c)) {
                lstrcpyW(path, L"CLSID\\");
                lstrcatW(path, id);
                BOOL ok = !verify;
                name[0] = 0;
                if (!RegOpenKeyExW(HKEY_CLASSES_ROOT, path, 0, KEY_READ, &sk)) {
                    if (verify) ok = has_server(sk);
                    default_value(sk, name, 260);
                    RegCloseKey(sk);
                }
                if (ok && (name[0] || default_value(k, name, 260))) add_class(list, d, &c, name);
            }
            RegCloseKey(ck);
        }
        RegCloseKey(k);
    }
}

/* ---- the dialog ------------------------------------------------------------ */

typedef struct { WORD *p; } TB;
static void t_word(TB *t, WORD w) { *t->p++ = w; }
static void t_str(TB *t, const WCHAR *s) { do t_word(t, *s); while (*s++); }
static void t_item(TB *t, DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const WCHAR *text)
{
    if ((ULONG_PTR)t->p & 2) t_word(t, 0);
    DLGITEMTEMPLATE *it = (DLGITEMTEMPLATE *)t->p;
    it->style = style | WS_CHILD | WS_VISIBLE;
    it->dwExtendedStyle = 0;
    it->x = x; it->y = y; it->cx = cx; it->cy = cy; it->id = id;
    t->p = (WORD *)(it + 1);
    t_word(t, 0xFFFF); t_word(t, cls);
    t_str(t, text);
    t_word(t, 0);
}

static void show(HWND dlg, int id, BOOL on) { ShowWindow(GetDlgItem(dlg, id), on ? SW_SHOW : SW_HIDE); }

/* the result line: what OK will do */
static void describe(HWND dlg, DLG *d)
{
    WCHAR text[400], name[260];
    if (IsDlgButtonChecked(dlg, ID_FROMFILE) == BST_CHECKED) {
        lstrcpyW(text, IsDlgButtonChecked(dlg, ID_LINK) == BST_CHECKED
            ? L"Inserts a picture of the file's contents into your document, linked to the file, so that changes to the file show in your document."
            : L"Inserts the contents of the file as an object into your document, so that you can open it with the program that made it.");
    } else {
        HWND list = GetDlgItem(dlg, ID_LIST);
        LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (sel < 0 || SendMessageW(list, LB_GETTEXTLEN, sel, 0) >= 260) {
            lstrcpyW(text, d->nclasses ? L"Pick the type of object to insert." : L"No program has registered a type of object to insert.");
        } else {
            SendMessageW(list, LB_GETTEXT, sel, (LPARAM)name);
            lstrcpyW(text, L"Inserts a new ");
            lstrcatW(text, name);
            lstrcatW(text, L" object into your document.");
        }
    }
    SetDlgItemTextW(dlg, ID_RESULT, text);
}

static void mode(HWND dlg, DLG *d, BOOL from_file)
{
    CheckRadioButton(dlg, ID_NEW, ID_FROMFILE, from_file ? ID_FROMFILE : ID_NEW);
    show(dlg, ID_LISTLABEL, !from_file);
    show(dlg, ID_LIST, !from_file);
    show(dlg, ID_FILELABEL, from_file);
    show(dlg, ID_FILE, from_file);
    show(dlg, ID_BROWSE, from_file);
    show(dlg, ID_LINK, from_file);
    describe(dlg, d);
}

typedef struct {
    DWORD lStructSize; HWND hwndOwner; HINSTANCE hInstance; LPCWSTR lpstrFilter; LPWSTR lpstrCustomFilter;
    DWORD nMaxCustFilter, nFilterIndex; LPWSTR lpstrFile; DWORD nMaxFile; LPWSTR lpstrFileTitle; DWORD nMaxFileTitle;
    LPCWSTR lpstrInitialDir, lpstrTitle; DWORD Flags; WORD nFileOffset, nFileExtension; LPCWSTR lpstrDefExt;
    LPARAM lCustData; void *lpfnHook; LPCWSTR lpTemplateName; void *pvReserved; DWORD dwReserved, FlagsEx;
} OFNW;

static void browse(HWND dlg)
{
    HMODULE m = LoadLibraryW(L"comdlg32.dll");
    BOOL (WINAPI *open)(OFNW *) = m ? (BOOL (WINAPI *)(OFNW *))GetProcAddress(m, "GetOpenFileNameW") : NULL;
    if (!open) { MessageBeep(MB_ICONEXCLAMATION); return; }
    WCHAR path[MAX_PATH];
    GetDlgItemTextW(dlg, ID_FILE, path, MAX_PATH);
    if (GetFileAttributesW(path) & FILE_ATTRIBUTE_DIRECTORY) path[0] = 0;     /* (a folder, or nothing there) */
    OFNW o;
    ZeroMemory(&o, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = dlg;
    o.lpstrFilter = L"All Files (*.*)\0*.*\0";
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.lpstrTitle = L"Browse";
    o.Flags = 0x00001000 | 0x00000800 | 0x00000004;    /* OFN_FILEMUSTEXIST, OFN_PATHMUSTEXIST, OFN_HIDEREADONLY */
    if (open(&o)) {
        SetDlgItemTextW(dlg, ID_FILE, path);
        SendDlgItemMessageW(dlg, ID_FILE, EM_SETSEL, 0, -1);
    }
}

/* OK: the choice into the caller's structure; FALSE if there is none yet */
static BOOL take(HWND dlg, DLG *d)
{
    IOW *io = d->io;
    DWORD keep = io->dwFlags & ~(IOF_SELECTCREATENEW | IOF_SELECTCREATEFROMFILE | IOF_CHECKLINK | IOF_CHECKDISPLAYASICON);
    if (IsDlgButtonChecked(dlg, ID_FROMFILE) == BST_CHECKED) {
        WCHAR path[MAX_PATH];
        GetDlgItemTextW(dlg, ID_FILE, path, MAX_PATH);
        DWORD a = GetFileAttributesW(path);
        if (!path[0] || a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY)) {
            SetDlgItemTextW(dlg, ID_RESULT, path[0] ? L"There is no file by that name. Check the name, or pick the file with Browse."
                                                    : L"Type the file's name, or pick it with Browse.");
            MessageBeep(MB_ICONEXCLAMATION);
            SetFocus(GetDlgItem(dlg, ID_FILE));
            return FALSE;
        }
        if ((UINT)lstrlenW(path) >= io->cchFile) {
            SetDlgItemTextW(dlg, ID_RESULT, L"The file's name is longer than the program can take.");
            MessageBeep(MB_ICONEXCLAMATION);
            return FALSE;
        }
        lstrcpyW(io->lpszFile, path);
        io->dwFlags = keep | IOF_SELECTCREATEFROMFILE | (IsDlgButtonChecked(dlg, ID_LINK) == BST_CHECKED ? IOF_CHECKLINK : 0);
        if (IsDlgButtonChecked(dlg, ID_ICON) == BST_CHECKED && IsWindowEnabled(GetDlgItem(dlg, ID_ICON))) {
            io->dwFlags |= IOF_CHECKDISPLAYASICON;
            io->hMetaPict = icon_of(NULL, path, NULL);
        }
    } else {
        HWND list = GetDlgItem(dlg, ID_LIST);
        LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (sel < 0) { describe(dlg, d); MessageBeep(MB_ICONEXCLAMATION); SetFocus(list); return FALSE; }
        LRESULT i = SendMessageW(list, LB_GETITEMDATA, sel, 0);
        if (i < 0 || i >= d->nclasses) return FALSE;
        io->clsid = d->classes[i];
        io->dwFlags = keep | IOF_SELECTCREATENEW;
        if (IsDlgButtonChecked(dlg, ID_ICON) == BST_CHECKED && IsWindowEnabled(GetDlgItem(dlg, ID_ICON))) {
            io->dwFlags |= IOF_CHECKDISPLAYASICON;
            io->hMetaPict = icon_of(&io->clsid, NULL, NULL);
        }
    }
    return TRUE;
}

static INT_PTR CALLBACK proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    DLG *d = (DLG *)GetWindowLongPtrW(dlg, DWLP_USER);
    if (msg == WM_INITDIALOG) {
        d = (DLG *)lp;
        SetWindowLongPtrW(dlg, DWLP_USER, (LONG_PTR)d);
        IOW *io = d->io;
        if (io->lpszCaption) SetWindowTextW(dlg, io->lpszCaption);
        HWND list = GetDlgItem(dlg, ID_LIST);
        list_classes(list, d);
        LRESULT pick = 0;
        for (LRESULT i = 0, n = SendMessageW(list, LB_GETCOUNT, 0, 0); i < n; i++) {
            LRESULT k = SendMessageW(list, LB_GETITEMDATA, i, 0);
            if (k >= 0 && k < d->nclasses && same_guid(&d->classes[k], &io->clsid)) { pick = i; break; }
        }
        SendMessageW(list, LB_SETCURSEL, pick, 0);
        SendDlgItemMessageW(dlg, ID_FILE, EM_LIMITTEXT, MAX_PATH - 1, 0);
        SetDlgItemTextW(dlg, ID_FILE, d->file);
        if (io->dwFlags & IOF_CHECKLINK) CheckDlgButton(dlg, ID_LINK, BST_CHECKED);
        if (io->dwFlags & IOF_DISABLELINK) EnableWindow(GetDlgItem(dlg, ID_LINK), FALSE);
        if (io->dwFlags & IOF_DISABLEDISPLAYASICON) EnableWindow(GetDlgItem(dlg, ID_ICON), FALSE);
        else if (io->dwFlags & IOF_CHECKDISPLAYASICON) CheckDlgButton(dlg, ID_ICON, BST_CHECKED);
        if (!(io->dwFlags & IOF_SHOWHELP)) show(dlg, ID_HELP, FALSE);
        mode(dlg, d, (io->dwFlags & IOF_SELECTCREATEFROMFILE) != 0);
        if (io->lpfnHook) io->lpfnHook(dlg, msg, wp, (LPARAM)d->orig);
        return TRUE;
    }
    if (d && d->io->lpfnHook && d->io->lpfnHook(dlg, msg, wp, lp)) return TRUE;
    if (msg != WM_COMMAND || !d) return FALSE;
    switch (LOWORD(wp)) {
    case ID_NEW: case ID_FROMFILE:
        if (HIWORD(wp) == BN_CLICKED) mode(dlg, d, LOWORD(wp) == ID_FROMFILE);
        return TRUE;
    case ID_LIST:
        if (HIWORD(wp) == LBN_SELCHANGE) describe(dlg, d);
        else if (HIWORD(wp) == LBN_DBLCLK && take(dlg, d)) EndDialog(dlg, IDOK);
        return TRUE;
    case ID_LINK:
        if (HIWORD(wp) == BN_CLICKED) describe(dlg, d);
        return TRUE;
    case ID_BROWSE:
        browse(dlg);
        return TRUE;
    case ID_HELP: {
        UINT help = RegisterWindowMessageW(L"OLEUI_MSG_HELP");
        if (d->io->hWndOwner) SendMessageW(d->io->hWndOwner, help, (WPARAM)dlg, 0);
        return TRUE;
    }
    case IDOK:
        if (take(dlg, d)) EndDialog(dlg, IDOK);
        return TRUE;
    case IDCANCEL:
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

static UINT insert_object(IOW *io, void *orig)
{
    DWORD buf[512];                 /* (the template: about 1 KB) */
    TB t = { (WORD *)buf };
    DLGTEMPLATE *dt = (DLGTEMPLATE *)t.p;
    dt->style = DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    dt->dwExtendedStyle = 0;
    dt->cdit = 14;
    dt->x = dt->y = 0; dt->cx = 294; dt->cy = 164;
    t.p = (WORD *)(dt + 1);
    t_word(&t, 0); t_word(&t, 0);                            /* no menu, the dialog class */
    t_str(&t, L"Insert Object");
    t_word(&t, 8); t_str(&t, L"MS Shell Dlg");
    t_item(&t, BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 7, 20, 68, 10, ID_NEW, 0x80, L"Create &New");
    t_item(&t, BS_AUTORADIOBUTTON, 7, 38, 68, 10, ID_FROMFILE, 0x80, L"Create from &File");
    t_item(&t, SS_LEFT, 82, 7, 140, 9, ID_LISTLABEL, 0x82, L"Object &Type:");
    t_item(&t, LBS_SORT | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER | WS_TABSTOP | WS_GROUP,
           82, 18, 146, 90, ID_LIST, 0x83, L"");
    t_item(&t, SS_LEFT, 82, 7, 140, 9, ID_FILELABEL, 0x82, L"Fil&e:");
    t_item(&t, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP | WS_GROUP, 82, 18, 146, 13, ID_FILE, 0x81, L"");
    t_item(&t, BS_PUSHBUTTON | WS_TABSTOP, 82, 36, 60, 14, ID_BROWSE, 0x80, L"&Browse...");
    t_item(&t, BS_AUTOCHECKBOX | WS_TABSTOP, 150, 38, 60, 10, ID_LINK, 0x80, L"&Link");
    t_item(&t, BS_DEFPUSHBUTTON | WS_TABSTOP | WS_GROUP, 236, 7, 50, 14, IDOK, 0x80, L"OK");
    t_item(&t, BS_PUSHBUTTON | WS_TABSTOP, 236, 25, 50, 14, IDCANCEL, 0x80, L"Cancel");
    t_item(&t, BS_PUSHBUTTON | WS_TABSTOP, 236, 43, 50, 14, ID_HELP, 0x80, L"&Help");
    t_item(&t, BS_AUTOCHECKBOX | WS_TABSTOP, 236, 96, 56, 18, ID_ICON, 0x80, L"&Display As Icon");
    t_item(&t, BS_GROUPBOX, 7, 114, 280, 42, 0xFFFF, 0x80, L"Result");
    t_item(&t, SS_LEFT, 14, 126, 266, 26, ID_RESULT, 0x82, L"");

    DLG d;
    ZeroMemory(&d, sizeof d);
    d.io = io;
    d.orig = orig;
    lstrcpynW(d.file, io->lpszFile, MAX_PATH);
    HMODULE self = GetModuleHandleW(L"oledlg.dll");
    INT_PTR r = DialogBoxIndirectParamW(self, (LPCDLGTEMPLATEW)buf, io->hWndOwner, proc, (LPARAM)&d);
    HeapFree(GetProcessHeap(), 0, d.classes);
    if (r != IDOK) return OLEUI_CANCEL_;
    /* (the object itself: made by the caller; NovaOS's OLE cannot make
     * one for it yet) */
    if (((io->dwFlags & IOF_SELECTCREATENEW) && (io->dwFlags & IOF_CREATENEWOBJECT)) ||
        ((io->dwFlags & IOF_SELECTCREATEFROMFILE) && (io->dwFlags & (IOF_CREATEFILEOBJECT | IOF_CREATELINKOBJECT)))) {
        io->sc = (LONG)0x80004001;                          /* E_NOTIMPL */
        return OLEUI_IOERR_SCODEHASERROR_;
    }
    io->sc = 0;
    return OLEUI_OK_;
}

static UINT check(DWORD cb, DWORD want, const void *file, UINT cch, UINT nexcl, const void *excl)
{
    if (cb != want) return OLEUI_ERR_CBSTRUCTINCORRECT_;
    if (!file) return OLEUI_IOERR_LPSZFILEINVALID_;
    if (cch == 0 || cch > MAX_PATH) return OLEUI_IOERR_CCHFILEINVALID_;
    if (nexcl && !excl) return OLEUI_IOERR_LPCLSIDEXCLUDEINVALID_;
    return 0;
}

OLEDLG UINT WINAPI OleUIInsertObjectW(IOW *io)
{
    if (!io) return OLEUI_ERR_STRUCTURENULL_;
    UINT e = check(io->cbStruct, sizeof *io, io->lpszFile, io->cchFile, io->cClsidExclude, io->lpClsidExclude);
    return e ? e : insert_object(io, io);
}

OLEDLG UINT WINAPI OleUIInsertObjectA(IOA *a)
{
    if (!a) return OLEUI_ERR_STRUCTURENULL_;
    UINT e = check(a->cbStruct, sizeof *a, a->lpszFile, a->cchFile, a->cClsidExclude, a->lpClsidExclude);
    if (e) return e;
    WCHAR caption[260], file[MAX_PATH];
    IOW w;
    CopyMemory(&w, a, sizeof w);                            /* (the same layout but for the strings) */
    w.cbStruct = sizeof w;
    w.lpszCaption = NULL;
    if (a->lpszCaption && MultiByteToWideChar(CP_ACP, 0, a->lpszCaption, -1, caption, 260)) w.lpszCaption = caption;
    w.lpszTemplate = NULL;
    file[0] = 0;
    if (!MultiByteToWideChar(CP_ACP, 0, a->lpszFile, -1, file, MAX_PATH)) file[0] = 0;
    file[MAX_PATH - 1] = 0;
    w.lpszFile = file;
    w.cchFile = a->cchFile;                                /* (characters, as near as can be told) */
    UINT r = insert_object(&w, a);
    if (r == OLEUI_OK_ || r == OLEUI_IOERR_SCODEHASERROR_) {
        if (w.dwFlags & IOF_SELECTCREATEFROMFILE) {
            char out[MAX_PATH * 2];
            int n = WideCharToMultiByte(CP_ACP, 0, file, -1, out, sizeof out, NULL, NULL);
            if (n <= 0 || (UINT)n > a->cchFile) return OLEUI_CANCEL_;   /* (no room in the caller's buffer) */
            CopyMemory(a->lpszFile, out, n);
        }
        a->clsid = w.clsid;
        a->dwFlags = w.dwFlags;
        a->sc = w.sc;
        a->hMetaPict = w.hMetaPict;
    }
    return r;
}

/* ---- Paste Special ----------------------------------------------------------- */

#define PSF_SHOWHELP              0x0001
#define PSF_SELECTPASTE           0x0002
#define PSF_SELECTPASTELINK       0x0004
#define PSF_CHECKDISPLAYASICON    0x0008
#define PSF_DISABLEDISPLAYASICON  0x0010
#define OLEUIPASTE_ENABLEICON     2048
#define OLEUIPASTE_PASTE          512
#define OLEUIPASTE_LINKANYTYPE    1024
#define OLEUIPASTE_LINKTYPES      0xFF
#define OLEUI_IOERR_ARRPASTEENTRIESINVALID_  (OLEUI_ERR_STANDARDMAX_ + 1)
#define OLEUI_IOERR_ARRLINKTYPESINVALID_     (OLEUI_ERR_STANDARDMAX_ + 2)
#define OLEUI_PSERR_GETCLIPBOARDFAILED_      (OLEUI_ERR_STANDARDMAX_ + 4)

/* OLEUIPASTEENTRYW/A and OLEUIPASTESPECIALW/A (oledlg.h) */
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
    SIZE sizel;                 /* (SIZEL) */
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
    SIZE sizel;                 /* (SIZEL) */
} PSA;

enum { PS_PASTE = 500, PS_LINK, PS_LIST = 504, PS_SOURCE = 506, PS_RESULT = 508, PS_ICON = 509, PS_ASLABEL = 511 };

typedef struct {
    PSW *ps;
    void *orig;
    WCHAR type[128];        /* the source's full user type name, for %s */
    WCHAR source[260];
    CLSID clsid;            /* the source's class (its Object Descriptor's), or zeros */
} PSDLG;

/* "%s" in an entry's text: the source's type name */
static void expand(WCHAR *out, int cch, const WCHAR *fmt, const WCHAR *type)
{
    int n = 0;
    BOOL done = FALSE;
    for (; fmt && *fmt && n < cch - 1; fmt++) {
        if (!done && fmt[0] == '%' && fmt[1] == 's') {
            for (const WCHAR *t = type; *t && n < cch - 1; t++) out[n++] = *t;
            fmt++;
            done = TRUE;
        } else out[n++] = *fmt;
    }
    out[n] = 0;
}

static BOOL offers(IDataObject *obj, const FORMATETC *f)
{
    FORMATETC q = *f;
    return obj->lpVtbl->QueryGetData(obj, &q) == S_OK;
}

static BOOL offers_cf(IDataObject *obj, UINT cf)
{
    FORMATETC f = { (CLIPFORMAT)cf, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL | TYMED_ISTREAM | TYMED_ISTORAGE };
    return offers(obj, &f);
}

/* the entry's place in the Paste Link list: a link type the source offers */
static BOOL linkable(PSW *ps, const PEW *e)
{
    for (int t = 0; t < ps->cLinkTypes && t < 8; t++)
        if (((e->dwFlags & OLEUIPASTE_LINKANYTYPE) || (e->dwFlags & (1u << t))) && offers_cf(ps->lpSrcDataObj, ps->arrLinkTypes[t]))
            return TRUE;
    return FALSE;
}

static BOOL pastable(const PEW *e) { return !(e->dwFlags & (OLEUIPASTE_LINKTYPES | OLEUIPASTE_LINKANYTYPE)) || (e->dwFlags & OLEUIPASTE_PASTE); }

/* the source's names: its Object Descriptor (OBJECTDESCRIPTOR: the full
 * user type name and where it was copied from, at offsets in the block) */
static void source_names(PSDLG *d)
{
    lstrcpyW(d->type, L"Object");
    lstrcpyW(d->source, L"Unknown");
    IDataObject *obj = d->ps->lpSrcDataObj;
    FORMATETC f = { (CLIPFORMAT)RegisterClipboardFormatW(L"Object Descriptor"), NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM m;
    ZeroMemory(&m, sizeof m);
    if (obj->lpVtbl->GetData(obj, &f, &m) || m.tymed != TYMED_HGLOBAL || !m.hGlobal) return;
    SIZE_T size = GlobalSize(m.hGlobal);
    const BYTE *p = GlobalLock(m.hGlobal);
    if (p && size >= 52) {
        CopyMemory(&d->clsid, p + 4, sizeof d->clsid);
        DWORD at[2] = { *(const DWORD *)(p + 44), *(const DWORD *)(p + 48) };    /* dwFullUserTypeName, dwSrcOfCopy */
        WCHAR *out[2] = { d->type, d->source };
        int cch[2] = { 128, 260 };
        for (int i = 0; i < 2; i++) {
            if (!at[i] || at[i] >= size) continue;
            const WCHAR *s = (const WCHAR *)(p + at[i]);
            int n = 0, max = (int)((size - at[i]) / sizeof(WCHAR));
            while (n < max && n < cch[i] - 1 && s[n]) { out[i][n] = s[n]; n++; }
            if (n) out[i][n] = 0;
        }
    }
    if (p) GlobalUnlock(m.hGlobal);
    if (m.pUnkForRelease) m.pUnkForRelease->lpVtbl->Release(m.pUnkForRelease);
    else GlobalFree(m.hGlobal);
}

static void ps_describe(HWND dlg, PSDLG *d)
{
    HWND list = GetDlgItem(dlg, PS_LIST);
    LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0);
    LRESULT i = sel >= 0 ? SendMessageW(list, LB_GETITEMDATA, sel, 0) : -1;
    WCHAR text[400];
    if (i < 0 || i >= d->ps->cPasteEntries) lstrcpyW(text, L"The clipboard holds nothing this program can paste.");
    else expand(text, 400, d->ps->arrPasteEntries[i].lpstrResultText, d->type);
    SetDlgItemTextW(dlg, PS_RESULT, text);
    EnableWindow(GetDlgItem(dlg, IDOK), i >= 0);
    BOOL icon = i >= 0 && i < d->ps->cPasteEntries && (d->ps->arrPasteEntries[i].dwFlags & OLEUIPASTE_ENABLEICON) &&
                !(d->ps->dwFlags & PSF_DISABLEDISPLAYASICON);
    EnableWindow(GetDlgItem(dlg, PS_ICON), icon);
    if (!icon) CheckDlgButton(dlg, PS_ICON, BST_UNCHECKED);
}

static void ps_fill(HWND dlg, PSDLG *d, BOOL link)
{
    CheckRadioButton(dlg, PS_PASTE, PS_LINK, link ? PS_LINK : PS_PASTE);
    HWND list = GetDlgItem(dlg, PS_LIST);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    WCHAR name[260];
    for (int i = 0; i < d->ps->cPasteEntries; i++) {
        PEW *e = &d->ps->arrPasteEntries[i];
        if (link ? !linkable(d->ps, e) : (!pastable(e) || !offers(d->ps->lpSrcDataObj, &e->fmtetc))) continue;
        expand(name, 260, e->lpstrFormatName, d->type);
        LRESULT at = SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)name);
        if (at >= 0) SendMessageW(list, LB_SETITEMDATA, at, i);
    }
    SendMessageW(list, LB_SETCURSEL, 0, 0);
    ps_describe(dlg, d);
}

static INT_PTR CALLBACK ps_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    PSDLG *d = (PSDLG *)GetWindowLongPtrW(dlg, DWLP_USER);
    if (msg == WM_INITDIALOG) {
        d = (PSDLG *)lp;
        SetWindowLongPtrW(dlg, DWLP_USER, (LONG_PTR)d);
        PSW *ps = d->ps;
        if (ps->lpszCaption) SetWindowTextW(dlg, ps->lpszCaption);
        source_names(d);
        WCHAR text[300];
        lstrcpyW(text, L"Source: ");
        lstrcpynW(text + 8, d->source, 260);
        SetDlgItemTextW(dlg, PS_SOURCE, text);
        BOOL any_link = FALSE;
        for (int i = 0; i < ps->cPasteEntries && !any_link; i++) any_link = linkable(ps, &ps->arrPasteEntries[i]);
        EnableWindow(GetDlgItem(dlg, PS_LINK), any_link);
        if (ps->dwFlags & PSF_CHECKDISPLAYASICON) CheckDlgButton(dlg, PS_ICON, BST_CHECKED);
        if (!(ps->dwFlags & PSF_SHOWHELP)) ShowWindow(GetDlgItem(dlg, ID_HELP), SW_HIDE);
        ps_fill(dlg, d, any_link && (ps->dwFlags & PSF_SELECTPASTELINK));
        if (ps->lpfnHook) ps->lpfnHook(dlg, msg, wp, (LPARAM)d->orig);
        return TRUE;
    }
    if (d && d->ps->lpfnHook && d->ps->lpfnHook(dlg, msg, wp, lp)) return TRUE;
    if (msg != WM_COMMAND || !d) return FALSE;
    switch (LOWORD(wp)) {
    case PS_PASTE: case PS_LINK:
        if (HIWORD(wp) == BN_CLICKED) ps_fill(dlg, d, LOWORD(wp) == PS_LINK);
        return TRUE;
    case PS_LIST:
        if (HIWORD(wp) == LBN_SELCHANGE) ps_describe(dlg, d);
        else if (HIWORD(wp) == LBN_DBLCLK) SendMessageW(dlg, WM_COMMAND, IDOK, 0);
        return TRUE;
    case ID_HELP:
        if (d->ps->hWndOwner) SendMessageW(d->ps->hWndOwner, RegisterWindowMessageW(L"OLEUI_MSG_HELP"), (WPARAM)dlg, 0);
        return TRUE;
    case IDOK: {
        HWND list = GetDlgItem(dlg, PS_LIST);
        LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0);
        LRESULT i = sel >= 0 ? SendMessageW(list, LB_GETITEMDATA, sel, 0) : -1;
        if (i < 0 || i >= d->ps->cPasteEntries) { MessageBeep(MB_ICONEXCLAMATION); return TRUE; }
        BOOL link = IsDlgButtonChecked(dlg, PS_LINK) == BST_CHECKED;
        d->ps->nSelectedIndex = (int)i;
        d->ps->fLink = link;
        d->ps->dwFlags = (d->ps->dwFlags & ~(PSF_SELECTPASTE | PSF_SELECTPASTELINK | PSF_CHECKDISPLAYASICON)) |
                         (link ? PSF_SELECTPASTELINK : PSF_SELECTPASTE);
        if (IsDlgButtonChecked(dlg, PS_ICON) == BST_CHECKED && IsWindowEnabled(GetDlgItem(dlg, PS_ICON))) {
            d->ps->dwFlags |= PSF_CHECKDISPLAYASICON;
            d->ps->hMetaPict = icon_of(&d->clsid, NULL, d->type);
        }
        EndDialog(dlg, IDOK);
        return TRUE;
    }
    case IDCANCEL:
        EndDialog(dlg, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

static UINT paste_special(PSW *ps, void *orig)
{
    BOOL ours = FALSE;
    if (!ps->lpSrcDataObj) {                                 /* the clipboard's */
        HMODULE ole = LoadLibraryW(L"ole32.dll");
        HRESULT (WINAPI *get)(IDataObject **) = ole ? (HRESULT (WINAPI *)(IDataObject **))GetProcAddress(ole, "OleGetClipboard") : NULL;
        if (!get || get(&ps->lpSrcDataObj) || !ps->lpSrcDataObj) { ps->lpSrcDataObj = NULL; return OLEUI_PSERR_GETCLIPBOARDFAILED_; }
        ours = TRUE;
    }
    DWORD buf[512];                 /* (the template: about 1 KB) */
    TB t = { (WORD *)buf };
    DLGTEMPLATE *dt = (DLGTEMPLATE *)t.p;
    dt->style = DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    dt->dwExtendedStyle = 0;
    dt->cdit = 11;
    dt->x = dt->y = 0; dt->cx = 294; dt->cy = 160;
    t.p = (WORD *)(dt + 1);
    t_word(&t, 0); t_word(&t, 0);
    t_str(&t, L"Paste Special");
    t_word(&t, 8); t_str(&t, L"MS Shell Dlg");
    t_item(&t, SS_LEFT | SS_NOPREFIX, 7, 7, 222, 9, PS_SOURCE, 0x82, L"Source:");
    t_item(&t, BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 7, 34, 60, 10, PS_PASTE, 0x80, L"&Paste");
    t_item(&t, BS_AUTORADIOBUTTON, 7, 52, 60, 10, PS_LINK, 0x80, L"Paste &Link");
    t_item(&t, SS_LEFT, 74, 20, 140, 9, PS_ASLABEL, 0x82, L"&As:");
    t_item(&t, LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER | WS_TABSTOP | WS_GROUP, 74, 31, 155, 70, PS_LIST, 0x83, L"");
    t_item(&t, BS_DEFPUSHBUTTON | WS_TABSTOP | WS_GROUP, 236, 7, 50, 14, IDOK, 0x80, L"OK");
    t_item(&t, BS_PUSHBUTTON | WS_TABSTOP, 236, 25, 50, 14, IDCANCEL, 0x80, L"Cancel");
    t_item(&t, BS_PUSHBUTTON | WS_TABSTOP, 236, 43, 50, 14, ID_HELP, 0x80, L"&Help");
    t_item(&t, BS_AUTOCHECKBOX | WS_TABSTOP, 236, 82, 56, 18, PS_ICON, 0x80, L"&Display As Icon");
    t_item(&t, BS_GROUPBOX, 7, 108, 280, 44, 0xFFFF, 0x80, L"Result");
    t_item(&t, SS_LEFT | SS_NOPREFIX, 14, 120, 266, 28, PS_RESULT, 0x82, L"");
    PSDLG d;
    ZeroMemory(&d, sizeof d);
    d.ps = ps;
    d.orig = orig;
    INT_PTR r = DialogBoxIndirectParamW(GetModuleHandleW(L"oledlg.dll"), (LPCDLGTEMPLATEW)buf, ps->hWndOwner, ps_proc, (LPARAM)&d);
    if (r != IDOK) {
        if (ours) { ps->lpSrcDataObj->lpVtbl->Release(ps->lpSrcDataObj); ps->lpSrcDataObj = NULL; }
        return OLEUI_CANCEL_;
    }
    return OLEUI_OK_;   /* (the clipboard's data object, if fetched here, is the caller's to release) */
}

static UINT ps_check(DWORD cb, DWORD want, const void *entries, int n, const UINT *links, int nlinks)
{
    if (cb != want) return OLEUI_ERR_CBSTRUCTINCORRECT_;
    if (!entries || n <= 0) return OLEUI_IOERR_ARRPASTEENTRIESINVALID_;
    if (nlinks < 0 || nlinks > 8 || (nlinks && !links)) return OLEUI_IOERR_ARRLINKTYPESINVALID_;
    return 0;
}

OLEDLG UINT WINAPI OleUIPasteSpecialW(PSW *ps)
{
    if (!ps) return OLEUI_ERR_STRUCTURENULL_;
    UINT e = ps_check(ps->cbStruct, sizeof *ps, ps->arrPasteEntries, ps->cPasteEntries, ps->arrLinkTypes, ps->cLinkTypes);
    return e ? e : paste_special(ps, ps);
}

static WCHAR *wide(const char *s)
{
    if (!s) return NULL;
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    WCHAR *w = n > 0 ? HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR)) : NULL;
    if (w) MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    return w;
}

OLEDLG UINT WINAPI OleUIPasteSpecialA(PSA *a)
{
    if (!a) return OLEUI_ERR_STRUCTURENULL_;
    UINT e = ps_check(a->cbStruct, sizeof *a, a->arrPasteEntries, a->cPasteEntries, a->arrLinkTypes, a->cLinkTypes);
    if (e) return e;
    PEW *entries = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, a->cPasteEntries * sizeof *entries);
    if (!entries) return OLEUI_CANCEL_;
    for (int i = 0; i < a->cPasteEntries; i++) {
        entries[i].fmtetc = a->arrPasteEntries[i].fmtetc;
        entries[i].lpstrFormatName = wide(a->arrPasteEntries[i].lpstrFormatName);
        entries[i].lpstrResultText = wide(a->arrPasteEntries[i].lpstrResultText);
        entries[i].dwFlags = a->arrPasteEntries[i].dwFlags;
    }
    PSW w;
    CopyMemory(&w, a, sizeof w);                            /* (the same layout but for the strings) */
    w.cbStruct = sizeof w;
    WCHAR *caption = wide(a->lpszCaption);
    w.lpszCaption = caption;
    w.lpszTemplate = NULL;
    w.arrPasteEntries = entries;
    UINT r = paste_special(&w, a);
    a->lpSrcDataObj = w.lpSrcDataObj;
    if (r == OLEUI_OK_) {
        a->nSelectedIndex = w.nSelectedIndex;
        a->fLink = w.fLink;
        a->dwFlags = w.dwFlags;
        a->hMetaPict = w.hMetaPict;
    }
    for (int i = 0; i < a->cPasteEntries; i++) {
        HeapFree(GetProcessHeap(), 0, (void *)entries[i].lpstrFormatName);
        HeapFree(GetProcessHeap(), 0, (void *)entries[i].lpstrResultText);
    }
    HeapFree(GetProcessHeap(), 0, entries);
    HeapFree(GetProcessHeap(), 0, caption);
    return r;
}

#define CANCELLED(name) \
    OLEDLG UINT WINAPI name##W(void *dlg) { (void)dlg; return OLEUI_CANCEL_; } \
    OLEDLG UINT WINAPI name##A(void *dlg) { (void)dlg; return OLEUI_CANCEL_; }
CANCELLED(OleUIEditLinks)
CANCELLED(OleUIChangeIcon)
CANCELLED(OleUIConvert)
CANCELLED(OleUIBusy)
CANCELLED(OleUIObjectProperties)
CANCELLED(OleUIChangeSource)

/* No "Add verbs to this menu": FALSE, the menu is left as it was */
OLEDLG BOOL WINAPI OleUIAddVerbMenuW(void *obj, LPCWSTR short_type, HMENU menu, UINT pos, UINT first,
                                     UINT last, BOOL convert, UINT id_convert, HMENU *popup)
{
    (void)obj; (void)short_type; (void)menu; (void)pos; (void)first; (void)last; (void)convert; (void)id_convert;
    if (popup) *popup = NULL;
    return FALSE;
}
