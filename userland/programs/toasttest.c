/* toasttest.exe — Windows.UI.Notifications' toasts (twinapi.appcore.dll),
 * the notifications Firefox, Thunderbird, Chromium, Electron apps and UWP
 * apps pop up over the corner of the screen, 64- and 32-bit.
 *
 * ToastNotificationManager and ToastNotification activate (the registry's
 * ActivatableClassId keys); GetTemplateContent gives a legacy template's
 * XML; a notifier (with and without an application id) is Enabled; a
 * toast keeps its content, Tag, Group and SuppressPopup; with the PS/2
 * mouse, driven by the self-test after the program puts the pointer over
 * the tray, a click on a shown toast raises Activated with the content's
 * launch attribute; one left alone raises Dismissed (TimedOut); Hide
 * raises Dismissed (ApplicationHidden) for a toast shown and for one
 * waiting its turn; a toast with no text raises Failed; a suppressed toast
 * raises nothing.  A handler that is not agile, added on a thread in a
 * single-threaded apartment (as Firefox and Thunderbird add theirs), is
 * called on that thread, through its message queue, not on the toast
 * window's.
 */
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>
#include <shellapi.h>
#include <roapi.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); fflush(stdout); } } while (0)
#define VT(o, i, T) ((T)((void **)*(void **)(o))[i])
typedef ULONG (STDMETHODCALLTYPE *Rel_t)(void *);
typedef HRESULT (STDMETHODCALLTYPE *QI_t)(void *, const GUID *, void **);
typedef HRESULT (STDMETHODCALLTYPE *Get_t)(void *, void *);
typedef HRESULT (STDMETHODCALLTYPE *Str_t)(void *, HSTRING);
typedef HRESULT (STDMETHODCALLTYPE *Obj_t)(void *, void *);
typedef HRESULT (STDMETHODCALLTYPE *ObjOut_t)(void *, void *, void *);
typedef HRESULT (STDMETHODCALLTYPE *IntOut_t)(void *, INT32, void *);
typedef HRESULT (STDMETHODCALLTYPE *Byte_t)(void *, BYTE);
#define RELEASE(o) do { if (o) VT(o, 2, Rel_t)(o); (o) = NULL; } while (0)
#define QI(o, iid, out) VT(o, 0, QI_t)(o, iid, (void **)(out))

static const GUID IID_IToastNotificationManagerStatics_ = { 0x50AC103F, 0xD235, 0x4598, { 0xBB, 0xEF, 0x98, 0xFE, 0x4D, 0x1A, 0x3A, 0xD4 } };
static const GUID IID_IToastNotificationFactory_ = { 0x04124B20, 0x82C6, 0x4229, { 0xB1, 0x09, 0xFD, 0x9E, 0xD4, 0x66, 0x2B, 0x53 } };
static const GUID IID_IToastNotification2_ = { 0x9DFB9FD1, 0x143A, 0x490E, { 0x90, 0xBF, 0xB9, 0xFB, 0xA7, 0x13, 0x2D, 0xE7 } };
static const GUID IID_IToastActivatedEventArgs_ = { 0xE3BF92F3, 0xC197, 0x436F, { 0x82, 0x65, 0x06, 0x25, 0x82, 0x4F, 0x8D, 0xAC } };
static const GUID IID_IToastDismissedEventArgs_ = { 0x3F89D935, 0xD9CB, 0x4538, { 0xA0, 0xF0, 0xFF, 0xE7, 0x65, 0x99, 0x38, 0xF8 } };
static const GUID IID_IToastFailedEventArgs_ = { 0x35176862, 0xCFD4, 0x44F8, { 0xAD, 0x64, 0xF5, 0x00, 0xFD, 0x89, 0x6C, 0x3B } };
static const GUID IID_IXmlDocumentIO_ = { 0x6CD0E74E, 0xEE65, 0x4489, { 0x9E, 0xBF, 0xCA, 0x43, 0xE8, 0x7B, 0xA6, 0x37 } };
static const GUID IID_IXmlDocument_ = { 0xF7F3A506, 0x1E87, 0x42D6, { 0xBC, 0xFB, 0xB8, 0xC8, 0x09, 0xFA, 0x54, 0x94 } };
static const GUID IID_IXmlNodeSerializer_ = { 0x5CC5B382, 0xE6DD, 0x4991, { 0xAB, 0xEF, 0x06, 0xD8, 0xD2, 0xE7, 0xBD, 0x0C } };

/* slots after IInspectable's six */
enum { M_NOTIFIER = 6, M_NOTIFIER_ID, M_TEMPLATE };
enum { T_CONTENT = 6, T_PUT_EXP, T_GET_EXP, T_ADD_DISMISSED, T_REMOVE_DISMISSED, T_ADD_ACTIVATED, T_REMOVE_ACTIVATED,
       T_ADD_FAILED, T_REMOVE_FAILED };
enum { T2_PUT_TAG = 6, T2_GET_TAG, T2_PUT_GROUP, T2_GET_GROUP, T2_PUT_SUPPRESS, T2_GET_SUPPRESS };
enum { N_SHOW = 6, N_HIDE, N_SETTING };
enum { ToastText01 = 4, ToastText02 = 5, ToastImageAndText03 = 2 };
enum { UserCanceled = 0, ApplicationHidden = 1, TimedOut = 2 };

static HSTRING hs(const WCHAR *s)
{
    HSTRING h = NULL;
    WindowsCreateString(s, (UINT32)wcslen(s), &h);
    return h;
}

static BOOL hs_is(HSTRING h, const WCHAR *s)
{
    UINT32 n = 0;
    const WCHAR *b = WindowsGetStringRawBuffer(h, &n);
    BOOL r = n == wcslen(s) && !memcmp(b ? b : L"", s, n * sizeof(WCHAR));
    if (!r) printf("  got \"%.*ls\", want \"%ls\"\n", (int)n, b ? b : L"", s);
    return r;
}

static BOOL str_is(void *o, int slot, const WCHAR *s)
{
    HSTRING h = NULL;
    HRESULT hr = VT(o, slot, Get_t)(o, &h);
    BOOL r = SUCCEEDED(hr) && hs_is(h, s);
    WindowsDeleteString(h);
    return r;
}

/* does @doc's XML have @s in it? */
static BOOL xml_has(void *doc, const WCHAR *s)
{
    void *ser = NULL;
    HSTRING h = NULL;
    if (FAILED(QI(doc, &IID_IXmlNodeSerializer_, &ser))) return FALSE;
    VT(ser, 6, Get_t)(ser, &h);                  /* GetXml */
    UINT32 n = 0;
    const WCHAR *b = WindowsGetStringRawBuffer(h, &n);
    BOOL r = b && wcsstr(b, s) != NULL;
    if (!r) printf("  no \"%ls\" in \"%.*ls\"\n", s, (int)n, b ? b : L"");
    WindowsDeleteString(h);
    RELEASE(ser);
    return r;
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
}
#define PUMP_UNTIL(cond, ms) do { DWORD t0_ = GetTickCount(); while (!(cond) && GetTickCount() - t0_ < (ms)) { pump(); Sleep(10); } pump(); } while (0)

/* Bring @front to the front and put the pointer at (x, y); SetCursorPos
 * moves it only for the foreground program */
static int put_pointer(HWND front, int x, int y)
{
    SetForegroundWindow(front);
    PUMP_UNTIL(GetForegroundWindow() == front, 5000);
    POINT p = { 0, 0 };
    DWORD t0 = GetTickCount();
    for (;;) {
        if (SetCursorPos(x, y) && GetCursorPos(&p) && p.x == x && p.y == y) break;
        if (GetTickCount() - t0 > 3000) break;
        pump();
        Sleep(10);
    }
    return p.x == x && p.y == y;
}

/* ---- what the toasts' events said (raised on the toast window's thread) ---- */
#define MAXEV 32
typedef struct { int kind; void *sender; INT32 value; WCHAR args[128]; } Ev;   /* kind: 0 activated, 1 dismissed, 2 failed */
static Ev g_ev[MAXEV];
static volatile LONG g_nev;

/* a TypedEventHandler: Invoke(sender, args) */
typedef struct { const void *const *vt; int kind; } Handler;
static HRESULT STDMETHODCALLTYPE h_qi(Handler *h, const GUID *iid, void **out) { (void)iid; *out = h; return S_OK; }
static ULONG STDMETHODCALLTYPE h_ref(Handler *h) { (void)h; return 2; }
static HRESULT STDMETHODCALLTYPE h_invoke(Handler *h, void *sender, void *args)
{
    LONG i = g_nev;
    if (i >= MAXEV) return S_OK;
    Ev *e = &g_ev[i];
    e->kind = h->kind;
    e->sender = sender;
    e->value = -1;
    void *a = NULL;
    const GUID *iid = h->kind == 0 ? &IID_IToastActivatedEventArgs_ : h->kind == 1 ? &IID_IToastDismissedEventArgs_ : &IID_IToastFailedEventArgs_;
    if (args && SUCCEEDED(QI(args, iid, &a))) {
        if (h->kind == 0) {
            HSTRING s = NULL;
            if (SUCCEEDED(VT(a, 6, Get_t)(a, &s))) {
                UINT32 n = 0;
                const WCHAR *b = WindowsGetStringRawBuffer(s, &n);
                if (n > 127) n = 127;
                memcpy(e->args, b ? b : L"", n * sizeof(WCHAR));
                e->args[n] = 0;
                e->value = 0;
                WindowsDeleteString(s);
            }
        } else {
            VT(a, 6, Get_t)(a, &e->value);
        }
        RELEASE(a);
    }
    InterlockedIncrement(&g_nev);
    return S_OK;
}
static const void *const h_vt[] = { (void *)h_qi, (void *)h_ref, (void *)h_ref, (void *)h_invoke };
static Handler g_on_activated = { h_vt, 0 }, g_on_dismissed = { h_vt, 1 }, g_on_failed = { h_vt, 2 };

/* A handler that is not agile (it answers no IAgileObject): it notes the
 * thread it was called on */
static const GUID IID_IAgileObject_ = { 0x94EA2B94, 0xE9CC, 0x49E0, { 0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90 } };
static volatile DWORD g_sta_called_on;
static HRESULT STDMETHODCALLTYPE na_qi(Handler *h, const GUID *iid, void **out)
{
    if (!memcmp(iid, &IID_IAgileObject_, sizeof *iid)) { *out = NULL; return E_NOINTERFACE; }
    *out = h;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE na_invoke(Handler *h, void *sender, void *args)
{
    (void)h; (void)sender; (void)args;
    g_sta_called_on = GetCurrentThreadId();
    return S_OK;
}
static const void *const na_vt[] = { (void *)na_qi, (void *)h_ref, (void *)h_ref, (void *)na_invoke };
static Handler g_sta_dismissed = { na_vt, 1 };

/* On a thread of its own, in a single-threaded apartment: a toast with the
 * handler above on Dismissed, shown and hidden; the thread pumps its
 * messages until the handler has run (or 5 s), and says whether it ran on
 * this thread */
typedef struct { void *factory, *notifier, *doc; DWORD tid; BOOL shown; } StaJob;
static DWORD WINAPI sta_thread(void *p)
{
    StaJob *j = p;
    j->tid = GetCurrentThreadId();
    RoInitialize(0 /* RO_INIT_SINGLETHREADED */);
    void *t = NULL;
    if (SUCCEEDED(VT(j->factory, 6, ObjOut_t)(j->factory, j->doc, &t)) && t) {
        EventRegistrationToken k;
        VT(t, T_ADD_DISMISSED, ObjOut_t)(t, &g_sta_dismissed, &k);
        j->shown = SUCCEEDED(VT(j->notifier, N_SHOW, Obj_t)(j->notifier, t));
        Sleep(300);
        VT(j->notifier, N_HIDE, Obj_t)(j->notifier, t);
        PUMP_UNTIL(g_sta_called_on, 5000);
        RELEASE(t);
    }
    return 0;
}

/* the first event of @kind from @sender, or NULL */
static Ev *find_ev(int kind, void *sender)
{
    for (LONG i = 0; i < g_nev; i++) if (g_ev[i].kind == kind && g_ev[i].sender == sender) return &g_ev[i];
    return NULL;
}

static void *make_doc(const WCHAR *xml)
{
    HSTRING cls = hs(L"Windows.Data.Xml.Dom.XmlDocument"), s = hs(xml);
    void *doc = NULL, *io = NULL, *out = NULL;
    if (SUCCEEDED(RoActivateInstance(cls, &doc)) && SUCCEEDED(QI(doc, &IID_IXmlDocumentIO_, &io)) &&
        SUCCEEDED(VT(io, 6, Str_t)(io, s)))
        QI(doc, &IID_IXmlDocument_, &out);
    RELEASE(io);
    RELEASE(doc);
    WindowsDeleteString(s);
    WindowsDeleteString(cls);
    return out;
}

/* a toast of @doc, with the three handlers on it */
static void *make_toast(void *factory, void *doc)
{
    void *t = NULL;
    if (FAILED(VT(factory, 6, ObjOut_t)(factory, doc, &t)) || !t) return NULL;
    EventRegistrationToken k;
    VT(t, T_ADD_ACTIVATED, ObjOut_t)(t, &g_on_activated, &k);
    VT(t, T_ADD_DISMISSED, ObjOut_t)(t, &g_on_dismissed, &k);
    VT(t, T_ADD_FAILED, ObjOut_t)(t, &g_on_failed, &k);
    return t;
}

static const WCHAR g_xml[] =
    L"<toast launch=\"action=open&amp;id=7\"><visual><binding template=\"ToastGeneric\">"
    L"<text>toasttest</text><text>A toast from toasttest, to click</text>"
    L"</binding></visual></toast>";

int main(void)
{
    const char *bits = sizeof(void *) == 8 ? "64-bit" : "32-bit";
    RoInitialize(RO_INIT_MULTITHREADED);

    HSTRING mgr_name = hs(L"Windows.UI.Notifications.ToastNotificationManager");
    HSTRING toast_name = hs(L"Windows.UI.Notifications.ToastNotification");
    void *mgr = NULL, *factory = NULL;
    CHECK("ToastNotificationManager's statics", SUCCEEDED(RoGetActivationFactory(mgr_name, &IID_IToastNotificationManagerStatics_, &mgr)) && mgr);
    CHECK("ToastNotification's factory", SUCCEEDED(RoGetActivationFactory(toast_name, &IID_IToastNotificationFactory_, &factory)) && factory);
    if (!mgr || !factory) {
        printf("toasttest: %d passed, %d failed (%s)\n", pass, fail, bits);
        return 1;
    }

    /* templates */
    void *tpl = NULL;
    CHECK("GetTemplateContent(ToastText02)", SUCCEEDED(VT(mgr, M_TEMPLATE, IntOut_t)(mgr, ToastText02, &tpl)) && tpl);
    if (tpl) {
        CHECK("... is the ToastText02 binding", xml_has(tpl, L"template=\"ToastText02\""));
        CHECK("... with text 1", xml_has(tpl, L"<text id=\"1\""));
        CHECK("... and text 2", xml_has(tpl, L"<text id=\"2\""));
    }
    void *tpl2 = NULL;
    CHECK("GetTemplateContent(ToastImageAndText03) has an image",
          SUCCEEDED(VT(mgr, M_TEMPLATE, IntOut_t)(mgr, ToastImageAndText03, &tpl2)) && tpl2 && xml_has(tpl2, L"<image"));
    RELEASE(tpl2);
    void *bad = NULL;
    CHECK("an unknown template is E_INVALIDARG", VT(mgr, M_TEMPLATE, IntOut_t)(mgr, 99, &bad) == E_INVALIDARG && !bad);

    /* notifiers */
    void *notifier = NULL, *notifier2 = NULL;
    CHECK("CreateToastNotifier", SUCCEEDED(VT(mgr, M_NOTIFIER, Get_t)(mgr, &notifier)) && notifier);
    HSTRING app = hs(L"NovaOS.ToastTest");
    CHECK("CreateToastNotifier with an application id", SUCCEEDED(VT(mgr, M_NOTIFIER_ID, ObjOut_t)(mgr, app, &notifier2)) && notifier2);
    WindowsDeleteString(app);
    if (!notifier) {
        printf("toasttest: %d passed, %d failed (%s)\n", pass, fail, bits);
        return 1;
    }
    INT32 setting = -1;
    CHECK("the notifier is Enabled", SUCCEEDED(VT(notifier, N_SETTING, Get_t)(notifier, &setting)) && setting == 0);
    CHECK("Show(NULL) is E_INVALIDARG", VT(notifier, N_SHOW, Obj_t)(notifier, NULL) == E_INVALIDARG);
    void *none = NULL;
    CHECK("a toast of no content is E_INVALIDARG", VT(factory, 6, ObjOut_t)(factory, NULL, &none) == E_INVALIDARG && !none);

    /* a toast and its parts */
    void *doc = make_doc(g_xml);
    CHECK("the toast's XML loads", doc != NULL);
    void *t1 = doc ? make_toast(factory, doc) : NULL;
    CHECK("CreateToastNotification", t1 != NULL);
    if (!t1) {
        printf("toasttest: %d passed, %d failed (%s)\n", pass, fail, bits);
        return 1;
    }
    CHECK("its class name", str_is(t1, 4, L"Windows.UI.Notifications.ToastNotification"));
    void *content = NULL;
    CHECK("Content is the document given", SUCCEEDED(VT(t1, T_CONTENT, Get_t)(t1, &content)) && content == doc);
    RELEASE(content);
    void *t1b = NULL;
    CHECK("IToastNotification2", SUCCEEDED(QI(t1, &IID_IToastNotification2_, &t1b)) && t1b);
    if (t1b) {
        HSTRING tag = hs(L"download-7"), group = hs(L"downloads");
        CHECK("Tag set", SUCCEEDED(VT(t1b, T2_PUT_TAG, Str_t)(t1b, tag)));
        CHECK("... and read back", str_is(t1b, T2_GET_TAG, L"download-7"));
        CHECK("Group set", SUCCEEDED(VT(t1b, T2_PUT_GROUP, Str_t)(t1b, group)));
        CHECK("... and read back", str_is(t1b, T2_GET_GROUP, L"downloads"));
        BYTE sup = 1;
        CHECK("SuppressPopup is false at first", SUCCEEDED(VT(t1b, T2_GET_SUPPRESS, Get_t)(t1b, &sup)) && sup == 0);
        WindowsDeleteString(tag);
        WindowsDeleteString(group);
    }

    /* shown, then clicked: Activated with the launch attribute.  The pointer
     * goes over the tray (a tray icon of ours says where), where the toast
     * shows, as traytest's balloon does */
    HWND h = CreateWindowExW(0, L"STATIC", L"toasttest", WS_POPUP, 0, 0, 10, 10, NULL, NULL, GetModuleHandleW(NULL), NULL);
    HWND fw = CreateWindowExW(0, L"STATIC", L"toasttest", WS_POPUP | WS_VISIBLE | WS_BORDER, 40, 40, 200, 80,
                              NULL, NULL, GetModuleHandleW(NULL), NULL);   /* (in front, so SetCursorPos works) */
    NOTIFYICONDATAW d;
    memset(&d, 0, sizeof(d));
    d.cbSize = sizeof(d);
    d.hWnd = h;
    d.uID = 1;
    d.uFlags = NIF_ICON | NIF_TIP;
    d.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    wcscpy(d.szTip, L"toasttest");
    BOOL icon = Shell_NotifyIconW(NIM_ADD, &d);
    NOTIFYICONIDENTIFIER id;
    memset(&id, 0, sizeof(id));
    id.cbSize = sizeof(id);
    id.hWnd = h;
    id.uID = 1;
    RECT r = { 0, 0, 0, 0 };
    CHECK("a tray icon to say where the tray is", icon && Shell_NotifyIconGetRect(&id, &r) == S_OK);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);

    CHECK("Show", SUCCEEDED(VT(notifier, N_SHOW, Obj_t)(notifier, t1)));
    CHECK("the pointer over the tray", put_pointer(fw, r.left, r.top - 40));
    PUMP_UNTIL(0, 1000);
    printf("toasttest: click the toast\n");
    fflush(stdout);
    PUMP_UNTIL(find_ev(0, t1) || find_ev(1, t1), 15000);
    Ev *e = find_ev(0, t1);
    CHECK("a click on it raises Activated, from the toast", e != NULL);
    CHECK("... and no Dismissed", !find_ev(1, t1));
    if (e) {
        CHECK("... whose Arguments are the launch attribute", !wcscmp(e->args, L"action=open&id=7"));
        if (wcscmp(e->args, L"action=open&id=7")) printf("  got \"%ls\"\n", e->args);
    }
    put_pointer(fw, sw / 3, sh / 3);

    /* no text: Failed */
    void *t2 = tpl ? make_toast(factory, tpl) : NULL;
    CHECK("a toast of the empty template", t2 != NULL);
    if (t2) {
        CHECK("... shows", SUCCEEDED(VT(notifier, N_SHOW, Obj_t)(notifier, t2)));
        PUMP_UNTIL(find_ev(2, t2), 5000);
        e = find_ev(2, t2);
        CHECK("... and with no text raises Failed, E_INVALIDARG", e && e->value == (INT32)E_INVALIDARG);
    }

    /* left alone: Dismissed, TimedOut */
    void *t3 = make_toast(factory, doc);
    CHECK("a second toast", t3 != NULL);
    if (t3) {
        CHECK("... shows", SUCCEEDED(VT(notifier, N_SHOW, Obj_t)(notifier, t3)));
        PUMP_UNTIL(find_ev(1, t3), 20000);
        e = find_ev(1, t3);
        CHECK("... and left alone raises Dismissed, TimedOut", e && e->value == TimedOut);
    }

    /* hidden while shown, and while waiting its turn */
    void *t4 = make_toast(factory, doc), *t5 = make_toast(factory, doc);
    if (t4 && t5) {
        CHECK("two toasts shown in a row", SUCCEEDED(VT(notifier, N_SHOW, Obj_t)(notifier, t4)) &&
                                         SUCCEEDED(VT(notifier, N_SHOW, Obj_t)(notifier, t5)));
        PUMP_UNTIL(0, 500);
        CHECK("Hide the second", SUCCEEDED(VT(notifier, N_HIDE, Obj_t)(notifier, t5)));
        PUMP_UNTIL(find_ev(1, t5), 5000);
        e = find_ev(1, t5);
        CHECK("... waiting its turn: Dismissed, ApplicationHidden", e && e->value == ApplicationHidden);
        CHECK("... and the first is still up", !find_ev(1, t4));
        CHECK("Hide the first", SUCCEEDED(VT(notifier, N_HIDE, Obj_t)(notifier, t4)));
        PUMP_UNTIL(find_ev(1, t4), 5000);
        e = find_ev(1, t4);
        CHECK("... shown: Dismissed, ApplicationHidden", e && e->value == ApplicationHidden);
    } else {
        CHECK("two more toasts", 0);
    }

    /* SuppressPopup: nothing shows, nothing is raised */
    void *t6 = make_toast(factory, doc), *t6b = NULL;
    if (t6 && SUCCEEDED(QI(t6, &IID_IToastNotification2_, &t6b))) {
        VT(t6b, T2_PUT_SUPPRESS, Byte_t)(t6b, 1);
        BYTE sup = 0;
        CHECK("SuppressPopup set", SUCCEEDED(VT(t6b, T2_GET_SUPPRESS, Get_t)(t6b, &sup)) && sup == 1);
        LONG before = g_nev;
        CHECK("a suppressed toast's Show succeeds", SUCCEEDED(VT(notifier, N_SHOW, Obj_t)(notifier, t6)));
        PUMP_UNTIL(0, 1500);
        CHECK("... and raises nothing", g_nev == before);
    } else {
        CHECK("a suppressed toast", 0);
    }

    /* a handler that is not agile, added in a single-threaded apartment */
    StaJob job = { factory, notifier, doc, 0, FALSE };
    HANDLE th = CreateThread(NULL, 0, sta_thread, &job, 0, NULL);
    if (th) { WaitForSingleObject(th, 15000); CloseHandle(th); }
    CHECK("a toast shown from a single-threaded apartment", job.shown);
    CHECK("... raises Dismissed on that thread, for a handler that is not agile",
          g_sta_called_on && g_sta_called_on == job.tid);
    if (g_sta_called_on != job.tid) printf("  called on thread %lu, added on %lu\n", g_sta_called_on, job.tid);

    Shell_NotifyIconW(NIM_DELETE, &d);
    DestroyWindow(fw);
    RELEASE(t6b);
    RELEASE(t6);
    RELEASE(t5);
    RELEASE(t4);
    RELEASE(t3);
    RELEASE(t2);
    RELEASE(t1b);
    RELEASE(t1);
    RELEASE(doc);
    RELEASE(tpl);
    RELEASE(notifier2);
    RELEASE(notifier);
    RELEASE(factory);
    RELEASE(mgr);
    WindowsDeleteString(mgr_name);
    WindowsDeleteString(toast_name);
    printf("toasttest: %d passed, %d failed (%s)\n", pass, fail, bits);
    return fail ? 1 : 0;
}
