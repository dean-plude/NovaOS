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
 * first, with the caller's structure in WM_INITDIALOG.  Not done yet: a
 * custom template (lpszTemplate, hResource; the built-in dialog is
 * shown), Display As Icon and Change Icon (shown disabled), and creating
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
 * The other dialogs (Paste Special, Change Icon, Edit Links, Convert,
 * Busy, Object Properties, Change Source) still answer as if the user
 * pressed Cancel, which every caller handles.
 */
#include <windows.h>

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
    } else {
        HWND list = GetDlgItem(dlg, ID_LIST);
        LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (sel < 0) { describe(dlg, d); MessageBeep(MB_ICONEXCLAMATION); SetFocus(list); return FALSE; }
        LRESULT i = SendMessageW(list, LB_GETITEMDATA, sel, 0);
        if (i < 0 || i >= d->nclasses) return FALSE;
        io->clsid = d->classes[i];
        io->dwFlags = keep | IOF_SELECTCREATENEW;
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
        EnableWindow(GetDlgItem(dlg, ID_ICON), FALSE);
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
    DWORD buf[1024];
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
    }
    return r;
}

#define CANCELLED(name) \
    OLEDLG UINT WINAPI name##W(void *dlg) { (void)dlg; return OLEUI_CANCEL_; } \
    OLEDLG UINT WINAPI name##A(void *dlg) { (void)dlg; return OLEUI_CANCEL_; }
CANCELLED(OleUIPasteSpecial)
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
