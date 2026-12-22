/*
 * toast.c — Windows.UI.Notifications' toasts: ToastNotificationManager,
 * ToastNotification and ToastNotifier, the notifications desktop programs
 * and UWP apps pop up over the corner of the screen (a download finished,
 * a message came in, a build failed).
 *
 * A program makes a ToastNotification from an XmlDocument (its own, or
 * ToastNotificationManager.GetTemplateContent's for one of the eight
 * legacy templates), gets a ToastNotifier (CreateToastNotifier, with or
 * without an application id) and calls Show.  Here the toast shows as the
 * desktop's balloon over the tray: its first <text> in bold, the rest
 * below it, a line each, with the program's own icon (its first icon
 * resource) when it has one.  A click on it raises Activated, whose
 * ToastActivatedEventArgs carry the <toast> element's launch attribute;
 * its close button raises Dismissed with UserCanceled, its time running
 * out (6 seconds, as the desktop's balloons) Dismissed with TimedOut, and
 * Hide Dismissed with ApplicationHidden.  A toast with no <text> fails
 * (Failed, E_INVALIDARG).  One toast shows at a time: the others wait
 * their turn, in the order shown.
 *
 * Each process has one toast window, a hidden window on a thread of its
 * own made with the first toast: user32 keeps a toast's balloon as an
 * entry of that window's (NovaTrayIcon with mask 64, which the desktop
 * never shows in the tray) and sends it the desktop's NIN_BALLOON*
 * messages, so the toasts' events are raised on that thread, as Windows
 * raises them on a thread of its own; but a handler that is not agile,
 * added on a thread in a single-threaded apartment, is called on that
 * thread, as COM would marshal the call there (see ev_add).
 *
 * Not here yet: the Action Center (SuppressPopup only keeps a toast from
 * showing; ToastNotificationHistory is not given), scheduled toasts
 * (AddToSchedule and RemoveFromSchedule give E_NOTIMPL), expiration
 * (ExpirationTime is kept but nothing expires), buttons, inputs, images
 * and audio in the content, and the application id, which is taken and
 * not shown.
 *
 * twinapi.appcore.dll's DllGetActivationFactory hands the class names to
 * toast_factory; the registry's ActivatableClassId keys
 * (kernel/um/um_registry.c) name that DLL.
 */
#include <windows.h>
#include <objbase.h>
#include <roapi.h>

static const GUID IID_IUnknown_t       = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_IInspectable_t   = { 0xAF86E2E0, 0xB12D, 0x4C6A, { 0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90 } };
static const GUID IID_IAgileObject_t   = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } };
static const GUID IID_IActivationFactory_t = { 0x00000035, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
/* Windows.UI.Notifications (Windows.winmd) */
static const GUID IID_IToastNotificationManagerStatics_ = { 0x50AC103F, 0xD235, 0x4598, { 0xBB, 0xEF, 0x98, 0xFE, 0x4D, 0x1A, 0x3A, 0xD4 } };
static const GUID IID_IToastNotificationFactory_ = { 0x04124B20, 0x82C6, 0x4229, { 0xB1, 0x09, 0xFD, 0x9E, 0xD4, 0x66, 0x2B, 0x53 } };
static const GUID IID_IToastNotification_ = { 0x997E2675, 0x059E, 0x4E60, { 0x8B, 0x06, 0x17, 0x60, 0x91, 0x7C, 0x8B, 0x80 } };
static const GUID IID_IToastNotification2_ = { 0x9DFB9FD1, 0x143A, 0x490E, { 0x90, 0xBF, 0xB9, 0xFB, 0xA7, 0x13, 0x2D, 0xE7 } };
static const GUID IID_IToastNotifier_ = { 0x75927B93, 0x03F3, 0x41EC, { 0x91, 0xD3, 0x6E, 0x5B, 0xAC, 0x1B, 0x38, 0xE7 } };
static const GUID IID_IToastActivatedEventArgs_ = { 0xE3BF92F3, 0xC197, 0x436F, { 0x82, 0x65, 0x06, 0x25, 0x82, 0x4F, 0x8D, 0xAC } };
static const GUID IID_IToastDismissedEventArgs_ = { 0x3F89D935, 0xD9CB, 0x4538, { 0xA0, 0xF0, 0xFF, 0xE7, 0x65, 0x99, 0x38, 0xF8 } };
static const GUID IID_IToastFailedEventArgs_ = { 0x35176862, 0xCFD4, 0x44F8, { 0xAD, 0x64, 0xF5, 0x00, 0xFD, 0x89, 0x6C, 0x3B } };
/* Windows.Data.Xml.Dom (msxml6.dll) */
static const GUID IID_IXmlDocument_t   = { 0xF7F3A506, 0x1E87, 0x42D6, { 0xBC, 0xFB, 0xB8, 0xC8, 0x09, 0xFA, 0x54, 0x94 } };
static const GUID IID_IXmlDocumentIO_t = { 0x6CD0E74E, 0xEE65, 0x4489, { 0x9E, 0xBF, 0xCA, 0x43, 0xE8, 0x7B, 0xA6, 0x37 } };
static const GUID IID_IXmlNodeSerializer_t = { 0x5CC5B382, 0xE6DD, 0x4991, { 0xAB, 0xEF, 0x06, 0xD8, 0xD2, 0xE7, 0xBD, 0x0C } };

/* user32's notification-area entries (misc.c's NovaTrayIcon; mask 64: a toast) */
typedef struct { DWORD mask; UINT msg; HICON icon; LPCWSTR tip; DWORD hidden; UINT version;
                 LPCWSTR info_title, info; DWORD info_flags; } NovaTrayIn;
__declspec(dllimport) BOOL WINAPI NovaTrayIcon(HWND h, DWORD op, UINT id, const NovaTrayIn *in);
typedef BOOL (CALLBACK *EnumNamesFn)(HMODULE, LPCWSTR, LPWSTR, LONG_PTR);
__declspec(dllimport) BOOL WINAPI EnumResourceNamesW(HMODULE m, LPCWSTR type, EnumNamesFn fn, LONG_PTR lp);

#define NIN_BALLOONSHOW_      0x0402
#define NIN_BALLOONHIDE_      0x0403    /* (a toast's close button) */
#define NIN_BALLOONTIMEOUT_   0x0404
#define NIN_BALLOONUSERCLICK_ 0x0405
#define WM_TOAST_SHOW (WM_APP + 1)      /* lParam: the Toast (a reference that comes with it) */
#define WM_TOAST_HIDE (WM_APP + 2)
#define WM_TOAST_TRAY (WM_APP + 3)      /* user32's callback message for the toast's entry */
enum { UserCanceled = 0, ApplicationHidden = 1, TimedOut = 2 };
enum { T_NEW, T_WAITING, T_SHOWN, T_DONE };

typedef HRESULT (STDMETHODCALLTYPE *QiFn)(void *, REFIID, void **);
typedef ULONG (STDMETHODCALLTYPE *RefFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *InvokeFn)(void *, void *, void *);
typedef HRESULT (STDMETHODCALLTYPE *HstrFn)(void *, HSTRING *);
typedef HRESULT (STDMETHODCALLTYPE *LoadXmlFn)(void *, HSTRING);
#define SLOT(o, i) ((*(void *const *const *)(o))[i])
static void obj_addref(void *o) { if (o) ((RefFn)SLOT(o, 1))(o); }
static void obj_release(void *o) { if (o) ((RefFn)SLOT(o, 2))(o); }
static HRESULT obj_qi(void *o, REFIID iid, void **out) { return ((QiFn)SLOT(o, 0))(o, iid, out); }

static void *zalloc(SIZE_T n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void zfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static BOOL is_base(REFIID iid)
{
    return IsEqualGUID(iid, &IID_IUnknown_t) || IsEqualGUID(iid, &IID_IInspectable_t) || IsEqualGUID(iid, &IID_IAgileObject_t);
}
static HRESULT STDMETHODCALLTYPE no_iids(void *o, ULONG *n, GUID **iids) { (void)o; if (!n || !iids) return E_POINTER; *n = 0; *iids = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE base_trust(void *o, int *t) { (void)o; if (!t) return E_POINTER; *t = 0; return S_OK; }
static ULONG STDMETHODCALLTYPE static_ref(void *o) { (void)o; return 2; }
static HRESULT named(const WCHAR *s, HSTRING *out)
{
    UINT32 n = 0;
    while (s[n]) n++;
    return WindowsCreateString(s, n, out);
}

/* ---- event handler lists ------------------------------------------------
 * A handler (TypedEventHandler<S, A>) is a delegate: Invoke(sender, args)
 * is the slot after IUnknown's three.  As on Windows, a handler that is not
 * agile (no IAgileObject: WRL's Callback<> without FtmBase, as Firefox and
 * Thunderbird make theirs) and was added on a thread in a single-threaded
 * apartment is called on that thread, through its message queue (a hidden
 * window of this DLL's made there when it was added), not on the toast
 * window's: such programs take it for granted (Thunderbird's new-mail
 * toast calls JavaScript from its Dismissed handler, which crashes on any
 * other thread). */
typedef struct { INT64 token; void *handler; HWND relay; } Sub;
typedef struct { Sub *subs; UINT32 n, cap; } Event;
static SRWLOCK g_ev_lock = SRWLOCK_INIT;
static INT64 g_next_token;

#define WM_EV_INVOKE (WM_APP + 1)       /* lParam: a Call (its references come with it) */
typedef struct { void *handler, *sender, *args; } Call;
static LRESULT CALLBACK relay_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m != WM_EV_INVOKE) return DefWindowProcW(w, m, wp, lp);
    Call *c = (Call *)lp;
    ((InvokeFn)SLOT(c->handler, 3))(c->handler, c->sender, c->args);
    obj_release(c->handler);
    obj_release(c->sender);
    obj_release(c->args);
    HeapFree(GetProcessHeap(), 0, c);
    return 0;
}
static DWORD g_relay_tls = TLS_OUT_OF_INDEXES;
static INIT_ONCE g_relay_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK relay_init(PINIT_ONCE o, void *p, void **c)
{
    (void)o; (void)p; (void)c;
    WNDCLASSW wc;
    __builtin_memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = relay_proc;
    wc.hInstance = GetModuleHandleW(L"twinapi.appcore.dll");
    wc.lpszClassName = L"NovaWinRtEventRelay";
    RegisterClassW(&wc);
    g_relay_tls = TlsAlloc();
    return TRUE;
}
/* Where @h's calls go: this thread's relay window when @h is not agile and
 * this thread is in a single-threaded apartment, else 0 (any thread) */
static HWND relay_for(void *h)
{
    void *agile = 0;
    if (SUCCEEDED(obj_qi(h, &IID_IAgileObject_t, &agile))) { obj_release(agile); return 0; }
    APTTYPE type;
    APTTYPEQUALIFIER q;
    if (FAILED(CoGetApartmentType(&type, &q)) || (type != APTTYPE_STA && type != APTTYPE_MAINSTA)) return 0;
    InitOnceExecuteOnce(&g_relay_once, relay_init, 0, 0);
    if (g_relay_tls == TLS_OUT_OF_INDEXES) return 0;
    HWND w = TlsGetValue(g_relay_tls);
    if (!w) {
        w = CreateWindowExW(0, L"NovaWinRtEventRelay", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, 0,
                            GetModuleHandleW(L"twinapi.appcore.dll"), 0);
        if (w) TlsSetValue(g_relay_tls, w);
    }
    return w;
}

static HRESULT ev_add(Event *e, void *h, EventRegistrationToken *tok)
{
    if (!h || !tok) return E_INVALIDARG;
    HWND relay = relay_for(h);
    AcquireSRWLockExclusive(&g_ev_lock);
    if (e->n == e->cap) {
        UINT32 cap = e->cap ? e->cap * 2 : 4;
        Sub *s = e->subs ? HeapReAlloc(GetProcessHeap(), 0, e->subs, cap * sizeof *s) : HeapAlloc(GetProcessHeap(), 0, cap * sizeof *s);
        if (!s) { ReleaseSRWLockExclusive(&g_ev_lock); return E_OUTOFMEMORY; }
        e->subs = s;
        e->cap = cap;
    }
    obj_addref(h);
    tok->value = ++g_next_token;
    e->subs[e->n].token = tok->value;
    e->subs[e->n].relay = relay;
    e->subs[e->n++].handler = h;
    ReleaseSRWLockExclusive(&g_ev_lock);
    return S_OK;
}
static HRESULT ev_remove(Event *e, EventRegistrationToken tok)
{
    void *h = 0;
    AcquireSRWLockExclusive(&g_ev_lock);
    for (UINT32 i = 0; i < e->n; i++)
        if (e->subs[i].token == tok.value) {
            h = e->subs[i].handler;
            e->subs[i] = e->subs[--e->n];
            break;
        }
    ReleaseSRWLockExclusive(&g_ev_lock);
    if (h) obj_release(h);
    return S_OK;                        /* (an unknown token is not an error on Windows) */
}
/* Calls each handler with (@sender, @args), from a copy of the list, as
 * handlers may add or remove handlers meanwhile; one that must be called on
 * its own thread is posted there (relay_for) */
static void ev_fire(Event *e, void *sender, void *args)
{
    Sub local[16], *hs = local;
    AcquireSRWLockShared(&g_ev_lock);
    UINT32 n = e->n;
    if (n > 16) hs = HeapAlloc(GetProcessHeap(), 0, n * sizeof *hs);
    if (!hs) n = 0;
    for (UINT32 i = 0; i < n; i++) { hs[i] = e->subs[i]; obj_addref(hs[i].handler); }
    ReleaseSRWLockShared(&g_ev_lock);
    for (UINT32 i = 0; i < n; i++) {
        if (hs[i].relay && GetWindowThreadProcessId(hs[i].relay, 0) != GetCurrentThreadId()) {
            Call *c = HeapAlloc(GetProcessHeap(), 0, sizeof *c);
            if (c) {
                c->handler = hs[i].handler;     /* (its reference goes with it) */
                c->sender = sender;
                c->args = args;
                obj_addref(sender);
                obj_addref(args);
                if (PostMessageW(hs[i].relay, WM_EV_INVOKE, 0, (LPARAM)c)) continue;
                obj_release(sender);
                obj_release(args);
                HeapFree(GetProcessHeap(), 0, c);
            }
            obj_release(hs[i].handler);         /* (its thread is gone, or no memory: not called) */
            continue;
        }
        ((InvokeFn)SLOT(hs[i].handler, 3))(hs[i].handler, sender, args);
        obj_release(hs[i].handler);
    }
    if (hs != local && hs) HeapFree(GetProcessHeap(), 0, hs);
}
static void ev_clear(Event *e)
{
    for (UINT32 i = 0; i < e->n; i++) obj_release(e->subs[i].handler);
    zfree(e->subs);
    e->subs = 0;
    e->n = e->cap = 0;
}

/* ---- event arguments: ToastActivatedEventArgs, ToastDismissedEventArgs,
 * ToastFailedEventArgs ----------------------------------------------------- */
typedef struct {
    const void *const *vt;
    LONG refs;
    int kind;                           /* 0 activated, 1 dismissed, 2 failed */
    HSTRING arguments;
    INT32 value;                        /* the reason, or the error code */
} Args;
static HRESULT STDMETHODCALLTYPE args_qi(Args *a, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    const GUID *mine = a->kind == 0 ? &IID_IToastActivatedEventArgs_ : a->kind == 1 ? &IID_IToastDismissedEventArgs_ : &IID_IToastFailedEventArgs_;
    if (!is_base(iid) && !IsEqualGUID(iid, mine)) { *out = 0; return E_NOINTERFACE; }
    InterlockedIncrement(&a->refs);
    *out = a;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE args_addref(Args *a) { return (ULONG)InterlockedIncrement(&a->refs); }
static ULONG STDMETHODCALLTYPE args_release(Args *a)
{
    LONG r = InterlockedDecrement(&a->refs);
    if (!r) {
        if (a->arguments) WindowsDeleteString(a->arguments);
        zfree(a);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE args_name(Args *a, HSTRING *n)
{
    return named(a->kind == 0 ? L"Windows.UI.Notifications.ToastActivatedEventArgs" :
                 a->kind == 1 ? L"Windows.UI.Notifications.ToastDismissedEventArgs" : L"Windows.UI.Notifications.ToastFailedEventArgs", n);
}
/* (get_Arguments, get_Reason and get_ErrorCode: the one getter of each) */
static HRESULT STDMETHODCALLTYPE args_get(Args *a, void *out)
{
    if (!out) return E_POINTER;
    if (a->kind == 0) return WindowsDuplicateString(a->arguments, (HSTRING *)out);
    *(INT32 *)out = a->value;
    return S_OK;
}
static const void *const args_vt[] = { (void *)args_qi, (void *)args_addref, (void *)args_release, (void *)no_iids,
                                       (void *)args_name, (void *)base_trust, (void *)args_get };
static Args *new_args(int kind, HSTRING arguments, INT32 value)
{
    Args *a = zalloc(sizeof *a);
    if (!a) return 0;
    a->vt = args_vt;
    a->refs = 1;
    a->kind = kind;
    a->value = value;
    if (arguments) WindowsDuplicateString(arguments, &a->arguments);
    return a;
}

/* ---- ToastNotification ---------------------------------------------------- */
typedef struct Toast {
    const void *const *vt;              /* IToastNotification */
    const void *const *vt2;             /* IToastNotification2 */
    LONG refs;
    void *content;                      /* IXmlDocument */
    void *expiration;                   /* IReference<DateTime> (kept, not used) */
    HSTRING tag, group;
    BYTE suppress;
    Event dismissed, activated, failed;
    /* (the toast window's thread's alone) */
    int state;
    UINT id;                            /* its entry on the toast window, while shown */
    HSTRING launch;
    struct Toast *next;                 /* (waiting its turn) */
} Toast;
#define TOAST_OF_2(p) ((Toast *)((char *)(p) - offsetof(Toast, vt2)))

static HRESULT STDMETHODCALLTYPE toast_qi(Toast *t, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (is_base(iid) || IsEqualGUID(iid, &IID_IToastNotification_)) *out = &t->vt;
    else if (IsEqualGUID(iid, &IID_IToastNotification2_)) *out = &t->vt2;
    else { *out = 0; return E_NOINTERFACE; }
    InterlockedIncrement(&t->refs);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE toast_addref(Toast *t) { return (ULONG)InterlockedIncrement(&t->refs); }
static ULONG STDMETHODCALLTYPE toast_release(Toast *t)
{
    LONG r = InterlockedDecrement(&t->refs);
    if (!r) {
        obj_release(t->content);
        obj_release(t->expiration);
        if (t->tag) WindowsDeleteString(t->tag);
        if (t->group) WindowsDeleteString(t->group);
        if (t->launch) WindowsDeleteString(t->launch);
        ev_clear(&t->dismissed);
        ev_clear(&t->activated);
        ev_clear(&t->failed);
        zfree(t);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE toast_name(Toast *t, HSTRING *n) { (void)t; return named(L"Windows.UI.Notifications.ToastNotification", n); }
static HRESULT STDMETHODCALLTYPE toast_content(Toast *t, void **out)
{
    if (!out) return E_POINTER;
    obj_addref(t->content);
    *out = t->content;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE toast_put_expiration(Toast *t, void *v)
{
    obj_addref(v);
    void *old = InterlockedExchangePointer(&t->expiration, v);
    obj_release(old);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE toast_get_expiration(Toast *t, void **out)
{
    if (!out) return E_POINTER;
    obj_addref(t->expiration);
    *out = t->expiration;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE toast_add_dismissed(Toast *t, void *h, EventRegistrationToken *k) { return ev_add(&t->dismissed, h, k); }
static HRESULT STDMETHODCALLTYPE toast_remove_dismissed(Toast *t, EventRegistrationToken k) { return ev_remove(&t->dismissed, k); }
static HRESULT STDMETHODCALLTYPE toast_add_activated(Toast *t, void *h, EventRegistrationToken *k) { return ev_add(&t->activated, h, k); }
static HRESULT STDMETHODCALLTYPE toast_remove_activated(Toast *t, EventRegistrationToken k) { return ev_remove(&t->activated, k); }
static HRESULT STDMETHODCALLTYPE toast_add_failed(Toast *t, void *h, EventRegistrationToken *k) { return ev_add(&t->failed, h, k); }
static HRESULT STDMETHODCALLTYPE toast_remove_failed(Toast *t, EventRegistrationToken k) { return ev_remove(&t->failed, k); }
static const void *const toast_vt[] = { (void *)toast_qi, (void *)toast_addref, (void *)toast_release, (void *)no_iids,
                                        (void *)toast_name, (void *)base_trust, (void *)toast_content,
                                        (void *)toast_put_expiration, (void *)toast_get_expiration,
                                        (void *)toast_add_dismissed, (void *)toast_remove_dismissed,
                                        (void *)toast_add_activated, (void *)toast_remove_activated,
                                        (void *)toast_add_failed, (void *)toast_remove_failed };

/* IToastNotification2: Tag, Group, SuppressPopup */
static SRWLOCK g_str_lock = SRWLOCK_INIT;
static HRESULT put_str(HSTRING *field, HSTRING v)
{
    HSTRING copy = 0;
    HRESULT hr = v ? WindowsDuplicateString(v, &copy) : S_OK;
    if (FAILED(hr)) return hr;
    AcquireSRWLockExclusive(&g_str_lock);
    HSTRING old = *field;
    *field = copy;
    ReleaseSRWLockExclusive(&g_str_lock);
    if (old) WindowsDeleteString(old);
    return S_OK;
}
static HRESULT get_str(HSTRING *field, HSTRING *out)
{
    if (!out) return E_POINTER;
    AcquireSRWLockShared(&g_str_lock);
    HRESULT hr = WindowsDuplicateString(*field, out);
    ReleaseSRWLockShared(&g_str_lock);
    return hr;
}
static HRESULT STDMETHODCALLTYPE t2_qi(void *p, REFIID iid, void **out) { return toast_qi(TOAST_OF_2(p), iid, out); }
static ULONG STDMETHODCALLTYPE t2_addref(void *p) { return toast_addref(TOAST_OF_2(p)); }
static ULONG STDMETHODCALLTYPE t2_release(void *p) { return toast_release(TOAST_OF_2(p)); }
static HRESULT STDMETHODCALLTYPE t2_name(void *p, HSTRING *n) { return toast_name(TOAST_OF_2(p), n); }
static HRESULT STDMETHODCALLTYPE t2_put_tag(void *p, HSTRING v) { return put_str(&TOAST_OF_2(p)->tag, v); }
static HRESULT STDMETHODCALLTYPE t2_get_tag(void *p, HSTRING *v) { return get_str(&TOAST_OF_2(p)->tag, v); }
static HRESULT STDMETHODCALLTYPE t2_put_group(void *p, HSTRING v) { return put_str(&TOAST_OF_2(p)->group, v); }
static HRESULT STDMETHODCALLTYPE t2_get_group(void *p, HSTRING *v) { return get_str(&TOAST_OF_2(p)->group, v); }
static HRESULT STDMETHODCALLTYPE t2_put_suppress(void *p, BYTE v) { TOAST_OF_2(p)->suppress = v ? 1 : 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE t2_get_suppress(void *p, BYTE *v) { if (!v) return E_POINTER; *v = TOAST_OF_2(p)->suppress; return S_OK; }
static const void *const toast2_vt[] = { (void *)t2_qi, (void *)t2_addref, (void *)t2_release, (void *)no_iids,
                                         (void *)t2_name, (void *)base_trust, (void *)t2_put_tag, (void *)t2_get_tag,
                                         (void *)t2_put_group, (void *)t2_get_group, (void *)t2_put_suppress,
                                         (void *)t2_get_suppress };

/* ---- the toast's content --------------------------------------------------
 * The document's XML (IXmlNodeSerializer.GetXml) read for what the balloon
 * shows: each <text> element's text (character references, entities and
 * CDATA sections read; tags inside it dropped) and the <toast> element's
 * launch attribute */
typedef struct { WCHAR title[64], body[256]; HSTRING launch; int texts; } Shown;

static BOOL is_space(WCHAR c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
/* @s at an element named @name ("<name" then a space, '>' or '/') */
static BOOL at_tag(const WCHAR *s, const WCHAR *name)
{
    if (*s++ != '<') return FALSE;
    while (*name) if (*s++ != *name++) return FALSE;
    return is_space(*s) || *s == '>' || *s == '/';
}
/* the character the entity or character reference at @s (after its '&')
 * stands for, and how far it reaches (0: not one) */
static int entity(const WCHAR *s, UINT32 *ch)
{
    static const struct { const WCHAR *name; WCHAR c; } names[] = {
        { L"lt;", '<' }, { L"gt;", '>' }, { L"amp;", '&' }, { L"quot;", '"' }, { L"apos;", '\'' } };
    for (int i = 0; i < 5; i++) {
        int n = 0;
        while (names[i].name[n] && s[n] == names[i].name[n]) n++;
        if (!names[i].name[n]) { *ch = names[i].c; return n; }
    }
    if (*s != '#') return 0;
    UINT32 v = 0;
    int n = 1, hex = s[1] == 'x' || s[1] == 'X';
    if (hex) n++;
    int start = n;
    for (;; n++) {
        WCHAR c = s[n];
        int d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) break;
        v = v * (hex ? 16 : 10) + (UINT32)d;
        if (v > 0x10FFFF) return 0;
    }
    if (n == start || s[n] != ';') return 0;
    *ch = v;
    return n + 1;
}
/* adds @ch to @out (@at of @cap, kept 0-ended) */
static void put_ch(WCHAR *out, int *at, int cap, UINT32 ch)
{
    if (ch >= 0x10000) {
        if (*at + 2 >= cap) return;
        ch -= 0x10000;
        out[(*at)++] = (WCHAR)(0xD800 + (ch >> 10));
        out[(*at)++] = (WCHAR)(0xDC00 + (ch & 0x3FF));
    } else if (*at + 1 < cap) {
        out[(*at)++] = (WCHAR)ch;
    }
    out[*at] = 0;
}
/* The text from @s up to @end ("</text>" or '"' ...), entities read and
 * tags dropped, into @out; returns where it stopped */
static const WCHAR *read_text(const WCHAR *s, const WCHAR *end, WCHAR *out, int cap)
{
    int at = 0, endn = 0;
    while (end[endn]) endn++;
    out[0] = 0;
    while (*s) {
        int k = 0;
        while (k < endn && s[k] == end[k]) k++;
        if (k == endn) return s + endn;
        if (s[0] == '<' && s[1] == '!' && s[2] == '[' && s[3] == 'C' && s[4] == 'D' && s[5] == 'A' && s[6] == 'T' && s[7] == 'A' && s[8] == '[') {
            for (s += 9; *s && !(s[0] == ']' && s[1] == ']' && s[2] == '>'); s++) put_ch(out, &at, cap, *s);
            if (*s) s += 3;
            continue;
        }
        if (*s == '<' && end[0] == '<') {                   /* (a tag inside: dropped) */
            while (*s && *s != '>') s++;
            if (*s) s++;
            continue;
        }
        UINT32 ch;
        int n;
        if (*s == '&' && (n = entity(s + 1, &ch)) > 0) { put_ch(out, &at, cap, ch); s += 1 + n; continue; }
        put_ch(out, &at, cap, *s++);
    }
    return s;
}
static void trim(WCHAR *s)
{
    int n = 0, b = 0;
    while (s[n]) n++;
    while (n > 0 && is_space(s[n - 1])) n--;
    while (b < n && is_space(s[b])) b++;
    for (int i = 0; i < n - b; i++) s[i] = s[b + i];
    s[n - b] = 0;
    for (int i = 0; s[i]; i++) if (s[i] == '\r' || s[i] == '\n' || s[i] == '\t') s[i] = ' ';
}
static void read_content(const WCHAR *xml, Shown *sh)
{
    for (const WCHAR *s = xml; *s; s++) {
        if (at_tag(s, L"toast") && !sh->launch) {
            const WCHAR *e = s;
            while (*e && *e != '>') {
                if (is_space(e[0]) && e[1] == 'l' && e[2] == 'a' && e[3] == 'u' && e[4] == 'n' && e[5] == 'c' && e[6] == 'h') {
                    const WCHAR *v = e + 7;
                    while (is_space(*v)) v++;
                    if (*v == '=') {
                        v++;
                        while (is_space(*v)) v++;
                        if (*v == '"' || *v == '\'') {
                            WCHAR q[2] = { *v, 0 }, buf[1024];
                            read_text(v + 1, q, buf, 1024);
                            UINT32 n = 0;
                            while (buf[n]) n++;
                            WindowsCreateString(buf, n, &sh->launch);
                            break;
                        }
                    }
                }
                e++;
            }
            continue;
        }
        if (!at_tag(s, L"text")) continue;
        const WCHAR *e = s;
        while (*e && *e != '>') e++;
        if (!*e) break;
        WCHAR buf[256];
        if (e[-1] == '/') buf[0] = 0;                       /* (<text/>) */
        else s = read_text(e + 1, L"</text>", buf, 256) - 1;
        trim(buf);
        if (!buf[0]) continue;
        if (!sh->texts++) {
            lstrcpynW(sh->title, buf, 64);
        } else {
            int at = 0;
            while (sh->body[at]) at++;
            if (at) put_ch(sh->body, &at, 256, '\n');
            for (int i = 0; buf[i]; i++) put_ch(sh->body, &at, 256, buf[i]);
        }
        if (!*s) break;
    }
    if (sh->texts == 1) {                               /* (one line: shown alone, as the balloon's text) */
        lstrcpynW(sh->body, sh->title, 256);
        sh->title[0] = 0;
    }
}

/* ---- the toast window: its own thread, one toast shown at a time ---------- */
static HWND g_win;
static INIT_ONCE g_win_once = INIT_ONCE_STATIC_INIT;
static Toast *g_current, *g_first, *g_last;            /* (the window's thread's alone) */
static UINT g_next_id;
static HICON g_icon;

static BOOL CALLBACK first_icon(HMODULE m, LPCWSTR type, LPWSTR name, LONG_PTR out)
{
    (void)type;
    *(HICON *)out = LoadImageW(m, name, IMAGE_ICON, 32, 32, 0);
    return *(HICON *)out == 0;                          /* (on to the next if it would not load) */
}

static void fire_dismissed(Toast *t, int reason)
{
    Args *a = new_args(1, 0, reason);
    if (a) { ev_fire(&t->dismissed, &t->vt, a); args_release(a); }
}
static void fire_failed(Toast *t, HRESULT hr)
{
    Args *a = new_args(2, 0, hr);
    if (a) { ev_fire(&t->failed, &t->vt, a); args_release(a); }
}

/* the next toast waiting shows */
static void show_next(void)
{
    while (!g_current && g_first) {
        Toast *t = g_first;
        g_first = t->next;
        if (!g_first) g_last = 0;
        t->next = 0;
        Shown sh;
        __builtin_memset(&sh, 0, sizeof sh);
        void *ser = 0;
        HSTRING xml = 0;
        HRESULT hr = t->content ? obj_qi(t->content, &IID_IXmlNodeSerializer_t, &ser) : E_INVALIDARG;
        if (SUCCEEDED(hr)) hr = ((HstrFn)SLOT(ser, 6))(ser, &xml);
        obj_release(ser);
        if (SUCCEEDED(hr)) {
            UINT32 n;
            const WCHAR *raw = WindowsGetStringRawBuffer(xml, &n);
            WCHAR *copy = zalloc(((SIZE_T)n + 1) * sizeof(WCHAR));
            if (copy) {
                __builtin_memcpy(copy, raw, (SIZE_T)n * sizeof(WCHAR));
                read_content(copy, &sh);
                zfree(copy);
            } else {
                hr = E_OUTOFMEMORY;
            }
            WindowsDeleteString(xml);
        }
        if (SUCCEEDED(hr) && !sh.texts) hr = E_INVALIDARG;
        NovaTrayIn in;
        __builtin_memset(&in, 0, sizeof in);
        in.mask = 1 | 2 | 16 | 32 | 64;
        in.msg = WM_TOAST_TRAY;
        in.icon = g_icon;
        in.version = 4;
        in.info_title = sh.title;
        in.info = sh.body;
        in.info_flags = g_icon ? 4 /* NIIF_USER: the icon */ : 0;
        UINT id = ++g_next_id;
        if (SUCCEEDED(hr) && !NovaTrayIcon(g_win, 0, id, &in)) hr = E_FAIL;
        if (FAILED(hr)) {
            if (sh.launch) WindowsDeleteString(sh.launch);
            t->state = T_DONE;
            fire_failed(t, hr);
            toast_release(t);
            continue;
        }
        t->id = id;
        t->launch = sh.launch;
        t->state = T_SHOWN;
        g_current = t;
    }
}
/* the toast shown goes: its entry with it, then its event */
static void finish(Toast *t, int how)               /* how: -1 activated, else the dismissal's reason */
{
    NovaTrayIcon(g_win, 2, t->id, 0);
    t->state = T_DONE;
    g_current = 0;
    if (how < 0) {
        Args *a = new_args(0, t->launch, 0);
        if (a) { ev_fire(&t->activated, &t->vt, a); args_release(a); }
    } else {
        fire_dismissed(t, how);
    }
    toast_release(t);                                   /* (the reference that came with WM_TOAST_SHOW) */
    show_next();
}

static LRESULT CALLBACK toast_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_TOAST_SHOW) {
        Toast *t = (Toast *)lp;
        if (t->state != T_NEW) { toast_release(t); return 0; }   /* (shown once) */
        t->state = T_WAITING;
        if (g_last) g_last->next = t; else g_first = t;
        g_last = t;
        show_next();
        return 0;
    }
    if (msg == WM_TOAST_HIDE) {
        Toast *t = (Toast *)lp;
        if (t == g_current) {
            finish(t, ApplicationHidden);
        } else if (t->state == T_WAITING) {
            Toast **pp = &g_first, *prev = 0;
            while (*pp && *pp != t) { prev = *pp; pp = &(*pp)->next; }
            if (*pp) {
                *pp = t->next;
                if (g_last == t) g_last = prev;
                t->next = 0;
                t->state = T_DONE;
                fire_dismissed(t, ApplicationHidden);
                toast_release(t);                       /* (its WM_TOAST_SHOW reference) */
            }
        }
        toast_release(t);                               /* (the one that came with WM_TOAST_HIDE) */
        return 0;
    }
    if (msg == WM_TOAST_TRAY) {
        UINT ev = LOWORD(lp), id = HIWORD(lp);
        Toast *t = g_current;
        if (!t || t->id != id) return 0;
        if (ev == NIN_BALLOONUSERCLICK_) finish(t, -1);
        else if (ev == NIN_BALLOONTIMEOUT_) finish(t, TimedOut);
        else if (ev == NIN_BALLOONHIDE_) finish(t, UserCanceled);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static DWORD WINAPI toast_thread(void *ready)
{
    WNDCLASSW wc;
    __builtin_memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = toast_proc;
    wc.hInstance = GetModuleHandleW(L"twinapi.appcore.dll");
    wc.lpszClassName = L"NovaToastWindow";
    RegisterClassW(&wc);
    g_win = CreateWindowExW(0, L"NovaToastWindow", L"", WS_POPUP, 0, 0, 0, 0, 0, 0, wc.hInstance, 0);
    SetEvent(ready);
    if (!g_win) return 1;
    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
static BOOL CALLBACK start_window(INIT_ONCE *once, void *arg, void **ctx)
{
    (void)once; (void)arg; (void)ctx;
    EnumResourceNamesW(GetModuleHandleW(0), (LPCWSTR)RT_GROUP_ICON, first_icon, (LONG_PTR)&g_icon);
    HANDLE ready = CreateEventW(0, TRUE, FALSE, 0);
    if (!ready) return TRUE;
    HANDLE th = CreateThread(0, 0, toast_thread, ready, 0, 0);
    if (th) { WaitForSingleObject(ready, INFINITE); CloseHandle(th); }
    CloseHandle(ready);
    return TRUE;
}
static HWND toast_window(void)
{
    InitOnceExecuteOnce(&g_win_once, start_window, 0, 0);
    return g_win;
}

/* ---- ToastNotifier ------------------------------------------------------ */
typedef struct {
    const void *const *vt;
    LONG refs;
    HSTRING app;                        /* (CreateToastNotifierWithId's; not shown) */
} Notifier;
static HRESULT STDMETHODCALLTYPE nt_qi(Notifier *n, REFIID iid, void **out)
{
    if (!out) return E_POINTER;
    if (!is_base(iid) && !IsEqualGUID(iid, &IID_IToastNotifier_)) { *out = 0; return E_NOINTERFACE; }
    InterlockedIncrement(&n->refs);
    *out = n;
    return S_OK;
}
static ULONG STDMETHODCALLTYPE nt_addref(Notifier *n) { return (ULONG)InterlockedIncrement(&n->refs); }
static ULONG STDMETHODCALLTYPE nt_release(Notifier *n)
{
    LONG r = InterlockedDecrement(&n->refs);
    if (!r) {
        if (n->app) WindowsDeleteString(n->app);
        zfree(n);
    }
    return (ULONG)r;
}
static HRESULT STDMETHODCALLTYPE nt_name(Notifier *n, HSTRING *s) { (void)n; return named(L"Windows.UI.Notifications.ToastNotifier", s); }
/* @p as our toast (its IToastNotification or IToastNotification2), or 0 */
static Toast *toast_of(void *p)
{
    if (!p) return 0;
    if (*(const void *const *const *)p == toast_vt) return (Toast *)p;
    if (*(const void *const *const *)p == toast2_vt) return TOAST_OF_2(p);
    return 0;
}
static HRESULT post(UINT msg, Toast *t)
{
    HWND w = toast_window();
    if (!w) return E_FAIL;
    toast_addref(t);
    if (!PostMessageW(w, msg, 0, (LPARAM)t)) { toast_release(t); return E_FAIL; }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE nt_show(Notifier *n, void *p)
{
    (void)n;
    Toast *t = toast_of(p);
    if (!t) return E_INVALIDARG;
    if (t->suppress) return S_OK;                       /* (straight to the Action Center, which is not here) */
    return post(WM_TOAST_SHOW, t);
}
static HRESULT STDMETHODCALLTYPE nt_hide(Notifier *n, void *p)
{
    (void)n;
    Toast *t = toast_of(p);
    if (!t) return E_INVALIDARG;
    return post(WM_TOAST_HIDE, t);
}
static HRESULT STDMETHODCALLTYPE nt_setting(Notifier *n, INT32 *out) { (void)n; if (!out) return E_POINTER; *out = 0; return S_OK; }   /* Enabled */
static HRESULT STDMETHODCALLTYPE nt_schedule(Notifier *n, void *s) { (void)n; (void)s; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE nt_scheduled(Notifier *n, void **out) { (void)n; if (out) *out = 0; return E_NOTIMPL; }
static const void *const notifier_vt[] = { (void *)nt_qi, (void *)nt_addref, (void *)nt_release, (void *)no_iids,
                                           (void *)nt_name, (void *)base_trust, (void *)nt_show, (void *)nt_hide,
                                           (void *)nt_setting, (void *)nt_schedule, (void *)nt_schedule, (void *)nt_scheduled };
static HRESULT new_notifier(HSTRING app, void **out)
{
    if (!out) return E_POINTER;
    *out = 0;
    Notifier *n = zalloc(sizeof *n);
    if (!n) return E_OUTOFMEMORY;
    n->vt = notifier_vt;
    n->refs = 1;
    if (app) WindowsDuplicateString(app, &n->app);
    *out = n;
    return S_OK;
}

/* ---- ToastNotificationManager (statics) ---------------------------------- */
static HRESULT STDMETHODCALLTYPE mgr_name(void *f, HSTRING *n) { (void)f; return named(L"Windows.UI.Notifications.ToastNotificationManager", n); }
/* (the IActivationFactory a static class's factory is: no instances) */
static HRESULT STDMETHODCALLTYPE no_activate(void *f, void **out) { (void)f; if (out) *out = 0; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE mgr_notifier(void *f, void **out) { (void)f; return new_notifier(0, out); }
static HRESULT STDMETHODCALLTYPE mgr_notifier_id(void *f, HSTRING app, void **out) { (void)f; return new_notifier(app, out); }
/* the legacy templates' XML, as Windows gives them: an image (for the
 * four ToastImageAndText) and one, two or three <text> elements */
static HRESULT STDMETHODCALLTYPE mgr_template(void *f, INT32 type, void **out)
{
    (void)f;
    static const WCHAR *const names[] = { L"ToastImageAndText01", L"ToastImageAndText02", L"ToastImageAndText03",
                                          L"ToastImageAndText04", L"ToastText01", L"ToastText02", L"ToastText03",
                                          L"ToastText04" };
    static const int texts[] = { 1, 2, 2, 3, 1, 2, 2, 3 };
    if (!out) return E_POINTER;
    *out = 0;
    if (type < 0 || type > 7) return E_INVALIDARG;
    WCHAR xml[512];
    int at = 0;
    const WCHAR *parts[12];
    int np = 0;
    parts[np++] = L"<toast><visual><binding template=\"";
    parts[np++] = names[type];
    parts[np++] = L"\">";
    if (type < 4) parts[np++] = L"<image id=\"1\" src=\"\"/>";
    static const WCHAR *const text[] = { L"<text id=\"1\"></text>", L"<text id=\"2\"></text>", L"<text id=\"3\"></text>" };
    for (int i = 0; i < texts[type]; i++) parts[np++] = text[i];
    parts[np++] = L"</binding></visual></toast>";
    for (int i = 0; i < np; i++)
        for (const WCHAR *c = parts[i]; *c && at < 511; c++) xml[at++] = *c;
    xml[at] = 0;
    HSTRING cls = 0, s = 0;
    void *doc = 0, *io = 0;
    HRESULT hr = named(L"Windows.Data.Xml.Dom.XmlDocument", &cls);
    if (SUCCEEDED(hr)) hr = RoActivateInstance(cls, &doc);
    if (SUCCEEDED(hr)) hr = obj_qi(doc, &IID_IXmlDocumentIO_t, &io);
    if (SUCCEEDED(hr)) hr = WindowsCreateString(xml, (UINT32)at, &s);
    if (SUCCEEDED(hr)) hr = ((LoadXmlFn)SLOT(io, 6))(io, s);
    if (SUCCEEDED(hr)) hr = obj_qi(doc, &IID_IXmlDocument_t, out);
    obj_release(io);
    obj_release(doc);
    if (s) WindowsDeleteString(s);
    if (cls) WindowsDeleteString(cls);
    return hr;
}
/* (one object, two vtables: IActivationFactory's and the statics') */
typedef struct { const void *const *act; const void *const *statics; } Manager;
static Manager g_manager;
static HRESULT STDMETHODCALLTYPE mgr_qi2(void *p, REFIID iid, void **out)
{
    (void)p;
    if (!out) return E_POINTER;
    if (is_base(iid) || IsEqualGUID(iid, &IID_IActivationFactory_t)) *out = &g_manager.act;
    else if (IsEqualGUID(iid, &IID_IToastNotificationManagerStatics_)) *out = &g_manager.statics;
    else { *out = 0; return E_NOINTERFACE; }
    return S_OK;
}

/* ---- ToastNotification's factory ------------------------------------------ */
static HRESULT STDMETHODCALLTYPE tf_name(void *f, HSTRING *n) { (void)f; return named(L"Windows.UI.Notifications.ToastNotification", n); }
static HRESULT STDMETHODCALLTYPE tf_create(void *f, void *content, void **out)
{
    (void)f;
    if (!out) return E_POINTER;
    *out = 0;
    if (!content) return E_INVALIDARG;
    void *doc = 0;
    if (FAILED(obj_qi(content, &IID_IXmlDocument_t, &doc))) return E_INVALIDARG;
    Toast *t = zalloc(sizeof *t);
    if (!t) { obj_release(doc); return E_OUTOFMEMORY; }
    t->vt = toast_vt;
    t->vt2 = toast2_vt;
    t->refs = 1;
    t->content = doc;
    *out = &t->vt;
    return S_OK;
}
typedef struct { const void *const *act; const void *const *fac; } ToastFactory;
static ToastFactory g_toast_factory;
static HRESULT STDMETHODCALLTYPE tf_qi(void *p, REFIID iid, void **out)
{
    (void)p;
    if (!out) return E_POINTER;
    if (is_base(iid) || IsEqualGUID(iid, &IID_IActivationFactory_t)) *out = &g_toast_factory.act;
    else if (IsEqualGUID(iid, &IID_IToastNotificationFactory_)) *out = &g_toast_factory.fac;
    else { *out = 0; return E_NOINTERFACE; }
    return S_OK;
}
static const void *const tf_act_vt[] = { (void *)tf_qi, (void *)static_ref, (void *)static_ref, (void *)no_iids, (void *)tf_name,
                                         (void *)base_trust, (void *)no_activate };
static const void *const tf_fac_vt[] = { (void *)tf_qi, (void *)static_ref, (void *)static_ref, (void *)no_iids, (void *)tf_name,
                                         (void *)base_trust, (void *)tf_create };
static ToastFactory g_toast_factory = { tf_act_vt, tf_fac_vt };
static const void *const mgr2_act_vt[] = { (void *)mgr_qi2, (void *)static_ref, (void *)static_ref, (void *)no_iids, (void *)mgr_name,
                                           (void *)base_trust, (void *)no_activate };
static const void *const mgr2_vt[] = { (void *)mgr_qi2, (void *)static_ref, (void *)static_ref, (void *)no_iids, (void *)mgr_name,
                                       (void *)base_trust, (void *)mgr_notifier, (void *)mgr_notifier_id, (void *)mgr_template };
static Manager g_manager = { mgr2_act_vt, mgr2_vt };

static BOOL name_is(HSTRING s, const WCHAR *want)
{
    UINT32 n, i = 0;
    const WCHAR *c = WindowsGetStringRawBuffer(s, &n);
    for (; i < n && want[i]; i++) if (c[i] != want[i]) return FALSE;
    return i == n && !want[i];
}

HRESULT toast_factory(HSTRING cls, void **factory)
{
    if (!factory) return E_POINTER;
    if (name_is(cls, L"Windows.UI.Notifications.ToastNotificationManager")) { *factory = &g_manager.act; return S_OK; }
    if (name_is(cls, L"Windows.UI.Notifications.ToastNotification")) { *factory = &g_toast_factory.act; return S_OK; }
    *factory = 0;
    return CLASS_E_CLASSNOTAVAILABLE;
}
