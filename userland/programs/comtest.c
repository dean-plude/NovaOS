/* comtest.exe — COM and OLE Automation: activation through the registry, IDispatch, BSTR, VARIANT, SAFEARRAY */
#include <windows.h>
#include <oleauto.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "../testdll/novacalc.h"

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

/* a class registered at run time with CoRegisterClassObject */
DEFINE_GUID(CLSID_Local, 0x11111111, 0x2222, 0x3333, 0x44, 0x44, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55);
static HRESULT STDMETHODCALLTYPE lf_qi(IClassFactory *This, REFIID riid, void **ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory)) { *ppv = This; return S_OK; }
    *ppv = 0;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE lf_addref(IClassFactory *This) { (void)This; return 2; }
static ULONG STDMETHODCALLTYPE lf_release(IClassFactory *This) { (void)This; return 1; }
static HRESULT STDMETHODCALLTYPE lf_create(IClassFactory *This, IUnknown *outer, REFIID riid, void **ppv)
{
    (void)outer;
    return lf_qi(This, riid, ppv);          /* the factory stands in for the object */
}
static HRESULT STDMETHODCALLTYPE lf_lock(IClassFactory *This, BOOL l) { (void)This; (void)l; return S_OK; }
static const IClassFactoryVtbl lf_vtbl = { lf_qi, lf_addref, lf_release, lf_create, lf_lock };
static IClassFactory g_local = { &lf_vtbl };

/* ---- shortcuts: shell32's ShellLink (IShellLinkW + IPersistFile), by hand-made vtables ---- */
DEFINE_GUID(CLSID_ShellLink_T, 0x00021401, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IShellLinkW_T, 0x000214F9, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IShellLinkA_T, 0x000214EE, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
DEFINE_GUID(IID_IPersistFile_T, 0x0000010B, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
typedef HRESULT (STDMETHODCALLTYPE *QiFn)(void *, REFIID, void **);
typedef ULONG (STDMETHODCALLTYPE *RelFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *GetStrFn)(void *, LPWSTR, int);
typedef HRESULT (STDMETHODCALLTYPE *SetStrFn)(void *, LPCWSTR);
typedef HRESULT (STDMETHODCALLTYPE *GetPathFn)(void *, LPWSTR, int, void *, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *GetIconFn)(void *, LPWSTR, int, int *);
typedef HRESULT (STDMETHODCALLTYPE *SetIconFn)(void *, LPCWSTR, int);
typedef HRESULT (STDMETHODCALLTYPE *GetPathAFn)(void *, LPSTR, int, void *, DWORD);
typedef HRESULT (STDMETHODCALLTYPE *PfFileFn)(void *, LPCWSTR, DWORD);
#define VT(obj) (*(void ***)(obj))
enum { SL_GETPATH = 3, SL_GETDESC = 6, SL_SETDESC, SL_GETDIR, SL_SETDIR, SL_GETARGS, SL_SETARGS,
       SL_GETICON = 16, SL_SETICON, SL_SETPATH = 20, PF_LOAD = 5, PF_SAVE = 6 };

/* ---- shell32's TaskbarList: every ITaskbarList4 method answers S_OK, and
 * on x86 each pops its own arguments (stdcall), leaving the stack as it was ---- */
DEFINE_GUID(CLSID_TaskbarList_T, 0x56FDF344, 0xFD6D, 0x11D0, 0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90);
DEFINE_GUID(IID_ITaskbarList4_T, 0xC43DC798, 0x95D1, 0x4BEA, 0x90, 0x30, 0xBB, 0x99, 0xE2, 0x98, 0x3A, 0x1A);
typedef HRESULT (STDMETHODCALLTYPE *Tb0)(void *);
typedef HRESULT (STDMETHODCALLTYPE *Tb1)(void *, ULONG_PTR);
typedef HRESULT (STDMETHODCALLTYPE *Tb2)(void *, ULONG_PTR, ULONG_PTR);
typedef HRESULT (STDMETHODCALLTYPE *Tb3)(void *, ULONG_PTR, ULONG_PTR, ULONG_PTR);
typedef HRESULT (STDMETHODCALLTYPE *TbProgress)(void *, HWND, ULONGLONG, ULONGLONG);
__declspec(dllimport) DWORD WINAPI NovaTaskbarProgress(HWND h, DWORD what, DWORD state, DWORD permille);
static ULONG_PTR stack_now(void)
{
#ifdef _M_IX86
    ULONG_PTR sp;
    __asm__ volatile("movl %%esp, %0" : "=r"(sp));
    return sp;
#else
    return 0;
#endif
}
__declspec(dllimport) DWORD WINAPI NovaTaskbarThumbs(HWND h, DWORD arg, const void *in);
static WNDPROC g_thumb_proc;
static WPARAM g_thumb_cmd;
static LRESULT CALLBACK thumb_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && !g_thumb_cmd) g_thumb_cmd = wp;
    return CallWindowProcW(g_thumb_proc, h, m, wp, lp);
}
static void taskbar_tests(void)
{
    void *tb = 0;
    CHECK("TaskbarList", CoCreateInstance(&CLSID_TaskbarList_T, 0, CLSCTX_INPROC_SERVER, &IID_ITaskbarList4_T, &tb) == S_OK && tb);
    if (!tb) return;
    void **vt = *(void ***)tb;
    static const signed char args[] = { 0, 1, 1, 1, 1, 2, -1, 2, 2, 1, 2, 3, 3, 3, 2, 3, 2, 2, 2 };   /* from HrInit; -1 SetProgressValue */
    int ok = 1;
    for (int i = 0; i < (int)sizeof(args); i++) {
        void *m = vt[3 + i];
        ULONG_PTR before = stack_now();
        HRESULT hr;
        switch (args[i]) {
        case 0: hr = ((Tb0)m)(tb); break;
        case 1: hr = ((Tb1)m)(tb, 1); break;
        case 2: hr = ((Tb2)m)(tb, 1, 2); break;
        case 3: hr = ((Tb3)m)(tb, 1, 2, 3); break;
        default: hr = ((TbProgress)m)(tb, 0, 50, 100); break;
        }
        if (hr != S_OK || stack_now() != before) { ok = 0; printf("TaskbarList method %d: %08lx\n", 3 + i, (unsigned long)hr); }
    }
    CHECK("TaskbarList methods (and their stack)", ok);

    /* the dock shows a window's progress: the state and value read back */
    HWND w = CreateWindowExW(0, L"STATIC", L"comtest progress", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 300, 200, 0, 0, 0, 0);
    CHECK("window for the progress bar", w != 0);
    if (w) {
        typedef HRESULT (STDMETHODCALLTYPE *TbState)(void *, HWND, ULONG_PTR);
        TbProgress value = (TbProgress)vt[9];
        TbState state = (TbState)vt[10];
        CHECK("SetProgressState(indeterminate)", state(tb, w, 1) == S_OK && NovaTaskbarProgress(w, 0, 0, 0) == 1);
        CHECK("SetProgressValue makes it normal", value(tb, w, 30, 100) == S_OK &&
              NovaTaskbarProgress(w, 0, 0, 0) == (2 | 300 << 8));
        CHECK("SetProgressState(paused) keeps the value", state(tb, w, 8) == S_OK &&
              NovaTaskbarProgress(w, 0, 0, 0) == (8 | 300 << 8));
        CHECK("SetProgressValue of a big file", value(tb, w, 3000000000ULL, 12000000000ULL) == S_OK &&
              NovaTaskbarProgress(w, 0, 0, 0) == (8 | 250 << 8));
        CHECK("SetProgressValue past the end", value(tb, w, 7, 5) == S_OK && NovaTaskbarProgress(w, 0, 0, 0) >> 8 == 1000);
        CHECK("SetProgressState(none) takes the bar away", state(tb, w, 0) == S_OK && (NovaTaskbarProgress(w, 0, 0, 0) & 255) == 0);
        typedef HRESULT (STDMETHODCALLTYPE *TbOverlay)(void *, HWND, HICON, LPCWSTR);
        TbOverlay overlay = (TbOverlay)vt[18];
        CHECK("SetOverlayIcon puts an icon on the dock button", overlay(tb, w, LoadIconW(0, (LPCWSTR)IDI_WARNING), L"Warning") == S_OK &&
              (NovaTaskbarProgress(w, 0, 0, 0) >> 25 & 1) == 1);
        CHECK("SetOverlayIcon(NULL) takes it away", overlay(tb, w, 0, 0) == S_OK && (NovaTaskbarProgress(w, 0, 0, 0) >> 25 & 1) == 0);

        /* thumbnail toolbar buttons: listed in the dock's menu, and a
         * click on one is the window's WM_COMMAND with THBN_CLICKED */
        typedef struct { DWORD mask; UINT id; UINT bitmap; HICON icon; WCHAR tip[260]; DWORD flags; } ThumbBtn;
        typedef HRESULT (STDMETHODCALLTYPE *TbThumbs)(void *, HWND, UINT, ThumbBtn *);
        static ThumbBtn btn[3] = {
            { 4 | 8, 10, 0, 0, L"Previous", 0 }, { 4 | 8, 11, 0, 0, L"Play", 0 }, { 4 | 8, 12, 0, 0, L"Hidden", 8 },
        };
        CHECK("ThumbBarAddButtons lists the buttons shown", ((TbThumbs)vt[15])(tb, w, 3, btn) == S_OK && NovaTaskbarThumbs(w, 2, 0) == 2);
        ThumbBtn up = { 8, 11, 0, 0, L"", 1 };                  /* THB_FLAGS: THBF_DISABLED */
        CHECK("ThumbBarUpdateButtons disables one", ((TbThumbs)vt[16])(tb, w, 1, &up) == S_OK && NovaTaskbarThumbs(w, 2, 0) == 1);
        g_thumb_cmd = 0;
        g_thumb_proc = (WNDPROC)SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)thumb_proc);
        NovaTaskbarThumbs(w, 3 | 11 << 8, 0);                    /* (the disabled one: nothing) */
        NovaTaskbarThumbs(w, 3 | 10 << 8, 0);
        for (int i = 0; i < 200 && !g_thumb_cmd; i++) {
            MSG m;
            while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            if (!g_thumb_cmd) Sleep(10);
        }
        CHECK("a click on a thumbnail button is WM_COMMAND with THBN_CLICKED", g_thumb_cmd == MAKEWPARAM(10, 0x1800));
        SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)g_thumb_proc);

        /* FlashWindowEx: the dock button of a window behind another asks
         * to be looked at until the window is activated */
        HWND w2 = CreateWindowExW(0, L"STATIC", L"comtest front", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 80, 80, 300, 200, 0, 0, 0, 0);
        if (w2) {
            SetForegroundWindow(w2);
            FLASHWINFO fi = { sizeof(fi), w, FLASHW_ALL | FLASHW_TIMERNOFG, 0, 0 };
            CHECK("FlashWindowEx on a window behind another", !FlashWindowEx(&fi) && NovaTaskbarProgress(w, 0, 0, 0) >> 24 == 1);
            fi.dwFlags = FLASHW_STOP;
            CHECK("FlashWindowEx(FLASHW_STOP) takes it off", FlashWindowEx(&fi) == FALSE && NovaTaskbarProgress(w, 0, 0, 0) >> 24 == 0);
            CHECK("FlashWindow asks again", FlashWindow(w, TRUE) == FALSE && NovaTaskbarProgress(w, 0, 0, 0) >> 24 == 1);
            SetForegroundWindow(w);
            CHECK("activating the window answers it", NovaTaskbarProgress(w, 0, 0, 0) >> 24 == 0);
            CHECK("the active window is not flashed", FlashWindow(w, TRUE) == TRUE && NovaTaskbarProgress(w, 0, 0, 0) >> 24 == 0);
            DestroyWindow(w2);
        }
        DestroyWindow(w);
    }
    ((RelFn)vt[2])(tb);
}

/* ---- shell32's Shell.Application: IShellDispatch6, whose Windows() is the
 * list of Explorer's windows: none on NovaOS (ImageGlass starts so) ---- */
DEFINE_GUID(CLSID_Shell_T, 0x13709620, 0xC279, 0x11CE, 0xA4, 0x9E, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00);
DEFINE_GUID(IID_IShellDispatch6_T, 0x286E6F1B, 0x7113, 0x4355, 0x95, 0x62, 0x96, 0xB7, 0xE9, 0xD6, 0x4C, 0x54);
DEFINE_GUID(IID_IShellWindows_T, 0x85CB6900, 0x4D95, 0x11CF, 0x96, 0x0C, 0x00, 0x80, 0xC7, 0xF4, 0xEE, 0x85);
DEFINE_GUID(IID_IEnumVARIANT_T, 0x00020404, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
static void shell_dispatch_tests(void)
{
    void *sh = 0;
    CHECK("Shell.Application", CoCreateInstance(&CLSID_Shell_T, 0, CLSCTX_INPROC_SERVER, &IID_IShellDispatch6_T, &sh) == S_OK && sh);
    if (!sh) return;
    void **vt = *(void ***)sh;
    typedef HRESULT (STDMETHODCALLTYPE *Get)(void *, void **);
    void *app = 0, *wd = 0, *sw = 0;
    CHECK("IShellDispatch.Application is the shell", ((Get)vt[7])(sh, &app) == S_OK && app == sh);
    if (app) ((RelFn)vt[2])(app);
    ULONG_PTR before = stack_now();
    HRESULT hr = ((Get)vt[11])(sh, &wd);
    CHECK("IShellDispatch.Windows (and its stack)", hr == S_OK && wd && stack_now() == before);
    if (wd) {
        void **wv = *(void ***)wd;
        CHECK("its windows are an IShellWindows", ((QiFn)wv[0])(wd, &IID_IShellWindows_T, &sw) == S_OK && sw);
        ((RelFn)wv[2])(wd);
    }
    if (sw) {
        void **wv = *(void ***)sw;
        typedef HRESULT (STDMETHODCALLTYPE *Count)(void *, LONG *);
        typedef HRESULT (STDMETHODCALLTYPE *Item)(void *, VARIANT, void **);
        typedef HRESULT (STDMETHODCALLTYPE *Find)(void *, VARIANT *, VARIANT *, int, LONG *, int, void **);
        typedef HRESULT (STDMETHODCALLTYPE *Next)(void *, ULONG, VARIANT *, ULONG *);
        LONG n = -1;
        CHECK("no Explorer windows", ((Count)wv[7])(sw, &n) == S_OK && n == 0);
        VARIANT idx; VariantInit(&idx); idx.vt = VT_I4; idx.lVal = 0;
        void *d = (void *)1;
        before = stack_now();
        hr = ((Item)wv[8])(sw, idx, &d);
        CHECK("Item(0) finds none (and its stack)", hr == S_FALSE && !d && stack_now() == before);
        VARIANT loc, root; VariantInit(&loc); VariantInit(&root);
        LONG hwnd = 1; d = (void *)1;
        before = stack_now();
        hr = ((Find)wv[15])(sw, &loc, &root, 8 /* SWC_DESKTOP */, &hwnd, 1 /* SWFO_NEEDDISPATCH */, &d);
        CHECK("FindWindowSW finds no desktop (and its stack)", hr == S_FALSE && !d && !hwnd && stack_now() == before);
        void *en = 0;
        typedef HRESULT (STDMETHODCALLTYPE *NewEnum)(void *, void **);
        CHECK("_NewEnum", ((NewEnum)wv[9])(sw, &en) == S_OK && en);
        if (en) {
            void **ev = *(void ***)en;
            VARIANT v; VariantInit(&v);
            ULONG got = 9;
            CHECK("its enumerator is empty", ((Next)ev[3])(en, 1, &v, &got) == S_FALSE && got == 0);
            ((RelFn)ev[2])(en);
        }
        ((RelFn)wv[2])(sw);
    }
    ((RelFn)vt[2])(sh);
}

/* ---- jump lists: shell32's DestinationList and EnumerableObjectCollection
 * (WPF programs with a JumpList stop at start without them); the tasks
 * reach the kernel, whose dock menu lists them ---- */
DEFINE_GUID(CLSID_DestinationList_T, 0x77F10CF0, 0x3DB5, 0x4966, 0xB5, 0x20, 0xB7, 0xC5, 0x4F, 0xD3, 0x5E, 0xD6);
DEFINE_GUID(IID_ICustomDestinationList_T, 0x6332DEBF, 0x87B5, 0x4670, 0x90, 0xC0, 0x5E, 0x57, 0xB4, 0x08, 0xA4, 0x9E);
DEFINE_GUID(CLSID_EnumerableObjectCollection_T, 0x2D3468C1, 0x36A7, 0x43B6, 0xAC, 0x24, 0xD3, 0xF0, 0x2F, 0xD9, 0x60, 0x7A);
DEFINE_GUID(IID_IObjectCollection_T, 0x5632B1A4, 0xE38A, 0x400A, 0x92, 0x8A, 0xD4, 0xCD, 0x63, 0x23, 0x02, 0x95);
DEFINE_GUID(IID_IObjectArray_T, 0x92CA9DCD, 0x5622, 0x4BBA, 0xA8, 0x05, 0x5E, 0x9F, 0x54, 0x1B, 0xD8, 0xC9);
DEFINE_GUID(CLSID_ApplicationDocumentLists_T, 0x86BEC222, 0x30F2, 0x47E0, 0x9F, 0x25, 0x60, 0xD1, 0x1C, 0xD7, 0x5C, 0x28);
DEFINE_GUID(IID_IApplicationDocumentLists_T, 0x3C594F9F, 0x9F30, 0x47A1, 0x97, 0x9A, 0xC9, 0xE8, 0x3D, 0x3D, 0x0A, 0x06);
DEFINE_GUID(IID_IPropertyStore_T, 0x886D8EEB, 0x8CF2, 0x4446, 0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99);
typedef struct { GUID fmtid; DWORD pid; } PKey;
typedef struct { WORD vt, r1, r2, r3; ULONG_PTR v, v2; } PVar;
static const PKey PK_Title = { { 0xF29F85E0, 0x4FF9, 0x1068, { 0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9 } }, 2 };
static const PKey PK_Separator = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 6 };
typedef HRESULT (STDMETHODCALLTYPE *SetValFn)(void *, const PKey *, const PVar *);
typedef HRESULT (STDMETHODCALLTYPE *CountFn)(void *, UINT *);
typedef HRESULT (STDMETHODCALLTYPE *AtFn)(void *, UINT, REFIID, void **);
typedef HRESULT (STDMETHODCALLTYPE *ObjFn)(void *, void *);
typedef HRESULT (STDMETHODCALLTYPE *IdxFn)(void *, UINT);
typedef HRESULT (STDMETHODCALLTYPE *BeginFn)(void *, UINT *, REFIID, void **);
typedef HRESULT (STDMETHODCALLTYPE *CatFn)(void *, LPCWSTR, void *);
typedef HRESULT (STDMETHODCALLTYPE *KnownFn)(void *, int);
typedef HRESULT (STDMETHODCALLTYPE *GetListFn)(void *, int, UINT, REFIID, void **);
enum { OA_COUNT = 3, OA_AT, OC_ADD, OC_ADDFROM, OC_REMOVEAT, OC_CLEAR,
       DL_SETAPPID = 3, DL_BEGIN, DL_APPENDCAT, DL_APPENDKNOWN, DL_ADDTASKS, DL_COMMIT, DL_REMOVED, DL_DELETE, DL_ABORT };

/* a task: a shortcut to this program, @title as its System.Title (NULL: a
 * separator) */
static void *jump_task(const WCHAR *title, const WCHAR *args)
{
    void *sl = 0, *ps = 0;
    if (CoCreateInstance(&CLSID_ShellLink_T, 0, CLSCTX_INPROC_SERVER, &IID_IShellLinkW_T, &sl) != S_OK) return 0;
    WCHAR exe[MAX_PATH];
    GetModuleFileNameW(0, exe, MAX_PATH);
    ((SetStrFn)VT(sl)[SL_SETPATH])(sl, exe);
    ((SetStrFn)VT(sl)[SL_SETARGS])(sl, args);
    if (((QiFn)VT(sl)[0])(sl, &IID_IPropertyStore_T, &ps) == S_OK && ps) {
        PVar v = { 0 };
        if (title) { v.vt = 31; v.v = (ULONG_PTR)title; ((SetValFn)VT(ps)[6])(ps, &PK_Title, &v); }
        else { v.vt = 11; v.v = (USHORT)0xFFFF; ((SetValFn)VT(ps)[6])(ps, &PK_Separator, &v); }
        ((RelFn)VT(ps)[2])(ps);
    }
    return sl;
}

static void jumplist_tests(void)
{
    void *dl = 0, *col = 0, *removed = 0;
    CHECK("DestinationList", CoCreateInstance(&CLSID_DestinationList_T, 0, CLSCTX_INPROC_SERVER, &IID_ICustomDestinationList_T, &dl) == S_OK && dl);
    CHECK("EnumerableObjectCollection", CoCreateInstance(&CLSID_EnumerableObjectCollection_T, 0, CLSCTX_INPROC_SERVER, &IID_IObjectCollection_T, &col) == S_OK && col);
    if (!dl || !col) return;
    UINT slots = 0, n = 99;
    CHECK("ICustomDestinationList::SetAppID", ((SetStrFn)VT(dl)[DL_SETAPPID])(dl, L"NovaOS.ComTest") == S_OK);
    CHECK("BeginList", ((BeginFn)VT(dl)[DL_BEGIN])(dl, &slots, &IID_IObjectArray_T, &removed) == S_OK && slots > 0 && removed &&
                       ((CountFn)VT(removed)[OA_COUNT])(removed, &n) == S_OK && n == 0);
    if (removed) ((RelFn)VT(removed)[2])(removed);
    void *t1 = jump_task(L"Say hello", L"/jump hello"), *t2 = jump_task(NULL, L""), *t3 = jump_task(L"Say goodbye", L"/jump bye");
    CHECK("jump list tasks", t1 && t2 && t3);
    if (!t1 || !t2 || !t3) return;
    ((ObjFn)VT(col)[OC_ADD])(col, t1);
    ((ObjFn)VT(col)[OC_ADD])(col, t2);
    ((ObjFn)VT(col)[OC_ADD])(col, t3);
    n = 0;
    void *back = 0;
    CHECK("IObjectCollection holds them", ((CountFn)VT(col)[OA_COUNT])(col, &n) == S_OK && n == 3 &&
          ((AtFn)VT(col)[OA_AT])(col, 2, &IID_IShellLinkW_T, &back) == S_OK && back == t3);
    if (back) ((RelFn)VT(back)[2])(back);
    CHECK("IObjectCollection::RemoveObjectAt past the end", ((IdxFn)VT(col)[OC_REMOVEAT])(col, 3) == E_INVALIDARG);
    CHECK("AppendCategory", ((CatFn)VT(dl)[DL_APPENDCAT])(dl, L"Recent", col) == S_OK);
    CHECK("AppendKnownCategory", ((KnownFn)VT(dl)[DL_APPENDKNOWN])(dl, 2) == S_OK);
    CHECK("AddUserTasks", ((ObjFn)VT(dl)[DL_ADDTASKS])(dl, col) == S_OK);
    CHECK("CommitList gives the dock its tasks (not the separator)", ((Tb0)VT(dl)[DL_COMMIT])(dl) == S_OK &&
          NtNovaGuiCtl(0, 42, 1, NULL) == 2);
    CHECK("IObjectCollection::Clear", ((Tb0)VT(col)[OC_CLEAR])(col) == S_OK && ((CountFn)VT(col)[OA_COUNT])(col, &n) == S_OK && n == 0);
    CHECK("DeleteList takes them away", ((SetStrFn)VT(dl)[DL_DELETE])(dl, NULL) == S_OK && NtNovaGuiCtl(0, 42, 1, NULL) == 0);
    ((ObjFn)VT(col)[OC_ADD])(col, t1);
    ((BeginFn)VT(dl)[DL_BEGIN])(dl, &slots, &IID_IObjectArray_T, &removed);
    if (removed) ((RelFn)VT(removed)[2])(removed);
    ((ObjFn)VT(dl)[DL_ADDTASKS])(dl, col);
    CHECK("AbortList keeps the list as it was", ((Tb0)VT(dl)[DL_ABORT])(dl) == S_OK && NtNovaGuiCtl(0, 42, 1, NULL) == 0);
    ((ObjFn)VT(dl)[DL_ADDTASKS])(dl, col);
    CHECK("a list of one task", ((Tb0)VT(dl)[DL_COMMIT])(dl) == S_OK && NtNovaGuiCtl(0, 42, 1, NULL) == 1);
    ((RelFn)VT(t1)[2])(t1); ((RelFn)VT(t2)[2])(t2); ((RelFn)VT(t3)[2])(t3);
    ((RelFn)VT(col)[2])(col);
    ((RelFn)VT(dl)[2])(dl);

    void *docs = 0, *list = 0;
    CHECK("ApplicationDocumentLists", CoCreateInstance(&CLSID_ApplicationDocumentLists_T, 0, CLSCTX_INPROC_SERVER, &IID_IApplicationDocumentLists_T, &docs) == S_OK && docs);
    if (docs) {
        n = 99;
        CHECK("IApplicationDocumentLists::GetList (none yet)", ((GetListFn)VT(docs)[4])(docs, 0, 10, &IID_IObjectArray_T, &list) == S_OK && list &&
              ((CountFn)VT(list)[OA_COUNT])(list, &n) == S_OK && n == 0);
        if (list) ((RelFn)VT(list)[2])(list);
        ((RelFn)VT(docs)[2])(docs);
    }
}

/* ---- the standard picture object: what WinForms builds every Cursor read from a stream with ---- */
DEFINE_GUID(IID_IPicture_T, 0x7BF80980, 0xBF32, 0x101A, 0x8B, 0xBB, 0x00, 0xAA, 0x00, 0x30, 0x0C, 0xAB);
DEFINE_GUID(IID_IPersistStream_T, 0x00000109, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
typedef struct { UINT cb, type; void *h, *h2; } PictDescT;
__declspec(dllimport) HRESULT WINAPI OleCreatePictureIndirect(PictDescT *d, REFIID riid, BOOL own, void **ppv);
__declspec(dllimport) HRESULT WINAPI OleLoadPicture(IStream *s, LONG size, BOOL run, REFIID riid, void **ppv);
typedef HRESULT (STDMETHODCALLTYPE *PicUintFn)(void *, UINT *);
typedef HRESULT (STDMETHODCALLTYPE *PicShortFn)(void *, SHORT *);
typedef HRESULT (STDMETHODCALLTYPE *PicLongFn)(void *, LONG *);
typedef HRESULT (STDMETHODCALLTYPE *PsLoadFn)(void *, IStream *);
enum { PIC_HANDLE = 3, PIC_TYPE = 5, PIC_WIDTH = 6, PIC_HEIGHT = 7, PS_LOAD = 5 };

/* a 16x16 32-bit .ico (@kind 1) or .cur (@kind 2, hot spot 3,5) */
static size_t make_icon_file(BYTE *f, int kind)
{
    memset(f, 0, 6 + 16 + 40 + 16 * 16 * 4 + 16 * 4);
    f[2] = (BYTE)kind; f[4] = 1;
    BYTE *e = f + 6;
    e[0] = 16; e[1] = 16;
    *(WORD *)(e + 4) = kind == 2 ? 3 : 1;
    *(WORD *)(e + 6) = kind == 2 ? 5 : 32;
    *(DWORD *)(e + 8) = 40 + 16 * 16 * 4 + 16 * 4;
    *(DWORD *)(e + 12) = 22;
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)(f + 22);
    bh->biSize = 40; bh->biWidth = 16; bh->biHeight = 32; bh->biPlanes = 1; bh->biBitCount = 32;
    DWORD *px = (DWORD *)(f + 22 + 40);
    for (int i = 0; i < 256; i++) px[i] = 0xFF0000FFu;
    return 6 + 16 + 40 + 16 * 16 * 4 + 16 * 4;
}

static IStream *stream_of(const void *d, size_t n)
{
    IStream *s = 0;
    if (FAILED(CreateStreamOnHGlobal(0, TRUE, &s))) return 0;
    LARGE_INTEGER z = { 0 };
    s->lpVtbl->Write(s, d, (ULONG)n, 0);
    s->lpVtbl->Seek(s, z, STREAM_SEEK_SET, 0);
    return s;
}

static void picture_tests(void)
{
    static BYTE f[2048];
    for (int kind = 1; kind <= 2; kind++) {
        size_t n = make_icon_file(f, kind);
        void *pic = 0, *ps = 0;
        IStream *s = stream_of(f, n);
        CHECK("OleCreatePictureIndirect (empty)", OleCreatePictureIndirect(0, &IID_IPicture_T, TRUE, &pic) == S_OK && pic);
        if (!pic || !s) continue;
        CHECK("picture IPersistStream", ((QiFn)VT(pic)[0])(pic, &IID_IPersistStream_T, &ps) == S_OK && ps);
        if (ps) {
            CHECK("picture Load", ((PsLoadFn)VT(ps)[PS_LOAD])(ps, s) == S_OK);
            ((RelFn)VT(ps)[2])(ps);
        }
        SHORT type = 0;
        UINT h = 0;
        LONG w = 0, ht = 0;
        CHECK("picture is an icon", ((PicShortFn)VT(pic)[PIC_TYPE])(pic, &type) == S_OK && type == 3);
        CHECK("picture size in HIMETRIC", ((PicLongFn)VT(pic)[PIC_WIDTH])(pic, &w) == S_OK && w == 423 &&
                                          ((PicLongFn)VT(pic)[PIC_HEIGHT])(pic, &ht) == S_OK && ht == 423);
        CHECK("picture handle", ((PicUintFn)VT(pic)[PIC_HANDLE])(pic, &h) == S_OK && h);
        ICONINFO ii = { 0 };
        HICON icon = (HICON)(ULONG_PTR)h;          /* widened back from 32 bits, as WinForms does */
        CHECK("picture handle is an HICON", GetIconInfo(icon, &ii));
        if (kind == 2) CHECK("cursor hot spot", !ii.fIcon && ii.xHotspot == 3 && ii.yHotspot == 5);
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        HCURSOR c = (HCURSOR)CopyImage(icon, IMAGE_CURSOR, 16, 16, 0);
        CHECK("CopyImage of the picture's icon", c != 0);
        if (c) DestroyCursor(c);
        ((RelFn)VT(pic)[2])(pic);
        s->lpVtbl->Release(s);
    }

    /* a 2x2 24-bit .bmp through OleLoadPicture */
    memset(f, 0, 14 + 40 + 16);
    f[0] = 'B'; f[1] = 'M';
    *(DWORD *)(f + 2) = 14 + 40 + 16;
    *(DWORD *)(f + 10) = 14 + 40;
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)(f + 14);
    bh->biSize = 40; bh->biWidth = 2; bh->biHeight = 2; bh->biPlanes = 1; bh->biBitCount = 24;
    IStream *s = stream_of(f, 14 + 40 + 16);
    void *pic = 0;
    SHORT type = 0;
    LONG w = 0;
    CHECK("OleLoadPicture (bitmap)", s && OleLoadPicture(s, 0, FALSE, &IID_IPicture_T, &pic) == S_OK && pic &&
                                     ((PicShortFn)VT(pic)[PIC_TYPE])(pic, &type) == S_OK && type == 1 &&
                                     ((PicLongFn)VT(pic)[PIC_WIDTH])(pic, &w) == S_OK && w == 53);
    if (pic) ((RelFn)VT(pic)[2])(pic);
    if (s) s->lpVtbl->Release(s);

    /* not a picture */
    s = stream_of("hello, world", 12);
    pic = 0;
    CHECK("OleLoadPicture refuses text", s && FAILED(OleLoadPicture(s, 0, FALSE, &IID_IPicture_T, &pic)) && !pic);
    if (s) s->lpVtbl->Release(s);
}

/* GDI+ bitmaps from icon and cursor files, as .NET's Bitmap(Stream) makes
   one from an .ico resource (gdiplus.dll, loaded here by name) */
typedef int (WINAPI *GdipStartupFn)(ULONG_PTR *, const void *, void *);
typedef int (WINAPI *GdipFromStreamFn)(IStream *, void **);
typedef int (WINAPI *GdipUintFn)(void *, UINT *);
typedef int (WINAPI *GdipGuidFn)(void *, GUID *);
typedef int (WINAPI *GdipPixelFn)(void *, INT, INT, DWORD *);
typedef int (WINAPI *GdipDisposeFn)(void *);

static void gdiplus_icon_tests(void)
{
    static const GUID icon_format = { 0xb96b3cb5, 0x0728, 0x11d3, { 0x9d, 0x7b, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    static BYTE f[2048];
    HMODULE g = LoadLibraryW(L"gdiplus.dll");
    CHECK("load gdiplus.dll", g != 0);
    if (!g) return;
    GdipStartupFn startup = (GdipStartupFn)GetProcAddress(g, "GdiplusStartup");
    GdipFromStreamFn from_stream = (GdipFromStreamFn)GetProcAddress(g, "GdipCreateBitmapFromStream");
    GdipUintFn width = (GdipUintFn)GetProcAddress(g, "GdipGetImageWidth"), height = (GdipUintFn)GetProcAddress(g, "GdipGetImageHeight");
    GdipGuidFn raw = (GdipGuidFn)GetProcAddress(g, "GdipGetImageRawFormat");
    GdipPixelFn pixel = (GdipPixelFn)GetProcAddress(g, "GdipBitmapGetPixel");
    GdipDisposeFn dispose = (GdipDisposeFn)GetProcAddress(g, "GdipDisposeImage");
    CHECK("gdiplus exports", startup && from_stream && width && height && raw && pixel && dispose);
    if (!startup || !from_stream || !width || !height || !raw || !pixel || !dispose) return;
    struct { UINT32 version; void *callback; BOOL no_thread, no_codecs; } in = { 1, 0, FALSE, FALSE };
    ULONG_PTR token = 0;
    CHECK("GdiplusStartup", startup(&token, &in, 0) == 0);
    for (int kind = 1; kind <= 2; kind++) {
        size_t n = make_icon_file(f, kind);
        f[22 + 40 + 16 * 16 * 4 + 15 * 4] = 0x80;       /* the mask's first bit of the top row: ignored, as the image has alpha */
        IStream *s = stream_of(f, n);
        void *b = 0;
        UINT w = 0, h = 0;
        GUID fmt = { 0 };
        DWORD px = 0;
        CHECK(kind == 1 ? "GDI+ bitmap from an icon" : "GDI+ bitmap from a cursor", s && from_stream(s, &b) == 0 && b);
        if (b) {
            CHECK("GDI+ icon size", width(b, &w) == 0 && w == 16 && height(b, &h) == 0 && h == 16);
            CHECK("GDI+ icon format", raw(b, &fmt) == 0 && !memcmp(&fmt, &icon_format, sizeof fmt));
            CHECK("GDI+ icon pixel", pixel(b, 0, 0, &px) == 0 && px == 0xFF0000FFu);
            dispose(b);
        }
        if (s) s->lpVtbl->Release(s);
    }
    /* a 4-bit icon with no alpha: its mask makes the top-left pixel transparent */
    memset(f, 0, 6 + 16 + 40 + 64 + 16 * 8 + 16 * 4);
    f[2] = 1; f[4] = 1;
    f[6] = 16; f[7] = 16; f[6 + 4] = 1; f[6 + 6] = 4;
    *(DWORD *)(f + 6 + 8) = 40 + 64 + 16 * 8 + 16 * 4;
    *(DWORD *)(f + 6 + 12) = 22;
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)(f + 22);
    bh->biSize = 40; bh->biWidth = 16; bh->biHeight = 32; bh->biPlanes = 1; bh->biBitCount = 4;
    *(DWORD *)(f + 22 + 40 + 4) = 0x0000FF00;             /* colour 1: green */
    memset(f + 22 + 40 + 64, 0x11, 16 * 8);               /* every pixel colour 1 */
    f[22 + 40 + 64 + 16 * 8 + 15 * 4] = 0x80;             /* the top row's first pixel masked out */
    IStream *s = stream_of(f, 6 + 16 + 40 + 64 + 16 * 8 + 16 * 4);
    void *b = 0;
    DWORD p0 = 1, p1 = 0;
    CHECK("GDI+ bitmap from a 4-bit icon", s && from_stream(s, &b) == 0 && b &&
                                           pixel(b, 0, 0, &p0) == 0 && p0 == 0 &&
                                           pixel(b, 1, 0, &p1) == 0 && p1 == 0xFF00FF00u);
    if (b) dispose(b);
    if (s) s->lpVtbl->Release(s);

    /* an indexed bitmap, the way Mono's System.Drawing builds an icon's:
     * a 4-bit one has the 16 VGA colours, takes a palette of its own and
     * pixel indices through LockBits, and shows their colours */
    typedef struct { INT x, y, w, h; } Rc;
    typedef struct { UINT w, h; INT stride; INT fmt; void *scan0; ULONG_PTR reserved; } Bd;
    typedef int (WINAPI *Scan0Fn)(INT, INT, INT, INT, BYTE *, void **);
    typedef int (WINAPI *PalSizeFn)(void *, INT *);
    typedef int (WINAPI *PalFn)(void *, void *, INT);
    typedef int (WINAPI *SetPalFn)(void *, const void *);
    typedef int (WINAPI *LockFn)(void *, const Rc *, UINT, INT, Bd *);
    typedef int (WINAPI *UnlockFn)(void *, Bd *);
    typedef int (WINAPI *FmtFn)(void *, INT *);
    Scan0Fn scan0 = (Scan0Fn)GetProcAddress(g, "GdipCreateBitmapFromScan0");
    PalSizeFn pal_size = (PalSizeFn)GetProcAddress(g, "GdipGetImagePaletteSize");
    PalFn get_pal = (PalFn)GetProcAddress(g, "GdipGetImagePalette");
    SetPalFn set_pal = (SetPalFn)GetProcAddress(g, "GdipSetImagePalette");
    LockFn lock = (LockFn)GetProcAddress(g, "GdipBitmapLockBits");
    UnlockFn unlock = (UnlockFn)GetProcAddress(g, "GdipBitmapUnlockBits");
    FmtFn pixfmt = (FmtFn)GetProcAddress(g, "GdipGetImagePixelFormat");
    if (!scan0 || !pal_size || !get_pal || !set_pal || !lock || !unlock || !pixfmt) { CHECK("GDI+ palette exports", 0); return; }
    void *ib = 0;
    INT fmt = 0, psz = 0;
    struct { UINT flags, count; DWORD e[256]; } pal = { 0 };
    CHECK("GDI+ 4-bit indexed bitmap", scan0(4, 2, 0, 0x00030402, NULL, &ib) == 0 && ib && pixfmt(ib, &fmt) == 0 && fmt == 0x00030402);
    if (!ib) return;
    CHECK("its palette: the 16 VGA colours", pal_size(ib, &psz) == 0 && psz == 8 + 16 * 4 &&
          get_pal(ib, &pal, psz) == 0 && pal.count == 16 && pal.e[0] == 0xFF000000u && pal.e[15] == 0xFFFFFFFFu);
    pal.e[2] = 0xFF123456u;
    pal.e[3] = 0xFFABCDEFu;
    CHECK("a palette of its own", set_pal(ib, &pal) == 0);
    Rc r = { 0, 0, 4, 2 };
    Bd d = { 0 };
    CHECK("LockBits in 4-bit", lock(ib, &r, 2 /* write */, 0x00030402, &d) == 0 && d.scan0);
    if (d.scan0) {
        ((BYTE *)d.scan0)[0] = 0x23; ((BYTE *)d.scan0)[1] = 0x32;           /* row 0: 2 3 3 2 */
        ((BYTE *)d.scan0)[d.stride] = 0x30; ((BYTE *)d.scan0)[d.stride + 1] = 0x0F;
        unlock(ib, &d);
    }
    DWORD c0 = 0, c1 = 0, c7 = 0;
    CHECK("its pixels are their entries' colours", pixel(ib, 0, 0, &c0) == 0 && c0 == 0xFF123456u &&
          pixel(ib, 1, 0, &c1) == 0 && c1 == 0xFFABCDEFu && pixel(ib, 3, 1, &c7) == 0 && c7 == 0xFFFFFFFFu);
    Bd rd = { 0 };
    CHECK("and read back as indices", lock(ib, &r, 1 /* read */, 0x00030402, &rd) == 0 && rd.scan0 &&
          ((BYTE *)rd.scan0)[0] == 0x23 && ((BYTE *)rd.scan0)[rd.stride + 1] == 0x0F);
    if (rd.scan0) unlock(ib, &rd);
    dispose(ib);
}

/* The Global Interface Table: a cookie for an interface pointer, traded
 * back on another thread (.NET 9 Windows Forms' clipboard data objects) */
typedef struct IGitT IGitT;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IGitT *, REFIID, void **);
    ULONG   (STDMETHODCALLTYPE *AddRef)(IGitT *);
    ULONG   (STDMETHODCALLTYPE *Release)(IGitT *);
    HRESULT (STDMETHODCALLTYPE *RegisterInterfaceInGlobal)(IGitT *, IUnknown *, REFIID, DWORD *);
    HRESULT (STDMETHODCALLTYPE *RevokeInterfaceFromGlobal)(IGitT *, DWORD);
    HRESULT (STDMETHODCALLTYPE *GetInterfaceFromGlobal)(IGitT *, DWORD, REFIID, void **);
} IGitTVtbl;
struct IGitT { const IGitTVtbl *lpVtbl; };
static const CLSID CLSID_StdGIT_ = { 0x00000323, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const IID IID_IGIT_ = { 0x00000146, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static IGitT *g_git_t;
static DWORD g_git_cookie;
static DWORD WINAPI git_thread(void *arg)
{
    IStream **out = arg;
    CoInitializeEx(0, COINIT_MULTITHREADED);
    HRESULT hr = g_git_t->lpVtbl->GetInterfaceFromGlobal(g_git_t, g_git_cookie, &IID_IStream, (void **)out);
    CoUninitialize();
    return (DWORD)hr;
}

static void git_tests(void)
{
    IGitT *git = 0;
    HRESULT hr = CoCreateInstance(&CLSID_StdGIT_, 0, CLSCTX_INPROC_SERVER, &IID_IGIT_, (void **)&git);
    CHECK("StdGlobalInterfaceTable", hr == S_OK && git);
    if (!git) return;
    IStream *stm = 0, *back = 0;
    CHECK("CreateStreamOnHGlobal", CreateStreamOnHGlobal(0, TRUE, &stm) == S_OK);
    ULONG n = 0;
    stm->lpVtbl->Write(stm, "hello", 5, &n);
    DWORD cookie = 0;
    CHECK("RegisterInterfaceInGlobal", git->lpVtbl->RegisterInterfaceInGlobal(git, (IUnknown *)stm, &IID_IStream, &cookie) == S_OK && cookie);
    g_git_t = git;
    g_git_cookie = cookie;
    HANDLE t = CreateThread(0, 0, git_thread, &back, 0, 0);
    DWORD code = 1;
    WaitForSingleObject(t, 10000);
    GetExitCodeThread(t, &code);
    CloseHandle(t);
    STATSTG st;
    CHECK("GetInterfaceFromGlobal on another thread", code == S_OK && back &&
          back->lpVtbl->Stat(back, &st, STATFLAG_NONAME) == S_OK && st.cbSize.QuadPart == 5);
    if (back) back->lpVtbl->Release(back);
    CHECK("RevokeInterfaceFromGlobal", git->lpVtbl->RevokeInterfaceFromGlobal(git, cookie) == S_OK);
    back = (IStream *)1;
    CHECK("revoked cookie", git->lpVtbl->GetInterfaceFromGlobal(git, cookie, &IID_IStream, (void **)&back) == E_INVALIDARG && !back);
    CHECK("revoked twice", git->lpVtbl->RevokeInterfaceFromGlobal(git, cookie) == E_INVALIDARG);
    CHECK("stream still held once", stm->lpVtbl->Release(stm) == 0);
    git->lpVtbl->Release(git);
}

static void shortcut_tests(void)
{
    void *sl = 0, *pf = 0;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink_T, 0, CLSCTX_INPROC_SERVER, &IID_IShellLinkW_T, &sl);
    CHECK("CoCreateInstance(ShellLink)", hr == S_OK && sl);
    if (!sl) return;
    ((SetStrFn)VT(sl)[SL_SETPATH])(sl, L"C:\\Programs\\hello.exe");
    ((SetStrFn)VT(sl)[SL_SETARGS])(sl, L"one \"two words\"");
    ((SetStrFn)VT(sl)[SL_SETDIR])(sl, L"C:\\Documents");
    ((SetStrFn)VT(sl)[SL_SETDESC])(sl, L"Says hello");
    ((SetIconFn)VT(sl)[SL_SETICON])(sl, L"C:\\Programs\\hello.exe", 2);
    CHECK("QueryInterface(IPersistFile)", ((QiFn)VT(sl)[0])(sl, &IID_IPersistFile_T, &pf) == S_OK && pf);
    CreateDirectoryA("C:\\Temp", 0);
    CHECK("IPersistFile::Save", pf && ((PfFileFn)VT(pf)[PF_SAVE])(pf, L"C:\\Temp\\hello.lnk", TRUE) == S_OK);
    if (pf) ((RelFn)VT(pf)[2])(pf);
    ((RelFn)VT(sl)[2])(sl);

    /* read it back into a new object */
    sl = pf = 0;
    CoCreateInstance(&CLSID_ShellLink_T, 0, CLSCTX_INPROC_SERVER, &IID_IShellLinkW_T, &sl);
    if (sl) ((QiFn)VT(sl)[0])(sl, &IID_IPersistFile_T, &pf);
    CHECK("IPersistFile::Load", pf && ((PfFileFn)VT(pf)[PF_LOAD])(pf, L"C:\\Temp\\hello.lnk", 0) == S_OK);
    WCHAR b[260];
    int idx = -1;
    b[0] = 0; ((GetPathFn)VT(sl)[SL_GETPATH])(sl, b, 260, 0, 0);
    CHECK("shortcut target", !wcscmp(b, L"C:\\Programs\\hello.exe"));
    b[0] = 0; ((GetStrFn)VT(sl)[SL_GETARGS])(sl, b, 260);
    CHECK("shortcut arguments", !wcscmp(b, L"one \"two words\""));
    b[0] = 0; ((GetStrFn)VT(sl)[SL_GETDIR])(sl, b, 260);
    CHECK("shortcut working folder", !wcscmp(b, L"C:\\Documents"));
    b[0] = 0; ((GetStrFn)VT(sl)[SL_GETDESC])(sl, b, 260);
    CHECK("shortcut description", !wcscmp(b, L"Says hello"));
    b[0] = 0; ((GetIconFn)VT(sl)[SL_GETICON])(sl, b, 260, &idx);
    CHECK("shortcut icon", !wcscmp(b, L"C:\\Programs\\hello.exe") && idx == 2);
    void *sa = 0;
    char a[260] = "";
    CHECK("IShellLinkA", ((QiFn)VT(sl)[0])(sl, &IID_IShellLinkA_T, &sa) == S_OK && sa &&
                         ((GetPathAFn)VT(sa)[SL_GETPATH])(sa, a, 260, 0, 0) == S_OK && !strcmp(a, "C:\\Programs\\hello.exe"));
    if (sa) ((RelFn)VT(sa)[2])(sa);
    if (pf) ((RelFn)VT(pf)[2])(pf);
    if (sl) ((RelFn)VT(sl)[2])(sl);
    DeleteFileA("C:\\Temp\\hello.lnk");
}

/* ---- shell32's item ID list helpers, by ordinal, as Lazarus programs
 * (PeaZip) look them up: ILGetNext #153, ILFindLastID #16, ILRemoveLastID
 * #17, ILCloneFirst #19, ILIsEqual #21, ILCombine #25 ---- */
static void pidl_tests(void)
{
    HMODULE sh = LoadLibraryA("shell32.dll");
    typedef void *(WINAPI *P1)(const void *);
    typedef void *(WINAPI *P2)(const void *, const void *);
    typedef BOOL (WINAPI *B1)(void *);
    typedef BOOL (WINAPI *B2)(const void *, const void *);
    P1 next = (P1)GetProcAddress(sh, (LPCSTR)153), last = (P1)GetProcAddress(sh, (LPCSTR)16);
    B1 remove = (B1)GetProcAddress(sh, (LPCSTR)17);
    P1 first = (P1)GetProcAddress(sh, (LPCSTR)19);
    typedef UINT (WINAPI *U1)(const void *);
    U1 size_fn = (U1)GetProcAddress(sh, (LPCSTR)152);
    B2 equal = (B2)GetProcAddress(sh, (LPCSTR)21);
    P2 combine = (P2)GetProcAddress(sh, (LPCSTR)25);
    typedef void (WINAPI *F1)(void *);
    F1 il_free = (F1)GetProcAddress(sh, (LPCSTR)155);
    CHECK("ILGetNext, ILFindLastID, ILRemoveLastID, ILCloneFirst, ILIsEqual, ILCombine by ordinal",
          next && last && remove && first && equal && combine && size_fn && il_free);
    if (!next || !last || !remove || !first || !equal || !combine || !size_fn || !il_free) return;
    /* two items: "ab" (cb 4) and "xyz" (cb 5), then the terminator */
    static const BYTE two[] = { 4, 0, 'a', 'b', 5, 0, 'x', 'y', 'z', 0, 0 };
    static const BYTE one[] = { 5, 0, 'x', 'y', 'z', 0, 0 };
    CHECK("ILGetNext steps over an item", next(two) == two + 4 && next(two + 9) == NULL);
    CHECK("ILFindLastID", last(two) == two + 4 && last(two + 9) == two + 9);
    void *f = first(two);
    CHECK("ILCloneFirst", f && size_fn(f) == 6 && !memcmp(f, two, 4) && ((BYTE *)f)[4] == 0);
    void *c = combine(f, one);
    CHECK("ILCombine", c && size_fn(c) == sizeof(two) && !memcmp(c, two, sizeof(two)) && equal(c, two));
    CHECK("ILIsEqual: not for different lists", !equal(f, two));
    CHECK("ILRemoveLastID", c && remove(c) && equal(c, f) && remove(c) && !remove(c));
    il_free(c);
    il_free(f);
    FreeLibrary(sh);
}

int main(void)
{
    HRESULT hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    CHECK("CoInitializeEx", hr == S_OK);
    CHECK("CoInitializeEx again", CoInitializeEx(0, COINIT_APARTMENTTHREADED) == S_FALSE);
    CHECK("changed mode", CoInitializeEx(0, COINIT_MULTITHREADED) == RPC_E_CHANGED_MODE);
    CoUninitialize();

    /* GUID strings */
    WCHAR s[40];
    GUID g;
    CHECK("StringFromGUID2", StringFromGUID2(&CLSID_NovaCalc, s, 40) == 39 &&
                             !wcscmp(s, L"{6E6F7661-4341-4C43-8001-000000000001}"));
    CHECK("CLSIDFromString", CLSIDFromString(s, &g) == S_OK && IsEqualGUID(&g, &CLSID_NovaCalc));
    CHECK("bad GUID string", IIDFromString(L"{nope}", &g) == E_INVALIDARG);
    GUID g1, g2;
    CHECK("CoCreateGuid", CoCreateGuid(&g1) == S_OK && CoCreateGuid(&g2) == S_OK && !IsEqualGUID(&g1, &g2) &&
                          (g1.Data3 >> 12) == 4);
    void *m = CoTaskMemAlloc(100);
    m = CoTaskMemRealloc(m, 1000);
    CHECK("CoTaskMem", m != 0);
    CoTaskMemFree(m);
    pidl_tests();

    /* activation through the registry: regsvr32 testdll.dll registers Nova.Calc */
    HMODULE srv = LoadLibraryA("testdll.dll");
    HRESULT (__stdcall *reg)(void) = (HRESULT (__stdcall *)(void))GetProcAddress(srv, "DllRegisterServer");
    CHECK("DllRegisterServer", reg && reg() == S_OK);
    CLSID c;
    CHECK("CLSIDFromProgID", CLSIDFromProgID(L"Nova.Calc", &c) == S_OK && IsEqualCLSID(&c, &CLSID_NovaCalc));
    LPOLESTR pid = 0;
    CHECK("ProgIDFromCLSID", ProgIDFromCLSID(&CLSID_NovaCalc, &pid) == S_OK && !wcscmp(pid, L"Nova.Calc.1"));
    CoTaskMemFree(pid);

    ICalc *calc = 0;
    hr = CoCreateInstance(&CLSID_NovaCalc, 0, CLSCTX_INPROC_SERVER, &IID_ICalc, (void **)&calc);
    CHECK("CoCreateInstance", hr == S_OK && calc);
    LONG sum = 0, count = 0;
    if (calc) {
        CHECK("ICalc::Add", calc->lpVtbl->Add(calc, 40, 2, &sum) == S_OK && sum == 42);
        IDispatch *disp = 0;
        CHECK("QueryInterface(IDispatch)", calc->lpVtbl->QueryInterface(calc, &IID_IDispatch, (void **)&disp) == S_OK);
        LPOLESTR name = L"Add";
        DISPID id = 0;
        CHECK("GetIDsOfNames", disp && disp->lpVtbl->GetIDsOfNames(disp, &IID_NULL, &name, 1, 0, &id) == S_OK && id == 1);
        VARIANT args[2], res;
        VariantInit(&args[0]); VariantInit(&args[1]); VariantInit(&res);
        args[1].vt = VT_I4; args[1].lVal = 7;                  /* first argument is last */
        args[0].vt = VT_R8; args[0].dblVal = 5.0;
        DISPPARAMS dp = { args, 0, 2, 0 };
        CHECK("IDispatch::Invoke", disp && disp->lpVtbl->Invoke(disp, 1, &IID_NULL, 0, DISPATCH_METHOD, &dp, &res, 0, 0) == S_OK &&
                                   res.vt == VT_I4 && res.lVal == 12);
        DISPPARAMS none = { 0, 0, 0, 0 };
        CHECK("property get", disp && disp->lpVtbl->Invoke(disp, 2, &IID_NULL, 0, DISPATCH_PROPERTYGET, &none, &res, 0, 0) == S_OK &&
                              res.lVal == 2);
        if (disp) disp->lpVtbl->Release(disp);
        calc->lpVtbl->get_Count(calc, &count);
        CHECK("get_Count", count == 2);
        calc->lpVtbl->Release(calc);
    }
    MULTI_QI qi[2] = { { &IID_IDispatch, 0, 0 }, { &IID_IStream, 0, 0 } };
    CHECK("CoCreateInstanceEx", CoCreateInstanceEx(&CLSID_NovaCalc, 0, CLSCTX_ALL, 0, 2, qi) == 0x00040012L &&
                                qi[0].hr == S_OK && qi[1].hr == E_NOINTERFACE);
    if (qi[0].pItf) qi[0].pItf->lpVtbl->Release(qi[0].pItf);
    CHECK("unregistered class", CoCreateInstance(&CLSID_Local, 0, CLSCTX_ALL, &IID_IUnknown, (void **)&calc) == REGDB_E_CLASSNOTREG);

    DWORD cookie;
    IUnknown *u = 0;
    CHECK("CoRegisterClassObject", CoRegisterClassObject(&CLSID_Local, (IUnknown *)&g_local, CLSCTX_INPROC_SERVER,
                                                         REGCLS_MULTIPLEUSE, &cookie) == S_OK);
    CHECK("create registered class", CoCreateInstance(&CLSID_Local, 0, CLSCTX_ALL, &IID_IUnknown, (void **)&u) == S_OK &&
                                     u == (IUnknown *)&g_local);
    CHECK("CoRevokeClassObject", CoRevokeClassObject(cookie) == S_OK && CoRevokeClassObject(cookie) == CO_E_OBJNOTREG);

    HRESULT (__stdcall *unreg)(void) = (HRESULT (__stdcall *)(void))GetProcAddress(srv, "DllUnregisterServer");
    CHECK("DllUnregisterServer", unreg && unreg() == S_OK && CLSIDFromProgID(L"Nova.Calc", &c) == CO_E_CLASSSTRING);

    /* IStream on memory */
    IStream *st;
    ULONG n = 0;
    char buf[16] = { 0 };
    LARGE_INTEGER zero = { 0 };
    CHECK("CreateStreamOnHGlobal", CreateStreamOnHGlobal(0, TRUE, &st) == S_OK);
    CHECK("IStream Write/Seek/Read", st->lpVtbl->Write(st, "stream!", 8, &n) == S_OK && n == 8 &&
                                     st->lpVtbl->Seek(st, zero, STREAM_SEEK_SET, 0) == S_OK &&
                                     st->lpVtbl->Read(st, buf, 16, &n) == S_OK && n == 8 && !strcmp(buf, "stream!"));
    st->lpVtbl->Release(st);

    /* BSTR */
    BSTR b = SysAllocString(L"hello");
    CHECK("SysAllocString", b && SysStringLen(b) == 5 && SysStringByteLen(b) == 10 && b[5] == 0);
    BSTR cat = 0;
    BSTR w = SysAllocString(L" world");
    CHECK("VarBstrCat", VarBstrCat(b, w, &cat) == S_OK && !wcscmp(cat, L"hello world"));
    CHECK("VarBstrCmp", VarBstrCmp(b, cat, 0, 0) == VARCMP_LT && VarBstrCmp(0, 0, 0, 0) == VARCMP_EQ);
    CHECK("SysReAllocString", SysReAllocString(&b, L"bye") && SysStringLen(b) == 3);
    SysFreeString(b); SysFreeString(w); SysFreeString(cat);

    /* VARIANT conversions */
    VARIANT v, o;
    VariantInit(&v); VariantInit(&o);
    v.vt = VT_BSTR; v.bstrVal = SysAllocString(L" 1234 ");
    CHECK("BSTR -> I4", VariantChangeType(&o, &v, 0, VT_I4) == S_OK && o.vt == VT_I4 && o.lVal == 1234);
    VariantClear(&v);
    v.vt = VT_R8; v.dblVal = 2.5;
    CHECK("R8 -> I4 (banker's rounding)", VariantChangeType(&o, &v, 0, VT_I4) == S_OK && o.lVal == 2);
    CHECK("R8 -> BSTR", VariantChangeType(&o, &v, 0, VT_BSTR) == S_OK && !wcscmp(o.bstrVal, L"2.5"));
    VariantClear(&o);
    v.vt = VT_I4; v.lVal = 300;
    CHECK("I4 -> UI1 overflow", VariantChangeType(&o, &v, 0, VT_UI1) == DISP_E_OVERFLOW);
    v.vt = VT_BOOL; v.boolVal = VARIANT_TRUE;
    CHECK("BOOL -> BSTR", VariantChangeType(&o, &v, VARIANT_ALPHABOOL, VT_BSTR) == S_OK && !wcscmp(o.bstrVal, L"True"));
    VariantClear(&o);
    SYSTEMTIME stime = { 2026, 9, 0, 28, 19, 6, 30, 0 }, back;
    DATE d;
    CHECK("SystemTimeToVariantTime", SystemTimeToVariantTime(&stime, &d) && (long)d == 46293);
    CHECK("VariantTimeToSystemTime", VariantTimeToSystemTime(d, &back) && back.wYear == 2026 && back.wMonth == 9 &&
                                     back.wDay == 28 && back.wHour == 19 && back.wMinute == 6 && back.wSecond == 30 &&
                                     back.wDayOfWeek == 1);
    v.vt = VT_DATE; v.date = d;
    CHECK("DATE -> BSTR", VariantChangeType(&o, &v, 0, VT_BSTR) == S_OK && !wcscmp(o.bstrVal, L"9/28/2026 7:06:30 PM"));
    VARIANT o2;
    VariantInit(&o2);
    CHECK("BSTR -> DATE", VariantChangeType(&o2, &o, 0, VT_DATE) == S_OK && o2.date > d - 1e-6 && o2.date < d + 1e-6);
    VariantClear(&o);

    /* SAFEARRAY */
    SAFEARRAYBOUND bounds[2] = { { 3, 0 }, { 4, 1 } };
    SAFEARRAY *sa = SafeArrayCreate(VT_I4, 2, bounds);
    LONG lb = -1, ub = -1, idx[2] = { 2, 4 }, val = 99, got = 0;
    CHECK("SafeArrayCreate", sa && SafeArrayGetDim(sa) == 2 && SafeArrayGetElemsize(sa) == 4);
    CHECK("bounds", SafeArrayGetLBound(sa, 2, &lb) == S_OK && lb == 1 && SafeArrayGetUBound(sa, 2, &ub) == S_OK && ub == 4 &&
                    SafeArrayGetUBound(sa, 1, &ub) == S_OK && ub == 2);
    CHECK("Put/GetElement", SafeArrayPutElement(sa, idx, &val) == S_OK && SafeArrayGetElement(sa, idx, &got) == S_OK && got == 99);
    LONG *data;
    CHECK("AccessData layout", SafeArrayAccessData(sa, (void **)&data) == S_OK && data[3 * 3 + 2] == 99 &&
                               SafeArrayDestroy(sa) == DISP_E_ARRAYISLOCKED && SafeArrayUnaccessData(sa) == S_OK);
    idx[0] = 3;
    CHECK("bad index", SafeArrayGetElement(sa, idx, &got) == DISP_E_BADINDEX);
    VARTYPE vt;
    CHECK("GetVartype", SafeArrayGetVartype(sa, &vt) == S_OK && vt == VT_I4);
    SafeArrayDestroy(sa);
    SAFEARRAY *bs = SafeArrayCreateVector(VT_BSTR, 0, 2), *copy = 0;
    LONG i0 = 1;
    BSTR e = SysAllocString(L"elem");
    CHECK("BSTR array", SafeArrayPutElement(bs, &i0, e) == S_OK && SafeArrayCopy(bs, &copy) == S_OK &&
                        !wcscmp(((BSTR *)copy->pvData)[1], L"elem") && ((BSTR *)copy->pvData)[1] != e);
    SysFreeString(e);
    SAFEARRAYBOUND nb = { 5, 0 };
    CHECK("SafeArrayRedim", SafeArrayRedim(copy, &nb) == S_OK && SafeArrayGetUBound(copy, 1, &ub) == S_OK && ub == 4);
    SafeArrayDestroy(bs);
    SafeArrayDestroy(copy);

    /* error info */
    ICreateErrorInfo *cei;
    IErrorInfo *ei = 0;
    BSTR desc = 0;
    CHECK("CreateErrorInfo", CreateErrorInfo(&cei) == S_OK && cei->lpVtbl->SetDescription(cei, L"it broke") == S_OK &&
                             cei->lpVtbl->QueryInterface(cei, &IID_IErrorInfo, (void **)&ei) == S_OK);
    SetErrorInfo(0, ei);
    ei->lpVtbl->Release(ei);
    cei->lpVtbl->Release(cei);
    ei = 0;
    CHECK("GetErrorInfo", GetErrorInfo(0, &ei) == S_OK && ei->lpVtbl->GetDescription(ei, &desc) == S_OK &&
                          !wcscmp(desc, L"it broke") && GetErrorInfo(0, &ei) == S_FALSE);
    SysFreeString(desc);

    git_tests();
    shortcut_tests();
    picture_tests();
    gdiplus_icon_tests();
    taskbar_tests();
    shell_dispatch_tests();
    jumplist_tests();
    CoUninitialize();
    printf("comtest: %d passed, %d failed\n", pass, fail);
    return fail != 0;
}
