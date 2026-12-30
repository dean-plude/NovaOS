/*
 * shelldisp.c — the Shell.Application class (CLSID_Shell: IShellDispatch
 * through IShellDispatch6) and the ShellWindows class (CLSID_ShellWindows:
 * IShellWindows), the shell's automation objects.  Programs create
 * Shell.Application to reach Explorer's open windows: ImageGlass does
 * when it starts (its EggShell library, to list a folder in the order
 * Explorer shows it) and stops if the class is not there.  NovaOS has no
 * Explorer windows, so the window list is empty: Count is 0, Item and
 * FindWindowSW find nothing (S_FALSE, as Windows answers for a window
 * that is not open).  ShellExecute goes to shell32's ShellExecuteW;
 * the other methods, which drive Explorer's own windows and dialogs,
 * answer E_NOTIMPL.  The objects are reached through their vtables; their
 * IDispatch has no type information, so late-bound callers get
 * DISP_E_UNKNOWNNAME.
 */

#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>

HINSTANCE WINAPI ShellExecuteW(HWND hwnd, LPCWSTR verb, LPCWSTR file, LPCWSTR params, LPCWSTR dir, INT show);

#define S_OK_          ((HRESULT)0)
#define S_FALSE_       ((HRESULT)1)
#define E_NOTIMPL_     ((HRESULT)0x80004001L)
#define E_POINTER_     ((HRESULT)0x80004003L)
#define E_FAIL_        ((HRESULT)0x80004005L)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_NOINTERFACE_ ((HRESULT)0x80004002L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define CLASS_E_NOAGGREGATION_ ((HRESULT)0x80040110L)
#define DISP_E_UNKNOWNNAME_    ((HRESULT)0x80020006L)
#define DISP_E_MEMBERNOTFOUND_ ((HRESULT)0x80020003L)

static const GUID IID_IUnknown_  = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_ICF_       = { 0x00000001, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IDispatch_ = { 0x00020400, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IEnumVARIANT_ = { 0x00020404, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IShellDispatch_[6] = {
    { 0xD8F015C0, 0xC278, 0x11CE, { 0xA4, 0x9E, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } },
    { 0xA4C6892C, 0x3BA9, 0x11D2, { 0x9D, 0xEA, 0x00, 0xC0, 0x4F, 0xB1, 0x61, 0x62 } },
    { 0x177160CA, 0xBB5A, 0x411C, { 0x84, 0x1D, 0xBD, 0x38, 0xFA, 0xCD, 0xEA, 0xA0 } },
    { 0xEFD84B2D, 0x4BCF, 0x4298, { 0xBE, 0x25, 0xEB, 0x54, 0x2A, 0x59, 0xFB, 0xDA } },
    { 0x866738B9, 0x6CF2, 0x4DE8, { 0x87, 0x67, 0xF7, 0x94, 0xEB, 0xE7, 0x4F, 0x4E } },
    { 0x286E6F1B, 0x7113, 0x4355, { 0x95, 0x62, 0x96, 0xB7, 0xE9, 0xD6, 0x4C, 0x54 } },
};
static const GUID IID_IShellWindows_ = { 0x85CB6900, 0x4D95, 0x11CF, { 0x96, 0x0C, 0x00, 0x80, 0xC7, 0xF4, 0xEE, 0x85 } };
static const GUID CLSID_Shell_ = { 0x13709620, 0xC279, 0x11CE, { 0xA4, 0x9E, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID CLSID_ShellWindows_ = { 0x9BA05972, 0xF6A8, 0x11CF, { 0xA4, 0x42, 0x00, 0xA0, 0xC9, 0x0A, 0x8F, 0x39 } };

static int same_guid(const GUID *a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0;
    return 1;
}

/* One object kind for all three: Shell.Application, ShellWindows and the
 * (empty) enumerator of the windows; @kind says which */
enum { K_SHELL, K_WINDOWS, K_ENUM };
typedef struct { void *vtbl; LONG refs; int kind; } Obj;

static HRESULT make(int kind, REFIID riid, void **ppv);

static HRESULT STDMETHODCALLTYPE o_qi(Obj *o, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER_;
    *ppv = 0;
    int ok = same_guid(riid, &IID_IUnknown_);
    if (o->kind == K_ENUM) ok |= same_guid(riid, &IID_IEnumVARIANT_);
    else ok |= same_guid(riid, &IID_IDispatch_);
    if (o->kind == K_SHELL)
        for (int i = 0; i < 6; i++) ok |= same_guid(riid, &IID_IShellDispatch_[i]);
    if (o->kind == K_WINDOWS) ok |= same_guid(riid, &IID_IShellWindows_);
    if (!ok) return E_NOINTERFACE_;
    InterlockedIncrement(&o->refs);
    *ppv = o;
    return S_OK_;
}
static ULONG STDMETHODCALLTYPE o_addref(Obj *o) { return (ULONG)InterlockedIncrement(&o->refs); }
static ULONG STDMETHODCALLTYPE o_release(Obj *o)
{
    LONG n = InterlockedDecrement(&o->refs);
    if (!n) HeapFree(GetProcessHeap(), 0, o);
    return (ULONG)n;
}

/* IDispatch: no type information */
static HRESULT STDMETHODCALLTYPE d_count(Obj *o, UINT *n) { (void)o; if (!n) return E_POINTER_; *n = 0; return S_OK_; }
static HRESULT STDMETHODCALLTYPE d_typeinfo(Obj *o, UINT i, LCID l, void **ti)
{
    (void)o; (void)i; (void)l;
    if (ti) *ti = 0;
    return E_NOTIMPL_;
}
static HRESULT STDMETHODCALLTYPE d_ids(Obj *o, REFIID riid, LPOLESTR *names, UINT n, LCID l, DISPID *ids)
{
    (void)o; (void)riid; (void)names; (void)l;
    for (UINT i = 0; ids && i < n; i++) ids[i] = -1;          /* DISPID_UNKNOWN */
    return DISP_E_UNKNOWNNAME_;
}
static HRESULT STDMETHODCALLTYPE d_invoke(Obj *o, DISPID id, REFIID riid, LCID l, WORD flags, DISPPARAMS *p,
                                          VARIANT *res, EXCEPINFO *ei, UINT *argerr)
{
    (void)o; (void)id; (void)riid; (void)l; (void)flags; (void)p; (void)res; (void)ei; (void)argerr;
    return DISP_E_MEMBERNOTFOUND_;
}

/* Methods that are not there: each takes its own arguments, since on x86
 * a method pops them itself (stdcall) */
static HRESULT STDMETHODCALLTYPE n0(Obj *o) { (void)o; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE n1(Obj *o, void *a) { (void)o; (void)a; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE n2(Obj *o, void *a, void *b) { (void)o; (void)a; (void)b; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE n3(Obj *o, void *a, void *b, void *c) { (void)o; (void)a; (void)b; (void)c; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE nv(Obj *o, VARIANT v) { (void)o; (void)v; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE nv1(Obj *o, VARIANT v, void **out) { (void)o; (void)v; if (out) *out = 0; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE nvb(Obj *o, VARIANT v, BSTR b) { (void)o; (void)v; (void)b; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE nbvp(Obj *o, BSTR b, VARIANT v, VARIANT *r) { (void)o; (void)b; (void)v; if (r) r->vt = VT_EMPTY; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE nl1(Obj *o, LONG a, void *b) { (void)o; (void)a; (void)b; return E_NOTIMPL_; }
/* BrowseForFolder(long Hwnd, BSTR Title, long Options, VARIANT RootFolder, Folder **) */
static HRESULT STDMETHODCALLTYPE s_browse(Obj *o, LONG w, BSTR t, LONG f, VARIANT root, void **out)
{
    (void)o; (void)w; (void)t; (void)f; (void)root;
    if (out) *out = 0;
    return E_NOTIMPL_;
}

/* get_Application / get_Parent: the object itself */
static HRESULT STDMETHODCALLTYPE s_self(Obj *o, void **out)
{
    if (!out) return E_POINTER_;
    InterlockedIncrement(&o->refs);
    *out = o;
    return S_OK_;
}
/* Windows(IDispatch **): the (empty) list of Explorer's windows */
static HRESULT STDMETHODCALLTYPE s_windows(Obj *o, void **out)
{
    (void)o;
    if (!out) return E_POINTER_;
    return make(K_WINDOWS, &IID_IDispatch_, out);
}

static const WCHAR *str_of(const VARIANT *v)
{
    if (!v) return 0;
    if (v->vt == VT_BSTR) return v->bstrVal;
    if (v->vt == (VT_BSTR | VT_BYREF) && v->pbstrVal) return *v->pbstrVal;
    if (v->vt == (VT_VARIANT | VT_BYREF)) return str_of(v->pvarVal);
    return 0;
}
static int int_of(const VARIANT *v, int dflt)
{
    if (!v) return dflt;
    switch (v->vt) {
    case VT_I2: return v->iVal;
    case VT_I4: return (int)v->lVal;
    case VT_INT: return v->intVal;
    case VT_UI1: return v->bVal;
    case VT_UI2: return v->uiVal;
    case VT_UI4: return (int)v->ulVal;
    case VT_VARIANT | VT_BYREF: return int_of(v->pvarVal, dflt);
    }
    return dflt;
}
/* ShellExecute(BSTR File, VARIANT vArgs, VARIANT vDir, VARIANT vOperation, VARIANT vShow) */
static HRESULT STDMETHODCALLTYPE s_execute(Obj *o, BSTR file, VARIANT args, VARIANT dir, VARIANT op, VARIANT show)
{
    (void)o;
    if (!file || !*file) return E_INVALIDARG_;
    const WCHAR *verb = str_of(&op);
    HINSTANCE r = ShellExecuteW(0, verb && *verb ? verb : 0, file, str_of(&args), str_of(&dir), int_of(&show, SW_SHOWNORMAL));
    return (INT_PTR)r > 32 ? S_OK_ : E_FAIL_;
}

/* IShellWindows: no windows */
static HRESULT STDMETHODCALLTYPE w_count(Obj *o, LONG *n) { (void)o; if (!n) return E_POINTER_; *n = 0; return S_OK_; }
static HRESULT STDMETHODCALLTYPE w_item(Obj *o, VARIANT index, void **out)
{
    (void)o; (void)index;
    if (!out) return E_POINTER_;
    *out = 0;
    return S_FALSE_;
}
static HRESULT STDMETHODCALLTYPE w_enum(Obj *o, void **out)
{
    (void)o;
    if (!out) return E_POINTER_;
    return make(K_ENUM, &IID_IEnumVARIANT_, out);
}
/* Register(IDispatch *, long hwnd, int swClass, long *cookie) */
static HRESULT STDMETHODCALLTYPE w_register(Obj *o, void *d, LONG h, int c, LONG *cookie)
{
    (void)o; (void)d; (void)h; (void)c;
    if (cookie) *cookie = 0;
    return E_NOTIMPL_;
}
/* RegisterPending(long tid, VARIANT *loc, VARIANT *root, int swClass, long *cookie) */
static HRESULT STDMETHODCALLTYPE w_pending(Obj *o, LONG t, VARIANT *l, VARIANT *r, int c, LONG *cookie)
{
    (void)o; (void)t; (void)l; (void)r; (void)c;
    if (cookie) *cookie = 0;
    return E_NOTIMPL_;
}
static HRESULT STDMETHODCALLTYPE w_revoke(Obj *o, LONG cookie) { (void)o; (void)cookie; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE w_onnav(Obj *o, LONG cookie, VARIANT *loc) { (void)o; (void)cookie; (void)loc; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE w_onact(Obj *o, LONG cookie, VARIANT_BOOL a) { (void)o; (void)cookie; (void)a; return E_NOTIMPL_; }
/* FindWindowSW(VARIANT *loc, VARIANT *root, int swClass, long *hwnd, int options, IDispatch **) */
static HRESULT STDMETHODCALLTYPE w_find(Obj *o, VARIANT *l, VARIANT *r, int c, LONG *hwnd, int opts, void **out)
{
    (void)o; (void)l; (void)r; (void)c; (void)opts;
    if (hwnd) *hwnd = 0;
    if (out) *out = 0;
    return S_FALSE_;
}
static HRESULT STDMETHODCALLTYPE w_created(Obj *o, LONG cookie, void *u) { (void)o; (void)cookie; (void)u; return E_NOTIMPL_; }
static HRESULT STDMETHODCALLTYPE w_attach(Obj *o, VARIANT_BOOL a) { (void)o; (void)a; return E_NOTIMPL_; }

/* IEnumVARIANT over no windows */
static HRESULT STDMETHODCALLTYPE e_next(Obj *o, ULONG n, VARIANT *v, ULONG *got) { (void)o; (void)n; (void)v; if (got) *got = 0; return S_FALSE_; }
static HRESULT STDMETHODCALLTYPE e_skip(Obj *o, ULONG n) { (void)o; return n ? S_FALSE_ : S_OK_; }
static HRESULT STDMETHODCALLTYPE e_reset(Obj *o) { (void)o; return S_OK_; }
static HRESULT STDMETHODCALLTYPE e_clone(Obj *o, void **out)
{
    (void)o;
    if (!out) return E_POINTER_;
    return make(K_ENUM, &IID_IEnumVARIANT_, out);
}

#define DISPATCH (void *)o_qi, (void *)o_addref, (void *)o_release, (void *)d_count, (void *)d_typeinfo, (void *)d_ids, (void *)d_invoke
static const void *const g_shell_vtbl[] = {
    DISPATCH,
    /* IShellDispatch */
    (void *)s_self, (void *)s_self,                      /* get_Application, get_Parent */
    (void *)nv1,                                         /* NameSpace(VARIANT, Folder **) */
    (void *)s_browse,                                    /* BrowseForFolder */
    (void *)s_windows,                                   /* Windows */
    (void *)nv, (void *)nv,                              /* Open, Explore */
    (void *)n0, (void *)n0, (void *)n0, (void *)n0,      /* MinimizeAll, UndoMinimizeALL, FileRun, CascadeWindows */
    (void *)n0, (void *)n0, (void *)n0, (void *)n0,      /* TileVertically, TileHorizontally, ShutdownWindows, Suspend */
    (void *)n0, (void *)n0, (void *)n0, (void *)n0,      /* EjectPC, SetTime, TrayProperties, Help */
    (void *)n0, (void *)n0, (void *)n0,                  /* FindFiles, FindComputer, RefreshMenu */
    (void *)n1,                                          /* ControlPanelItem(BSTR) */
    /* IShellDispatch2 */
    (void *)n3,                                          /* IsRestricted(BSTR, BSTR, long *) */
    (void *)s_execute,                                   /* ShellExecute */
    (void *)n3,                                          /* FindPrinter(BSTR, BSTR, BSTR) */
    (void *)n2,                                          /* GetSystemInformation(BSTR, VARIANT *) */
    (void *)nbvp, (void *)nbvp,                          /* ServiceStart, ServiceStop(BSTR, VARIANT, VARIANT *) */
    (void *)n2, (void *)n2,                              /* IsServiceRunning, CanStartStopService(BSTR, VARIANT *) */
    (void *)nbvp,                                        /* ShowBrowserBar(BSTR, VARIANT, VARIANT *) */
    /* IShellDispatch3 */
    (void *)nvb,                                         /* AddToRecent(VARIANT, BSTR) */
    /* IShellDispatch4 */
    (void *)n0, (void *)n0,                              /* WindowsSecurity, ToggleDesktop */
    (void *)n2,                                          /* ExplorerPolicy(BSTR, VARIANT *) */
    (void *)nl1,                                         /* GetSetting(long, VARIANT_BOOL *) */
    /* IShellDispatch5, IShellDispatch6 */
    (void *)n0, (void *)n0,                              /* WindowSwitcher, SearchCommand */
};
static const void *const g_windows_vtbl[] = {
    DISPATCH,
    (void *)w_count, (void *)w_item, (void *)w_enum, (void *)w_register, (void *)w_pending, (void *)w_revoke,
    (void *)w_onnav, (void *)w_onact, (void *)w_find, (void *)w_created, (void *)w_attach,
};
static const void *const g_enum_vtbl[] = {
    (void *)o_qi, (void *)o_addref, (void *)o_release, (void *)e_next, (void *)e_skip, (void *)e_reset, (void *)e_clone,
};
static const void *const *vtbl_of(int kind)
{
    return kind == K_SHELL ? g_shell_vtbl : kind == K_WINDOWS ? g_windows_vtbl : g_enum_vtbl;
}
static HRESULT make(int kind, REFIID riid, void **ppv)
{
    Obj *o = HeapAlloc(GetProcessHeap(), 0, sizeof(*o));
    if (!o) { *ppv = 0; return E_OUTOFMEMORY_; }
    o->vtbl = (void *)vtbl_of(kind);
    o->refs = 1;
    o->kind = kind;
    HRESULT hr = o_qi(o, riid, ppv);
    o_release(o);
    return hr;
}

/* The class factories */
typedef struct { void *vtbl; int kind; } Factory;
static HRESULT STDMETHODCALLTYPE cf_qi(Factory *f, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER_;
    if (same_guid(riid, &IID_IUnknown_) || same_guid(riid, &IID_ICF_)) { *ppv = f; return S_OK_; }
    *ppv = 0;
    return E_NOINTERFACE_;
}
static ULONG STDMETHODCALLTYPE cf_addref(Factory *f) { (void)f; return 2; }
static ULONG STDMETHODCALLTYPE cf_release(Factory *f) { (void)f; return 1; }
static HRESULT STDMETHODCALLTYPE cf_create(Factory *f, IUnknown *outer, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER_;
    *ppv = 0;
    if (outer) return CLASS_E_NOAGGREGATION_;
    return make(f->kind, riid, ppv);
}
static HRESULT STDMETHODCALLTYPE cf_lock(Factory *f, BOOL lock) { (void)f; (void)lock; return S_OK_; }
static void *const g_cf_vtbl[] = { (void *)cf_qi, (void *)cf_addref, (void *)cf_release, (void *)cf_create, (void *)cf_lock };
static Factory g_shell_cf = { (void *)g_cf_vtbl, K_SHELL }, g_windows_cf = { (void *)g_cf_vtbl, K_WINDOWS };

/* shlink.c's DllGetClassObject: 1 and *hr set if @clsid is one of these */
int shelldisp_class_object(REFCLSID clsid, REFIID riid, void **ppv, HRESULT *hr)
{
    if (same_guid(clsid, &CLSID_Shell_)) { *hr = cf_qi(&g_shell_cf, riid, ppv); return 1; }
    if (same_guid(clsid, &CLSID_ShellWindows_)) { *hr = cf_qi(&g_windows_cf, riid, ppv); return 1; }
    return 0;
}
