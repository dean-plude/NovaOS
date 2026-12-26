/*
 * git.c — the Global Interface Table (CLSID_StdGlobalInterfaceTable,
 * IGlobalInterfaceTable).
 *
 * A program hands an interface pointer to the table and gets a cookie
 * back; any thread of the process trades the cookie for the pointer.
 * Windows marshals the pointer into the table so that a thread in another
 * apartment gets a proxy.  Every interface pointer here can be used from
 * any thread of its own process (ole32.c), so the table keeps the pointer
 * itself, AddRef'd, and hands it back through QueryInterface.
 *
 * .NET 9's Windows Forms makes its clipboard and drag-and-drop data
 * objects agile through this table (AgileComPointer), so without it
 * Clipboard.SetDataObject throws REGDB_E_CLASSNOTREG (ShareX's "Clipboard
 * copy image failed").
 */

#define NOVA_BUILD_OLE32
#include "com_private.h"

static const CLSID CLSID_StdGlobalInterfaceTable_ =
    { 0x00000323, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const IID IID_IGlobalInterfaceTable_ =
    { 0x00000146, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

typedef struct IGit IGit;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IGit *, REFIID, void **);
    ULONG   (STDMETHODCALLTYPE *AddRef)(IGit *);
    ULONG   (STDMETHODCALLTYPE *Release)(IGit *);
    HRESULT (STDMETHODCALLTYPE *RegisterInterfaceInGlobal)(IGit *, IUnknown *, REFIID, DWORD *);
    HRESULT (STDMETHODCALLTYPE *RevokeInterfaceFromGlobal)(IGit *, DWORD);
    HRESULT (STDMETHODCALLTYPE *GetInterfaceFromGlobal)(IGit *, DWORD, REFIID, void **);
} IGitVtbl;
struct IGit { const IGitVtbl *lpVtbl; };

typedef struct Entry {
    struct Entry *next;
    DWORD cookie;
    IUnknown *unk;
} Entry;

static SRWLOCK g_git_lock = SRWLOCK_INIT;
static Entry *g_entries;
static DWORD g_next_cookie = 0x100;   /* (never 0: callers keep 0 for "none") */

static HRESULT STDMETHODCALLTYPE git_qi(IGit *This, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IGlobalInterfaceTable_)) {
        *ppv = This;
        return S_OK;
    }
    *ppv = 0;
    return E_NOINTERFACE;
}
/* one table for the process, never freed (as on Windows) */
static ULONG STDMETHODCALLTYPE git_addref(IGit *This) { (void)This; return 2; }
static ULONG STDMETHODCALLTYPE git_release(IGit *This) { (void)This; return 1; }

static HRESULT STDMETHODCALLTYPE git_register(IGit *This, IUnknown *unk, REFIID riid, DWORD *cookie)
{
    (void)This;
    if (!cookie) return E_INVALIDARG;
    *cookie = 0;
    if (!unk || !riid) return E_INVALIDARG;
    IUnknown *p = 0;                      /* the object as @riid, as Windows marshals it */
    HRESULT hr = unk->lpVtbl->QueryInterface(unk, riid, (void **)&p);
    if (FAILED(hr)) return hr;
    Entry *e = HeapAlloc(GetProcessHeap(), 0, sizeof *e);
    if (!e) { p->lpVtbl->Release(p); return E_OUTOFMEMORY; }
    e->unk = p;
    AcquireSRWLockExclusive(&g_git_lock);
    e->cookie = g_next_cookie++;
    if (!g_next_cookie) g_next_cookie = 0x100;
    e->next = g_entries;
    g_entries = e;
    ReleaseSRWLockExclusive(&g_git_lock);
    *cookie = e->cookie;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE git_revoke(IGit *This, DWORD cookie)
{
    (void)This;
    AcquireSRWLockExclusive(&g_git_lock);
    Entry **pe = &g_entries, *e = 0;
    for (; *pe; pe = &(*pe)->next)
        if ((*pe)->cookie == cookie) { e = *pe; *pe = e->next; break; }
    ReleaseSRWLockExclusive(&g_git_lock);
    if (!e) return E_INVALIDARG;
    e->unk->lpVtbl->Release(e->unk);      /* (outside the lock: it may revoke others) */
    HeapFree(GetProcessHeap(), 0, e);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE git_get(IGit *This, DWORD cookie, REFIID riid, void **ppv)
{
    (void)This;
    if (!ppv) return E_INVALIDARG;
    *ppv = 0;
    IUnknown *p = 0;
    AcquireSRWLockShared(&g_git_lock);
    for (Entry *e = g_entries; e; e = e->next)
        if (e->cookie == cookie) { p = e->unk; p->lpVtbl->AddRef(p); break; }
    ReleaseSRWLockShared(&g_git_lock);
    if (!p) return E_INVALIDARG;
    HRESULT hr = p->lpVtbl->QueryInterface(p, riid, ppv);
    p->lpVtbl->Release(p);
    return hr;
}

static const IGitVtbl g_git_vtbl = { git_qi, git_addref, git_release, git_register, git_revoke, git_get };
static IGit g_git = { &g_git_vtbl };

static HRESULT STDMETHODCALLTYPE gcf_qi(IClassFactory *This, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IClassFactory)) { *ppv = This; return S_OK; }
    *ppv = 0;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE gcf_addref(IClassFactory *This) { (void)This; return 2; }
static ULONG STDMETHODCALLTYPE gcf_release(IClassFactory *This) { (void)This; return 1; }
static HRESULT STDMETHODCALLTYPE gcf_create(IClassFactory *This, IUnknown *outer, REFIID riid, void **ppv)
{
    (void)This;
    if (!ppv) return E_POINTER;
    *ppv = 0;
    if (outer) return CLASS_E_NOAGGREGATION;
    return git_qi(&g_git, riid, ppv);
}
static HRESULT STDMETHODCALLTYPE gcf_lock(IClassFactory *This, BOOL lock) { (void)This; (void)lock; return S_OK; }
static const IClassFactoryVtbl g_gcf_vtbl = { gcf_qi, gcf_addref, gcf_release, gcf_create, gcf_lock };
static IClassFactory g_gcf = { &g_gcf_vtbl };

HRESULT ole_builtin_class_object(REFCLSID clsid, REFIID riid, void **ppv)
{
    if (!IsEqualCLSID(clsid, &CLSID_StdGlobalInterfaceTable_)) return REGDB_E_CLASSNOTREG;
    return gcf_qi(&g_gcf, riid, ppv);
}
