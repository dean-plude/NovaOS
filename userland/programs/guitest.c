/* guitest.exe — a Win32 GUI with the standard pieces: a menu bar and
 * accelerators, child controls, a dialog from a resource template (combo
 * boxes, radio buttons, check boxes, a list box), message boxes */
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <string.h>
#include "guitest.h"

static HINSTANCE g_inst;
static HWND g_log, g_edit;
static int g_auto, g_pass, g_fail, g_applied, g_menuloops;     /* "guitest auto": drives itself and checks */
static char g_ok_name[260];
static int g_ok_fmt = -1, g_ok_enc = -1;
#define CHECK(what, cond) do { if (cond) g_pass++; else { g_fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)
static INT_PTR CALLBACK page_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

static void logf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    printf("[guitest] %s\n", buf);
    fflush(stdout);
    if (g_log) {
        WCHAR w[256];
        MultiByteToWideChar(CP_UTF8, 0, buf, -1, w, 256);
        int i = (int)SendMessageW(g_log, LB_ADDSTRING, 0, (LPARAM)w);
        SendMessageW(g_log, LB_SETCURSEL, (WPARAM)i, 0);
    }
}

static INT_PTR CALLBACK options_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG: {
        SetDlgItemTextW(h, IDC_NAME, L"C:\\Documents\\archive.7z");
        static const WCHAR *fmts[] = { L"7z", L"zip", L"tar", L"wim" };
        for (int i = 0; i < 4; i++) SendDlgItemMessageW(h, IDC_FORMAT, CB_ADDSTRING, 0, (LPARAM)fmts[i]);
        SendDlgItemMessageW(h, IDC_FORMAT, CB_SETCURSEL, 0, 0);
        static const WCHAR *lv[] = { L"Store", L"Fastest", L"Fast", L"Normal", L"Maximum", L"Ultra" };
        for (int i = 0; i < 6; i++) SendDlgItemMessageW(h, IDC_LEVEL, CB_ADDSTRING, 0, (LPARAM)lv[i]);
        SendDlgItemMessageW(h, IDC_LEVEL, CB_SETCURSEL, 3, 0);
        CheckRadioButton(h, IDC_MODE1, IDC_MODE3, IDC_MODE1);
        for (int i = 0; i < 12; i++) {
            WCHAR s[64];
            wsprintfW(s, L"file%02d.txt\t%d KB", i + 1, (i + 3) * 17);
            SendDlgItemMessageW(h, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)s);
        }
        logf("options: WM_INITDIALOG");
        if (g_auto) {                                /* pick zip, tick Encrypt, press OK */
            SendDlgItemMessageW(h, IDC_FORMAT, CB_SETCURSEL, 1, 0);
            CheckDlgButton(h, IDC_ENCRYPT, BST_CHECKED);
            PostMessageW(h, WM_COMMAND, IDOK, 0);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: {
            WCHAR name[260];
            GetDlgItemTextW(h, IDC_NAME, name, 260);
            int fmt = (int)SendDlgItemMessageW(h, IDC_FORMAT, CB_GETCURSEL, 0, 0);
            int enc = IsDlgButtonChecked(h, IDC_ENCRYPT);
            char a[260];
            WideCharToMultiByte(CP_UTF8, 0, name, -1, a, 260, NULL, NULL);
            logf("options: OK name=%s format=%d encrypt=%d", a, fmt, enc);
            strcpy(g_ok_name, a);
            g_ok_fmt = fmt;
            g_ok_enc = enc;
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDCANCEL: logf("options: Cancel"); EndDialog(h, IDCANCEL); return TRUE;
        case IDC_FORMAT:
            if (HIWORD(wp) == CBN_SELCHANGE) logf("options: format -> %d", (int)SendDlgItemMessageW(h, IDC_FORMAT, CB_GETCURSEL, 0, 0));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static LRESULT CALLBACK main_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HWND b = CreateWindowExW(0, L"Button", L"&Options...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 10, 10, 100, 26, h, (HMENU)IDC_BTN, g_inst, NULL);
        g_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"Edit", L"Type here", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 120, 11, 250, 24, h, (HMENU)IDC_EDIT, g_inst, NULL);
        g_log = CreateWindowExW(WS_EX_CLIENTEDGE, L"ListBox", NULL, WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT | LBS_NOTIFY, 10, 46, 360, 200, h, (HMENU)IDC_LOG, g_inst, NULL);
        SendMessageW(b, WM_SETFONT, (WPARAM)f, 0);
        SendMessageW(g_edit, WM_SETFONT, (WPARAM)f, 0);
        SendMessageW(g_log, WM_SETFONT, (WPARAM)f, 0);
        logf("main: WM_CREATE");
        return 0;
    }
    case WM_SIZE: {
        int w = LOWORD(lp), hh = HIWORD(lp);
        if (g_log) MoveWindow(g_log, 10, 46, w - 20, hh - 56, TRUE);
        if (g_edit) MoveWindow(g_edit, 120, 11, w - 130, 24, TRUE);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_PROPS: {
            PROPSHEETPAGEW pg[2];
            memset(pg, 0, sizeof(pg));
            for (int i = 0; i < 2; i++) { pg[i].dwSize = sizeof(pg[i]); pg[i].hInstance = g_inst; pg[i].pszTemplate = MAKEINTRESOURCEW(i ? IDD_PAGE2 : IDD_PAGE1); pg[i].pfnDlgProc = page_proc; }
            PROPSHEETHEADERW ph;
            memset(&ph, 0, sizeof(ph));
            ph.dwSize = sizeof(ph);
            ph.dwFlags = PSH_PROPSHEETPAGE | PSH_PROPTITLE;
            ph.hwndParent = h;
            ph.hInstance = g_inst;
            ph.pszCaption = L"Guitest";
            ph.nPages = 2;
            ph.ppsp = pg;
            INT_PTR r = PropertySheetW(&ph);
            logf("main: property sheet returned %d", (int)r);
            return 0;
        }
        case IDC_BTN: case IDC_OPTIONS: {
            INT_PTR r = DialogBoxParamW(g_inst, MAKEINTRESOURCEW(IDD_OPTIONS), h, options_proc, 0);
            logf("main: dialog returned %d", (int)r);
            return 0;
        }
        case IDC_MSGBOX: {
            int r = MessageBoxW(h, L"Do you want to save the changes to the archive before closing?", L"Guitest", MB_YESNOCANCEL | MB_ICONQUESTION);
            logf("main: MessageBox returned %d", r);
            return 0;
        }
        case IDC_ABOUT: MessageBoxW(h, L"A test of NovaOS's user32: menus, dialogs and controls.", L"About Guitest", MB_OK | MB_ICONINFORMATION); return 0;
        case IDC_TOOLBAR: {
            HMENU m = GetMenu(h);
            UINT st = GetMenuState(m, IDC_TOOLBAR, MF_BYCOMMAND);
            CheckMenuItem(m, IDC_TOOLBAR, (st & MF_CHECKED) ? MF_UNCHECKED : MF_CHECKED);
            logf("main: toolbar %s", (st & MF_CHECKED) ? "off" : "on");
            return 0;
        }
        case IDC_SORTNAME: case IDC_SORTSIZE:
            CheckMenuRadioItem(GetMenu(h), IDC_SORTNAME, IDC_SORTSIZE, LOWORD(wp), MF_BYCOMMAND);
            logf("main: sort by %s", LOWORD(wp) == IDC_SORTNAME ? "name" : "size");
            return 0;
        case IDC_EXIT: DestroyWindow(h); return 0;
        case IDC_EDIT:
            if (HIWORD(wp) == EN_CHANGE) { char a[128]; GetWindowTextA(g_edit, a, 128); logf("edit: %s", a); }
            return 0;
        }
        break;
    case WM_TIMER: {                                 /* auto: answer the message box */
        HWND mb = FindWindowW(L"#32770", L"Guitest");
        if (mb) { KillTimer(h, 1); PostMessageW(mb, WM_COMMAND, IDNO, 0); }
        return 0;
    }
    case WM_ENTERMENULOOP:                           /* auto: counted, and left again */
        g_menuloops++;
        if (g_auto) { PostMessageW(h, WM_KEYDOWN, VK_ESCAPE, 1); PostMessageW(h, WM_KEYDOWN, VK_ESCAPE, 1); }
        return 0;
    case WM_CLOSE: logf("main: WM_CLOSE"); DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* the property sheet's pages: a form and a tree of folders */
static INT_PTR CALLBACK page_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG: {
        HWND tv = GetDlgItem(h, IDC_TREE);
        if (tv) {
            static const WCHAR *const roots[] = { L"Documents", L"Downloads", L"Pictures" };
            static const WCHAR *const subs[] = { L"Reports", L"Letters", L"Archive" };
            for (int i = 0; i < 3; i++) {
                TVINSERTSTRUCTW ins;
                memset(&ins, 0, sizeof(ins));
                ins.hParent = TVI_ROOT; ins.hInsertAfter = TVI_LAST;
                ins.item.mask = TVIF_TEXT | TVIF_PARAM; ins.item.pszText = (LPWSTR)roots[i]; ins.item.lParam = i;
                HTREEITEM r = TreeView_InsertItem(tv, &ins);
                for (int k = 0; k < 3; k++) {
                    ins.hParent = r;
                    ins.item.pszText = (LPWSTR)subs[k]; ins.item.lParam = 10 * (i + 1) + k;
                    HTREEITEM c = TreeView_InsertItem(tv, &ins);
                    if (k == 0) { ins.hParent = c; ins.item.pszText = L"2026"; TreeView_InsertItem(tv, &ins); }
                }
                if (i == 0) TreeView_Expand(tv, r, TVE_EXPAND);
            }
        } else SetDlgItemTextW(h, IDC_PAGETEXT, L"initial text");
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wp) == EN_CHANGE || HIWORD(wp) == BN_CLICKED) { PropSheet_Changed(GetParent(h), h); logf("page: control %d changed", LOWORD(wp)); }
        return 0;
    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)lp;
        if (nm->code == PSN_APPLY) { g_applied++; logf("page %s: PSN_APPLY", GetDlgItem(h, IDC_TREE) ? "folders" : "general"); SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR); return TRUE; }
        if (nm->code == PSN_SETACTIVE) {
            logf("page %s: PSN_SETACTIVE", GetDlgItem(h, IDC_TREE) ? "folders" : "general");
            if (g_auto) PostMessageW(GetParent(h), PSM_PRESSBUTTON, PSBTN_OK, 0);
            return TRUE;
        }
        if (nm->code == TVN_SELCHANGEDW) {
            NMTREEVIEWW *tv = (NMTREEVIEWW *)lp;
            WCHAR t[64] = { 0 };
            TVITEMW it = { TVIF_TEXT, tv->itemNew.hItem, 0, 0, t, 64, 0, 0, 0, 0 };
            TreeView_GetItem(nm->hwndFrom, &it);
            logf("tree: selected %ls (%d)", t, (int)tv->itemNew.lParam);
        }
        if (nm->code == TVN_ITEMEXPANDEDW) logf("tree: %s", ((NMTREEVIEWW *)lp)->action == TVE_EXPAND ? "expanded" : "collapsed");
        return 0;
    }
    }
    return FALSE;
}

/* Alt down, @vk's release (0: none), Alt up, as the desktop delivers
 * them: how often the menu bar's loop was entered */
static int alt_keys(HWND h, UINT vk)
{
    g_menuloops = 0;
    PostMessageW(h, WM_SYSKEYDOWN, VK_MENU, 0x20380001);
    if (vk) PostMessageW(h, WM_SYSKEYUP, vk, 0xE03E0001);
    PostMessageW(h, WM_SYSKEYUP, VK_MENU, 0xC0380001);
    MSG m;
    while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return g_menuloops;
}

/* An owner-drawn menu bar item is as wide as its owner measures it, and
 * its owner draws it (Lazarus's LCL draws its bar items itself; at a fixed
 * width their names ran into each other) */
static int g_bar_draws;
static LRESULT CALLBACK odbar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MEASUREITEM && ((MEASUREITEMSTRUCT *)lp)->CtlType == ODT_MENU) {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
        mi->itemWidth = mi->itemData == 7 ? 123 : 10;
        return TRUE;
    }
    if (msg == WM_DRAWITEM && ((DRAWITEMSTRUCT *)lp)->CtlType == ODT_MENU) {
        DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT *)lp;
        if (di->itemData == 7 && di->rcItem.right - di->rcItem.left >= 123) g_bar_draws++;
        return TRUE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void odbar_checks(void)
{
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = odbar_proc; wc.hInstance = g_inst; wc.lpszClassName = L"GuitestODBar";
    RegisterClassW(&wc);
    HMENU bar = CreateMenu();
    AppendMenuW(bar, MF_STRING, 501, L"&File");
    AppendMenuW(bar, MF_OWNERDRAW, 502, (LPCWSTR)(ULONG_PTR)7);
    HWND w = CreateWindowExW(0, L"GuitestODBar", L"Guitest bar", WS_OVERLAPPEDWINDOW, 120, 120, 400, 200, NULL, bar, g_inst, NULL);
    if (w) { ShowWindow(w, SW_SHOWNOACTIVATE); DrawMenuBar(w); UpdateWindow(w); }
    RECT r = { 0 };
    /* (its measured width and, as on Windows, two average characters of the menu font) */
    CHECK("an owner-drawn bar item's width", w && GetMenuItemRect(w, bar, 1, &r) && r.right - r.left >= 123 + 6 &&
                                             r.right - r.left <= 123 + 40);
    printf("guitest: the owner-drawn bar item is %ld wide\n", r.right - r.left);
    for (int i = 0; i < 50 && !g_bar_draws; i++) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(10);
    }
    CHECK("its owner draws an owner-drawn bar item", g_bar_draws > 0);
    if (w) DestroyWindow(w);
}

/* When the active window closes, the window that was active before it
 * gets the focus back, even with another window above that one: a
 * program run from the Terminal gives the Terminal back its keys */
static int wait_foreground(HWND want)
{
    for (int i = 0; i < 100; i++) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        if (GetForegroundWindow() == want) return 1;
        Sleep(10);
    }
    return 0;
}

static void focus_back_checks(HWND h)
{
    SetForegroundWindow(h);
    CHECK("foreground", wait_foreground(h));
    HWND other = CreateWindowExW(0, L"Static", L"Guitest other", WS_OVERLAPPEDWINDOW, 60, 60, 240, 120, NULL, NULL, g_inst, NULL);
    if (other) ShowWindow(other, SW_SHOWNOACTIVATE);              /* above @h, not active */
    HWND top = CreateWindowExW(0, L"Static", L"Guitest top", WS_OVERLAPPEDWINDOW, 90, 90, 240, 120, NULL, NULL, g_inst, NULL);
    if (top) ShowWindow(top, SW_SHOW);
    CHECK("a shown window is active", top && wait_foreground(top));
    if (top) DestroyWindow(top);
    int back = wait_foreground(h);
    CHECK("the focus goes back to the window active before", back);
    if (!back) printf("guitest: the foreground is %p, not %p (the other window is %p)\n", (void *)GetForegroundWindow(), (void *)h, (void *)other);
    if (other) DestroyWindow(other);
    SetForegroundWindow(h);
    wait_foreground(h);
}

/* "guitest auto": the menu, edit, list box, dialog, message box and
 * property sheet driven by the program itself; exits with the failure count */
/* window properties: EnumPropsA (Lazarus programs, PeaZip, list them),
 * EnumPropsExW, and a callback that removes the one it was given */
static int g_props_seen, g_props_named;
static BOOL CALLBACK prop_a(HWND h, LPCSTR name, HANDLE d)
{
    (void)h;
    g_props_seen++;
    if ((ULONG_PTR)name >= 0x10000 && !strcmp(name, "GuitestProp") && d == (HANDLE)42) g_props_named++;
    return TRUE;
}
static BOOL CALLBACK prop_ex_remove(HWND h, LPWSTR name, HANDLE d, ULONG_PTR lp)
{
    (void)d; (void)lp;
    RemovePropW(h, name);
    return TRUE;
}
static void props_checks(HWND h)
{
    CHECK("SetPropA", SetPropA(h, "GuitestProp", (HANDLE)42) && SetPropW(h, L"GuitestOther", (HANDLE)7));
    g_props_seen = g_props_named = 0;
    CHECK("EnumPropsA", EnumPropsA(h, prop_a) && g_props_seen >= 2 && g_props_named == 1);
    CHECK("EnumPropsExW, removing each", EnumPropsExW(h, prop_ex_remove, 0) &&
                                         !GetPropA(h, "GuitestProp") && !GetPropW(h, L"GuitestOther"));
}

/* two modules' classes of one name: each module's windows get its own
 * class (PeaZip and its drag-and-drop DLL each carry Lazarus's LCL, and
 * each registers "Window") */
static LRESULT CALLBACK dup_proc_a(HWND h, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcW(h, m, wp, lp); }
static LRESULT CALLBACK dup_proc_b(HWND h, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcW(h, m, wp, lp); }
static void class_checks(void)
{
    HINSTANCE a = GetModuleHandleW(NULL), b = GetModuleHandleW(L"kernel32.dll");
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpszClassName = L"GuitestDup";
    wc.lpfnWndProc = dup_proc_a;
    wc.hInstance = a;
    CHECK("RegisterClass for one module", RegisterClassW(&wc) != 0);
    wc.lpfnWndProc = dup_proc_b;
    wc.hInstance = b;
    CHECK("the same name for another module", RegisterClassW(&wc) != 0);
    CHECK("but not twice for one module", !RegisterClassW(&wc) && GetLastError() == 1410);
    HWND ha = CreateWindowExW(0, L"GuitestDup", L"", WS_POPUP, 0, 0, 10, 10, 0, 0, a, 0);
    HWND hb = CreateWindowExW(0, L"GuitestDup", L"", WS_POPUP, 0, 0, 10, 10, 0, 0, b, 0);
    CHECK("each module's window gets its own class",
          ha && hb && (WNDPROC)GetWindowLongPtrW(ha, GWLP_WNDPROC) == dup_proc_a &&
          (WNDPROC)GetWindowLongPtrW(hb, GWLP_WNDPROC) == dup_proc_b);
    DestroyWindow(ha);
    DestroyWindow(hb);
    CHECK("UnregisterClass takes the module's own", UnregisterClassW(L"GuitestDup", b) && UnregisterClassW(L"GuitestDup", a));
}

static int run_auto(HWND h, HACCEL acc)
{
    HMENU m = GetMenu(h);
    CHECK("menu bar", m && GetMenuItemCount(m) >= 2);
    CHECK("accelerators", acc && CopyAcceleratorTableW(acc, NULL, 0) == 2);
    UINT on = GetMenuState(m, IDC_TOOLBAR, MF_BYCOMMAND) & MF_CHECKED;   /* (checked in guitest.rc) */
    SendMessageW(h, WM_COMMAND, IDC_TOOLBAR, 0);
    CHECK("CheckMenuItem", (GetMenuState(m, IDC_TOOLBAR, MF_BYCOMMAND) & MF_CHECKED) != on);
    SendMessageW(h, WM_COMMAND, IDC_TOOLBAR, 0);
    CHECK("CheckMenuItem back", (GetMenuState(m, IDC_TOOLBAR, MF_BYCOMMAND) & MF_CHECKED) == on);
    SendMessageW(h, WM_COMMAND, IDC_SORTSIZE, 0);
    CHECK("CheckMenuRadioItem", (GetMenuState(m, IDC_SORTSIZE, MF_BYCOMMAND) & MF_CHECKED) &&
                                !(GetMenuState(m, IDC_SORTNAME, MF_BYCOMMAND) & MF_CHECKED));

    char a[128] = "";
    SetWindowTextW(g_edit, L"auto text");
    GetWindowTextA(g_edit, a, sizeof(a));
    CHECK("edit text", !strcmp(a, "auto text"));
    int before = (int)SendMessageW(g_log, LB_GETCOUNT, 0, 0);
    logf("auto: list box");
    CHECK("list box", before > 0 && SendMessageW(g_log, LB_GETCOUNT, 0, 0) == before + 1);
    props_checks(h);
    class_checks();

    INT_PTR r = DialogBoxParamW(g_inst, MAKEINTRESOURCEW(IDD_OPTIONS), h, options_proc, 0);
    CHECK("DialogBoxParam", r == IDOK);
    CHECK("dialog values", !strcmp(g_ok_name, "C:\\Documents\\archive.7z") && g_ok_fmt == 1 && g_ok_enc == 1);

    SetTimer(h, 1, 100, NULL);
    int mr = MessageBoxW(h, L"Do you want to save the changes to the archive before closing?", L"Guitest", MB_YESNOCANCEL | MB_ICONQUESTION);
    CHECK("MessageBox", mr == IDNO);

    SendMessageW(h, WM_COMMAND, IDC_PROPS, 0);
    CHECK("PropertySheet PSN_APPLY", g_applied >= 1);

    /* CW_USEDEFAULT is for overlapped windows: a popup's position and size
     * are 0 (WiX Burn's visible 0 x 0 engine window, which must not cover
     * the installer's own window) */
    HWND pop = CreateWindowExW(WS_EX_NOACTIVATE, L"Static", NULL, WS_POPUP | WS_VISIBLE, CW_USEDEFAULT, SW_SHOWNA, 0, 0, NULL, NULL, g_inst, NULL);
    RECT pr = { 1, 1, 1, 1 };
    CHECK("popup CW_USEDEFAULT", pop && GetWindowRect(pop, &pr) && pr.left == 0 && pr.top == 0 && pr.right == 0 && pr.bottom == 0);
    if (pr.right || pr.bottom) printf("guitest: the popup is at %ld,%ld-%ld,%ld\n", pr.left, pr.top, pr.right, pr.bottom);
    if (pop) DestroyWindow(pop);
    pop = CreateWindowExW(0, L"Static", NULL, WS_POPUP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, NULL, NULL, g_inst, NULL);
    SetRect(&pr, 1, 1, 1, 1);
    CHECK("popup CW_USEDEFAULT size", pop && GetWindowRect(pop, &pr) && pr.right - pr.left == 0 && pr.bottom - pr.top == 0);
    if (pop) DestroyWindow(pop);

    focus_back_checks(h);
    odbar_checks();

    /* Alt tapped alone opens the menu bar; Alt+F4 does not, although the
     * desktop takes F4's press (it closes the window) and passes on only
     * its release: a slow closing program was left in the menu bar */
    CHECK("Alt opens the menu bar", alt_keys(h, 0) == 1);
    CHECK("Alt+F4's F4 release leaves it", alt_keys(h, VK_F4) == 0);

    DestroyWindow(h);
    CHECK("DestroyWindow", !IsWindow(h));
    printf("guitest: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}

int main(int argc, char **argv)
{
    g_inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = main_proc;
    wc.hInstance = g_inst;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    wc.lpszClassName = L"GuiTest";
    wc.lpszMenuName = MAKEINTRESOURCEW(IDM_MAIN);
    if (!RegisterClassExW(&wc)) { printf("RegisterClassEx failed\n"); return 1; }
    HWND h = CreateWindowExW(0, L"GuiTest", L"User32 Test", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 520, 380, NULL, NULL, g_inst, NULL);
    if (!h) { printf("CreateWindowEx failed: %lu\n", GetLastError()); return 1; }
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    HACCEL acc = LoadAcceleratorsW(g_inst, MAKEINTRESOURCEW(IDA_MAIN));
    if (argc > 1 && !strcmp(argv[1], "auto")) { g_auto = 1; return run_auto(h, acc); }
    if (argc > 1 && !strcmp(argv[1], "dialog")) PostMessageW(h, WM_COMMAND, IDC_OPTIONS, 0);
    if (argc > 1 && !strcmp(argv[1], "msgbox")) PostMessageW(h, WM_COMMAND, IDC_MSGBOX, 0);
    if (argc > 1 && !strcmp(argv[1], "props")) PostMessageW(h, WM_COMMAND, IDC_PROPS, 0);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (TranslateAcceleratorW(h, acc, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    logf("main: exit");
    return 0;
}
