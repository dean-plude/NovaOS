/*
 * taskbar.c — the TaskbarList class (CLSID_TaskbarList: ITaskbarList,
 * ITaskbarList2, ITaskbarList3, ITaskbarList4), which programs use to put
 * a progress bar, an overlay icon or thumbnail buttons on their taskbar
 * button.  The dock shows the progress bar (SetProgressValue and
 * SetProgressState: a copy, an upload, a download), the overlay icon, and
 * the thumbnail buttons in the window's menu; every other call
 * succeeds and changes nothing, since what matters there is that the
 * class is there (ShareX shows an error box after each capture without
 * it).  On Windows the class lives in ExplorerFrame.dll.
 */

#define NOVA_BUILD_SHELL32
#include <windows.h>
#include <objbase.h>

#define S_OK_          ((HRESULT)0)
#define E_INVALIDARG_  ((HRESULT)0x80070057L)
#define E_NOINTERFACE_ ((HRESULT)0x80004002L)
#define E_OUTOFMEMORY_ ((HRESULT)0x8007000EL)
#define CLASS_E_NOAGGREGATION_ ((HRESULT)0x80040110L)

static const GUID IID_IUnknown_      = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_ICF_           = { 0x00000001, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_ITaskbarList_  = { 0x56FDF342, 0xFD6D, 0x11D0, { 0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90 } };
static const GUID IID_ITaskbarList2_ = { 0x602D4995, 0xB13A, 0x429B, { 0xA6, 0x6E, 0x19, 0x35, 0xE4, 0x4F, 0x43, 0x17 } };
static const GUID IID_ITaskbarList3_ = { 0xEA1AFB91, 0x9E28, 0x4B86, { 0x90, 0xE9, 0x9E, 0x9F, 0x8A, 0x5E, 0xEF, 0xAF } };
static const GUID IID_ITaskbarList4_ = { 0xC43DC798, 0x95D1, 0x4BEA, { 0x90, 0x30, 0xBB, 0x99, 0xE2, 0x98, 0x3A, 0x1A } };

static int same_guid(const GUID *a, const GUID *b)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (int i = 0; i < 16; i++) if (x[i] != y[i]) return 0;
    return 1;
}

typedef struct { void *vtbl; LONG refs; } TaskbarList;

static HRESULT STDMETHODCALLTYPE tb_qi(TaskbarList *t, REFIID riid, void **ppv)
{
    if (!ppv) return E_INVALIDARG_;
    if (same_guid(riid, &IID_IUnknown_) || same_guid(riid, &IID_ITaskbarList_) || same_guid(riid, &IID_ITaskbarList2_) ||
        same_guid(riid, &IID_ITaskbarList3_) || same_guid(riid, &IID_ITaskbarList4_)) {
        InterlockedIncrement(&t->refs);
        *ppv = t;
        return S_OK_;
    }
    *ppv = 0;
    return E_NOINTERFACE_;
}
static ULONG STDMETHODCALLTYPE tb_addref(TaskbarList *t) { return (ULONG)InterlockedIncrement(&t->refs); }
static ULONG STDMETHODCALLTYPE tb_release(TaskbarList *t)
{
    LONG n = InterlockedDecrement(&t->refs);
    if (!n) HeapFree(GetProcessHeap(), 0, t);
    return (ULONG)n;
}
/* every other method: S_OK.  Each takes its own arguments, since on x86
 * a method pops them itself (stdcall): one for all would leave the
 * caller's stack off by the difference (VLC's video window crashed so) */
static HRESULT STDMETHODCALLTYPE tb_ok0(TaskbarList *t) { (void)t; return S_OK_; }
static HRESULT STDMETHODCALLTYPE tb_ok1(TaskbarList *t, ULONG_PTR a) { (void)t; (void)a; return S_OK_; }
static HRESULT STDMETHODCALLTYPE tb_ok2(TaskbarList *t, ULONG_PTR a, ULONG_PTR b) { (void)t; (void)a; (void)b; return S_OK_; }
static HRESULT STDMETHODCALLTYPE tb_ok3(TaskbarList *t, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c) { (void)t; (void)a; (void)b; (void)c; return S_OK_; }
/* user32: the bar on a window's dock button (what 1: the state, 2: the
 * value in tenths of a percent) */
__declspec(dllimport) DWORD WINAPI NovaTaskbarProgress(HWND h, DWORD what, DWORD state, DWORD permille);
/* user32: the overlay icon on a window's dock button (NULL: none) */
__declspec(dllimport) BOOL WINAPI NovaTaskbarOverlay(HWND h, HICON icon);

static HRESULT STDMETHODCALLTYPE tb_progress(TaskbarList *t, HWND w, ULONGLONG done, ULONGLONG total)
{
    (void)t;
    if (done > total) done = total;
    while (total > 0x3FFFFF) { total >>= 1; done >>= 1; }   /* (done * 1000 in 32 bits) */
    DWORD pm = total ? ((DWORD)done * 1000 + (DWORD)total / 2) / (DWORD)total : 0;
    NovaTaskbarProgress(w, 2, 0, pm);
    return S_OK_;
}
/* TBPF_NOPROGRESS 0, INDETERMINATE 1, NORMAL 2, ERROR 4, PAUSED 8 */
static HRESULT STDMETHODCALLTYPE tb_state(TaskbarList *t, HWND w, ULONG_PTR flags)
{
    (void)t;
    NovaTaskbarProgress(w, 1, (DWORD)flags, 0);
    return S_OK_;
}

/* SetOverlayIcon: a small icon over the window's dock icon, at its bottom
 * right (the description is for screen readers, which NovaOS has not) */
static HRESULT STDMETHODCALLTYPE tb_overlay(TaskbarList *t, HWND w, HICON icon, LPCWSTR desc)
{
    (void)t; (void)desc;
    NovaTaskbarOverlay(w, icon);
    return S_OK_;
}

/* user32: the kernel's CTL_THUMB on a window's top-level window */
__declspec(dllimport) DWORD WINAPI NovaTaskbarThumbs(HWND h, DWORD arg, const void *in);

/* ThumbBarAddButtons and ThumbBarUpdateButtons: the buttons under the
 * taskbar button's thumbnail on Windows (a player's Previous, Play,
 * Next), listed in the window's dock menu; a click on one sends the
 * window WM_COMMAND with THBN_CLICKED, as on Windows.  Their pictures
 * are not shown */
typedef struct { DWORD mask; UINT id; UINT bitmap; HICON icon; WCHAR tip[260]; DWORD flags; } ThumbButton;
typedef struct { DWORD id, mask, flags, reserved; WCHAR tip[64]; } ThumbKernelIn;
#define THUMB_MAX 7
static HRESULT thumbs(HWND w, UINT count, const ThumbButton *b, DWORD op)
{
    if (!w || !IsWindow(w)) return S_OK_;                      /* (no button to put them on) */
    if (!b || !count || count > THUMB_MAX) return E_INVALIDARG_;
    ThumbKernelIn in[THUMB_MAX];
    for (UINT i = 0; i < count; i++) {
        in[i].id = b[i].id;
        in[i].mask = b[i].mask;
        in[i].flags = b[i].mask & 8 ? b[i].flags : 0;           /* THB_FLAGS */
        in[i].reserved = 0;
        int k = 0;
        if (b[i].mask & 4)                                      /* THB_TOOLTIP */
            for (; k < 63 && b[i].tip[k]; k++) in[i].tip[k] = b[i].tip[k];
        in[i].tip[k] = 0;
    }
    NovaTaskbarThumbs(w, op | count << 8, in);
    return S_OK_;
}
static HRESULT STDMETHODCALLTYPE tb_thumbadd(TaskbarList *t, HWND w, UINT count, const ThumbButton *b)
{
    (void)t;
    return thumbs(w, count, b, 0);
}
static HRESULT STDMETHODCALLTYPE tb_thumbupdate(TaskbarList *t, HWND w, UINT count, const ThumbButton *b)
{
    (void)t;
    return thumbs(w, count, b, 1);
}

static void *const g_tb_vtbl[] = {
    tb_qi, tb_addref, tb_release,
    tb_ok0, tb_ok1, tb_ok1, tb_ok1, tb_ok1,             /* HrInit, AddTab, DeleteTab, ActivateTab, SetActiveAlt */
    tb_ok2,                                             /* MarkFullscreenWindow */
    tb_progress, tb_state, tb_ok2, tb_ok1, tb_ok2, tb_ok3, /* SetProgressValue/State, RegisterTab, UnregisterTab, SetTabOrder, SetTabActive */
    tb_thumbadd, tb_thumbupdate, tb_ok2,                /* ThumbBarAddButtons, ThumbBarUpdateButtons, ThumbBarSetImageList */
    tb_overlay, tb_ok2, tb_ok2,                         /* SetOverlayIcon, SetThumbnailTooltip, SetThumbnailClip */
    tb_ok2,                                             /* SetTabProperties */
};

static HRESULT STDMETHODCALLTYPE cf_qi(void *t, REFIID riid, void **ppv)
{
    if (!ppv) return E_INVALIDARG_;
    if (same_guid(riid, &IID_IUnknown_) || same_guid(riid, &IID_ICF_)) { *ppv = t; return S_OK_; }
    *ppv = 0;
    return E_NOINTERFACE_;
}
static ULONG STDMETHODCALLTYPE cf_addref(void *t)  { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE cf_release(void *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE cf_create(void *t, IUnknown *outer, REFIID riid, void **ppv)
{
    (void)t;
    if (!ppv) return E_INVALIDARG_;
    *ppv = 0;
    if (outer) return CLASS_E_NOAGGREGATION_;
    TaskbarList *tb = HeapAlloc(GetProcessHeap(), 0, sizeof(*tb));
    if (!tb) return E_OUTOFMEMORY_;
    tb->vtbl = (void *)g_tb_vtbl;
    tb->refs = 1;
    HRESULT hr = tb_qi(tb, riid, ppv);
    tb_release(tb);
    return hr;
}
static HRESULT STDMETHODCALLTYPE cf_lock(void *t, BOOL lock) { (void)t; (void)lock; return S_OK_; }
static void *const g_cf_vtbl[] = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static struct { void *vtbl; } g_tb_factory = { (void *)g_cf_vtbl };

HRESULT taskbar_class_object(REFIID riid, void **ppv) { return cf_qi(&g_tb_factory, riid, ppv); }
