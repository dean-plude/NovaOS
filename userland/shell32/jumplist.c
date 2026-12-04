/*
 * jumplist.c — jump lists: the DestinationList class
 * (ICustomDestinationList), the EnumerableObjectCollection class
 * (IObjectCollection, IObjectArray) that programs fill with shortcuts for
 * it, and ApplicationDestinations and ApplicationDocumentLists.
 *
 * A program builds its jump list at start (WPF's JumpList, the Windows API
 * Code Pack, Qt's QWinJumpList, Electron's app.setUserTasks, Chromium):
 * BeginList, AppendCategory, AddUserTasks, CommitList.  WPF programs that
 * declare a JumpList stopped at start without the class ("Class not
 * registered").  The tasks (shortcuts: a program and its arguments, the
 * title as System.Title) go to the kernel at CommitList, and the dock's
 * menu for the program's windows lists them and runs the one picked.
 * Categories of recent or frequent files are accepted and not shown.
 */

#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <winternl.h>
#include <objbase.h>

#define S_OK_          ((HRESULT)0)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_NOINTERFACE_ ((HRESULT)0x80004002L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define E_POINTER_     ((HRESULT)0x80004003L)
#define CLASS_E_NOAGGREGATION_ ((HRESULT)0x80040110L)

#define CTL_JUMP   42                    /* the kernel's (kernel/um/um_gui.c) */
#define JUMP_TASKS 8

static const GUID IID_IUnknown_     = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_ICF_          = { 0x00000001, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IShellLinkW_  = { 0x000214F9, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IPropertyStore_ = { 0x886D8EEB, 0x8CF2, 0x4446, { 0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99 } };
static const GUID IID_IObjectArray_ = { 0x92CA9DCD, 0x5622, 0x4BBA, { 0xA8, 0x05, 0x5E, 0x9F, 0x54, 0x1B, 0xD8, 0xC9 } };
static const GUID IID_IObjectCollection_ = { 0x5632B1A4, 0xE38A, 0x400A, { 0x92, 0x8A, 0xD4, 0xCD, 0x63, 0x23, 0x02, 0x95 } };
static const GUID IID_ICustomDestinationList_ = { 0x6332DEBF, 0x87B5, 0x4670, { 0x90, 0xC0, 0x5E, 0x57, 0xB4, 0x08, 0xA4, 0x9E } };
static const GUID IID_IApplicationDestinations_ = { 0x12337D35, 0x94C6, 0x48A0, { 0xBC, 0xE7, 0x6A, 0x9C, 0x69, 0xD4, 0xD6, 0x00 } };
static const GUID IID_IApplicationDocumentLists_ = { 0x3C594F9F, 0x9F30, 0x47A1, { 0x97, 0x9A, 0xC9, 0xE8, 0x3D, 0x3D, 0x0A, 0x06 } };
/* System.Title, and System.AppUserModel.IsDestListSeparator */
static const struct { GUID fmtid; DWORD pid; } PKEY_Title_ = { { 0xF29F85E0, 0x4FF9, 0x1068, { 0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9 } }, 2 };
static const struct { GUID fmtid; DWORD pid; } PKEY_Separator_ = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 6 };

static int same_guid(const GUID *a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0;
    return 1;
}

typedef HRESULT (STDMETHODCALLTYPE *QiFn)(void *, REFIID, void **);
typedef ULONG (STDMETHODCALLTYPE *RelFn)(void *);
#define VT(o) (*(void ***)(o))
static HRESULT com_qi(void *o, REFIID riid, void **ppv) { return ((QiFn)VT(o)[0])(o, riid, ppv); }
static ULONG com_addref(void *o) { return ((RelFn)VT(o)[1])(o); }
static ULONG com_release(void *o) { return ((RelFn)VT(o)[2])(o); }

/* -----------------------------------------------------------------------
 * EnumerableObjectCollection: an array of objects
 * ----------------------------------------------------------------------- */
typedef struct {
    void *vtbl;
    volatile LONG refs;
    UINT n, cap;
    IUnknown **items;
} Coll;

static HRESULT STDMETHODCALLTYPE co_qi(Coll *c, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER_;
    if (same_guid(riid, &IID_IUnknown_) || same_guid(riid, &IID_IObjectArray_) || same_guid(riid, &IID_IObjectCollection_)) {
        InterlockedIncrement(&c->refs);
        *ppv = c;
        return S_OK_;
    }
    *ppv = 0;
    return E_NOINTERFACE_;
}
static ULONG STDMETHODCALLTYPE co_addref(Coll *c) { return (ULONG)InterlockedIncrement(&c->refs); }
static HRESULT STDMETHODCALLTYPE co_clear(Coll *c)
{
    for (UINT i = 0; i < c->n; i++) com_release(c->items[i]);
    c->n = 0;
    return S_OK_;
}
static ULONG STDMETHODCALLTYPE co_release(Coll *c)
{
    LONG n = InterlockedDecrement(&c->refs);
    if (!n) {
        co_clear(c);
        if (c->items) HeapFree(GetProcessHeap(), 0, c->items);
        HeapFree(GetProcessHeap(), 0, c);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE co_getcount(Coll *c, UINT *n)
{
    if (!n) return E_POINTER_;
    *n = c->n;
    return S_OK_;
}
static HRESULT STDMETHODCALLTYPE co_getat(Coll *c, UINT i, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER_;
    *ppv = 0;
    if (i >= c->n) return E_INVALIDARG_;
    return com_qi(c->items[i], riid, ppv);
}
static HRESULT STDMETHODCALLTYPE co_add(Coll *c, IUnknown *o)
{
    if (!o) return E_INVALIDARG_;
    if (c->n == c->cap) {
        UINT cap = c->cap ? c->cap * 2 : 8;
        IUnknown **a = c->items ? HeapReAlloc(GetProcessHeap(), 0, c->items, cap * sizeof(*a))
                                : HeapAlloc(GetProcessHeap(), 0, cap * sizeof(*a));
        if (!a) return E_OUTOFMEMORY_;
        c->items = a;
        c->cap = cap;
    }
    com_addref(o);
    c->items[c->n++] = o;
    return S_OK_;
}
static HRESULT STDMETHODCALLTYPE co_addfrom(Coll *c, void *arr)
{
    if (!arr) return E_INVALIDARG_;
    typedef HRESULT (STDMETHODCALLTYPE *CountFn)(void *, UINT *);
    typedef HRESULT (STDMETHODCALLTYPE *AtFn)(void *, UINT, REFIID, void **);
    UINT n = 0;
    HRESULT hr = ((CountFn)VT(arr)[3])(arr, &n);
    for (UINT i = 0; hr == S_OK_ && i < n; i++) {
        IUnknown *o = 0;
        hr = ((AtFn)VT(arr)[4])(arr, i, &IID_IUnknown_, (void **)&o);
        if (hr == S_OK_) { hr = co_add(c, o); com_release(o); }
    }
    return hr;
}
static HRESULT STDMETHODCALLTYPE co_removeat(Coll *c, UINT i)
{
    if (i >= c->n) return E_INVALIDARG_;
    com_release(c->items[i]);
    for (UINT k = i + 1; k < c->n; k++) c->items[k - 1] = c->items[k];
    c->n--;
    return S_OK_;
}
static void *const g_coll_vtbl[] = {
    co_qi, co_addref, co_release, co_getcount, co_getat, co_add, co_addfrom, co_removeat, co_clear,
};

static HRESULT coll_create(REFIID riid, void **ppv)
{
    Coll *c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c));
    if (!c) return E_OUTOFMEMORY_;
    c->vtbl = (void *)g_coll_vtbl;
    c->refs = 1;
    HRESULT hr = co_qi(c, riid, ppv);
    co_release(c);
    return hr;
}

/* -----------------------------------------------------------------------
 * DestinationList (ICustomDestinationList)
 * ----------------------------------------------------------------------- */
typedef struct {
    WCHAR title[48];
    WCHAR path[260];
    WCHAR args[256];
} JumpTask;
typedef struct {
    UINT32 count, reserved[3];
    JumpTask t[JUMP_TASKS];
} JumpList;

typedef struct {
    void *vtbl;
    volatile LONG refs;
    JumpList *tasks;                    /* AddUserTasks since BeginList */
} DestList;

static HRESULT STDMETHODCALLTYPE dl_qi(DestList *d, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER_;
    if (same_guid(riid, &IID_IUnknown_) || same_guid(riid, &IID_ICustomDestinationList_)) {
        InterlockedIncrement(&d->refs);
        *ppv = d;
        return S_OK_;
    }
    *ppv = 0;
    return E_NOINTERFACE_;
}
static ULONG STDMETHODCALLTYPE dl_addref(DestList *d) { return (ULONG)InterlockedIncrement(&d->refs); }
static ULONG STDMETHODCALLTYPE dl_release(DestList *d)
{
    LONG n = InterlockedDecrement(&d->refs);
    if (!n) {
        if (d->tasks) HeapFree(GetProcessHeap(), 0, d->tasks);
        HeapFree(GetProcessHeap(), 0, d);
    }
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE dl_setappid(DestList *d, LPCWSTR id) { (void)d; (void)id; return S_OK_; }
static HRESULT STDMETHODCALLTYPE dl_beginlist(DestList *d, UINT *min_slots, REFIID riid, void **ppv)
{
    if (!min_slots || !ppv) return E_POINTER_;
    *min_slots = 10;                    /* (Windows' default) */
    if (d->tasks) d->tasks->count = 0;
    return coll_create(riid, ppv);      /* nothing the user took off the list */
}
static HRESULT STDMETHODCALLTYPE dl_appendcategory(DestList *d, LPCWSTR name, void *arr)
{
    (void)d; (void)name;
    return arr ? S_OK_ : E_INVALIDARG_;
}
static HRESULT STDMETHODCALLTYPE dl_appendknown(DestList *d, int category) { (void)d; (void)category; return S_OK_; }

static void wcopy(WCHAR *to, int cap, const WCHAR *from)
{
    int i = 0;
    for (; from && from[i] && i < cap - 1; i++) to[i] = from[i];
    to[i] = 0;
}

/* a shortcut's System.Title (or whether it is a separator, -1) */
static int link_title(void *link, WCHAR *out, int cap)
{
    out[0] = 0;
    void *ps = 0;
    if (com_qi(link, &IID_IPropertyStore_, &ps) != S_OK_ || !ps) return 0;
    typedef struct { WORD vt, r1, r2, r3; void *p; void *p2; } PropVar;
    typedef HRESULT (STDMETHODCALLTYPE *GetValueFn)(void *, const void *, PropVar *);
    PropVar v;
    int sep = 0;
    if (((GetValueFn)VT(ps)[5])(ps, &PKEY_Separator_, &v) == S_OK_ && v.vt == 11 /* VT_BOOL */)
        sep = (SHORT)(ULONG_PTR)v.p != 0;
    if (((GetValueFn)VT(ps)[5])(ps, &PKEY_Title_, &v) == S_OK_) {
        if (v.vt == 31 /* VT_LPWSTR */ && v.p) { wcopy(out, cap, v.p); LocalFree(v.p); }   /* (CoTaskMemFree) */
        else if (v.vt == 8 /* VT_BSTR */ && v.p) wcopy(out, cap, v.p);
    }
    com_release(ps);
    return sep ? -1 : 1;
}

static HRESULT STDMETHODCALLTYPE dl_addusertasks(DestList *d, void *arr)
{
    if (!arr) return E_INVALIDARG_;
    if (!d->tasks && !(d->tasks = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(JumpList)))) return E_OUTOFMEMORY_;
    typedef HRESULT (STDMETHODCALLTYPE *CountFn)(void *, UINT *);
    typedef HRESULT (STDMETHODCALLTYPE *AtFn)(void *, UINT, REFIID, void **);
    typedef HRESULT (STDMETHODCALLTYPE *GetPathFn)(void *, LPWSTR, int, void *, DWORD);
    typedef HRESULT (STDMETHODCALLTYPE *GetStrFn)(void *, LPWSTR, int);
    UINT n = 0;
    if (((CountFn)VT(arr)[3])(arr, &n) != S_OK_) return E_INVALIDARG_;
    for (UINT i = 0; i < n && d->tasks->count < JUMP_TASKS; i++) {
        void *link = 0;
        if (((AtFn)VT(arr)[4])(arr, i, &IID_IShellLinkW_, &link) != S_OK_ || !link) continue;   /* (a shell item: a file) */
        JumpTask *t = &d->tasks->t[d->tasks->count];
        if (link_title(link, t->title, 48) >= 0 &&
            ((GetPathFn)VT(link)[3])(link, t->path, 260, 0, 0) == S_OK_ && t->path[0]) {
            if (((GetStrFn)VT(link)[10])(link, t->args, 256) != S_OK_) t->args[0] = 0;
            if (!t->title[0] && ((GetStrFn)VT(link)[6])(link, t->title, 48) != S_OK_) t->title[0] = 0;   /* its description */
            d->tasks->count++;
        }
        com_release(link);
    }
    return S_OK_;
}
static HRESULT STDMETHODCALLTYPE dl_commitlist(DestList *d)
{
    static const JumpList none;
    NtNovaGuiCtl(0, CTL_JUMP, 0, (PVOID)(d->tasks ? d->tasks : &none));
    if (d->tasks) d->tasks->count = 0;
    return S_OK_;
}
static HRESULT STDMETHODCALLTYPE dl_getremoved(DestList *d, REFIID riid, void **ppv)
{
    (void)d;
    if (!ppv) return E_POINTER_;
    return coll_create(riid, ppv);
}
static HRESULT STDMETHODCALLTYPE dl_deletelist(DestList *d, LPCWSTR id)
{
    (void)d; (void)id;
    static const JumpList none;
    NtNovaGuiCtl(0, CTL_JUMP, 0, (PVOID)&none);
    return S_OK_;
}
static HRESULT STDMETHODCALLTYPE dl_abortlist(DestList *d)
{
    if (d->tasks) d->tasks->count = 0;
    return S_OK_;
}
static void *const g_dl_vtbl[] = {
    dl_qi, dl_addref, dl_release, dl_setappid, dl_beginlist, dl_appendcategory, dl_appendknown,
    dl_addusertasks, dl_commitlist, dl_getremoved, dl_deletelist, dl_abortlist,
};

/* -----------------------------------------------------------------------
 * ApplicationDestinations (taking items off the lists) and
 * ApplicationDocumentLists (reading the recent and frequent ones): the
 * lists are empty
 * ----------------------------------------------------------------------- */
typedef struct { void *vtbl; volatile LONG refs; int docs; } AppDest;
static HRESULT STDMETHODCALLTYPE ad_qi(AppDest *a, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER_;
    if (same_guid(riid, &IID_IUnknown_) ||
        same_guid(riid, a->docs ? &IID_IApplicationDocumentLists_ : &IID_IApplicationDestinations_)) {
        InterlockedIncrement(&a->refs);
        *ppv = a;
        return S_OK_;
    }
    *ppv = 0;
    return E_NOINTERFACE_;
}
static ULONG STDMETHODCALLTYPE ad_addref(AppDest *a) { return (ULONG)InterlockedIncrement(&a->refs); }
static ULONG STDMETHODCALLTYPE ad_release(AppDest *a)
{
    LONG n = InterlockedDecrement(&a->refs);
    if (!n) HeapFree(GetProcessHeap(), 0, a);
    return (ULONG)n;
}
static HRESULT STDMETHODCALLTYPE ad_ok1(AppDest *a, void *x) { (void)a; (void)x; return S_OK_; }
static HRESULT STDMETHODCALLTYPE ad_ok0(AppDest *a) { (void)a; return S_OK_; }
static HRESULT STDMETHODCALLTYPE ad_getlist(AppDest *a, int type, UINT count, REFIID riid, void **ppv)
{
    (void)a; (void)type; (void)count;
    if (!ppv) return E_POINTER_;
    return coll_create(riid, ppv);
}
static void *const g_ad_vtbl[] = { ad_qi, ad_addref, ad_release, ad_ok1, ad_ok1, ad_ok0 };   /* SetAppID, RemoveDestination, RemoveAllDestinations */
static void *const g_adl_vtbl[] = { ad_qi, ad_addref, ad_release, ad_ok1, ad_getlist };     /* SetAppID, GetList */

/* -----------------------------------------------------------------------
 * The class factories
 * ----------------------------------------------------------------------- */
enum { K_DESTLIST, K_COLLECTION, K_APPDEST, K_APPDOCS };
typedef struct { void *vtbl; int kind; } Factory;

static HRESULT STDMETHODCALLTYPE cf_qi(Factory *t, REFIID riid, void **ppv)
{
    if (!ppv) return E_INVALIDARG_;
    if (same_guid(riid, &IID_IUnknown_) || same_guid(riid, &IID_ICF_)) { *ppv = t; return S_OK_; }
    *ppv = 0;
    return E_NOINTERFACE_;
}
static ULONG STDMETHODCALLTYPE cf_addref(Factory *t)  { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE cf_release(Factory *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE cf_create(Factory *t, IUnknown *outer, REFIID riid, void **ppv)
{
    if (!ppv) return E_INVALIDARG_;
    *ppv = 0;
    if (outer) return CLASS_E_NOAGGREGATION_;
    if (t->kind == K_COLLECTION) return coll_create(riid, ppv);
    if (t->kind == K_DESTLIST) {
        DestList *d = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*d));
        if (!d) return E_OUTOFMEMORY_;
        d->vtbl = (void *)g_dl_vtbl;
        d->refs = 1;
        HRESULT hr = dl_qi(d, riid, ppv);
        dl_release(d);
        return hr;
    }
    AppDest *a = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*a));
    if (!a) return E_OUTOFMEMORY_;
    a->docs = t->kind == K_APPDOCS;
    a->vtbl = (void *)(a->docs ? g_adl_vtbl : g_ad_vtbl);
    a->refs = 1;
    HRESULT hr = ad_qi(a, riid, ppv);
    ad_release(a);
    return hr;
}
static HRESULT STDMETHODCALLTYPE cf_lock(Factory *t, BOOL lock) { (void)t; (void)lock; return S_OK_; }
static void *const g_cf_vtbl[] = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static Factory g_factories[] = {
    { (void *)g_cf_vtbl, K_DESTLIST }, { (void *)g_cf_vtbl, K_COLLECTION },
    { (void *)g_cf_vtbl, K_APPDEST }, { (void *)g_cf_vtbl, K_APPDOCS },
};

static const GUID CLSID_DestinationList_ = { 0x77F10CF0, 0x3DB5, 0x4966, { 0xB5, 0x20, 0xB7, 0xC5, 0x4F, 0xD3, 0x5E, 0xD6 } };
static const GUID CLSID_EnumerableObjectCollection_ = { 0x2D3468C1, 0x36A7, 0x43B6, { 0xAC, 0x24, 0xD3, 0xF0, 0x2F, 0xD9, 0x60, 0x7A } };
static const GUID CLSID_ApplicationDestinations_ = { 0x86C14003, 0x4D6B, 0x4EF3, { 0xA7, 0xB4, 0x05, 0x06, 0x66, 0x3B, 0x2E, 0x68 } };
static const GUID CLSID_ApplicationDocumentLists_ = { 0x86BEC222, 0x30F2, 0x47E0, { 0x9F, 0x25, 0x60, 0xD1, 0x1C, 0xD7, 0x5C, 0x28 } };

/* shlink.c's DllGetClassObject: 1 and *ppv set if @clsid is one of these */
int jumplist_class_object(REFCLSID clsid, REFIID riid, void **ppv, HRESULT *hr)
{
    const GUID *ids[] = { &CLSID_DestinationList_, &CLSID_EnumerableObjectCollection_,
                          &CLSID_ApplicationDestinations_, &CLSID_ApplicationDocumentLists_ };
    for (int i = 0; i < 4; i++)
        if (same_guid(clsid, ids[i])) { *hr = cf_qi(&g_factories[i], riid, ppv); return 1; }
    return 0;
}
