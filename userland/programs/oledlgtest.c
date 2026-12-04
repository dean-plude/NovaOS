/*
 * oledlgtest — oledlg's Insert Object dialog (OleUIInsertObjectW/A).
 *
 * Registers three test classes (insertable, insertable but excluded by
 * the caller, not insertable) and a ProgID that marks a fourth class
 * insertable, then drives the dialog through its hook: the hook sees
 * WM_INITDIALOG with the caller's structure, posts itself WM_APP, and
 * there checks the dialog and presses its buttons.  Checks the object
 * type list, Create New, Create from File (typed name, missing file, the
 * Link check box), switching between the two, the caption, the ANSI
 * version, IOF_CREATENEWOBJECT's E_NOTIMPL and the argument checks.
 */
#include <windows.h>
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

enum { S_NEW, S_FILE, S_MISSING, S_SWITCH, S_ANSI, S_CREATE, S_HELP };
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
        CHECK("Display As Icon disabled", !IsWindowEnabled(GetDlgItem(dlg, ID_ICON)));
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

    unregister();
    printf("oledlgtest: %d passed, %d failed (%d-bit)\n", pass, fail, (int)sizeof(void *) * 8);
    return fail ? 1 : 0;
}
