/*
 * animtest — the Windows Animation Manager (uianimation.dll): the manager,
 * timer, transition library and factory from CoCreateInstance; variables
 * moved by the standard transitions and by a program's own interpolator;
 * storyboards with keyframes, held variables and a repeated part; a
 * storyboard taking a variable over from another; the change handlers and
 * the manager's busy and idle; integer rounding and bounds; the timer
 * updating the manager on its own; the documented errors.
 */
#include <windows.h>
#include <uianimation.h>
#include <stdio.h>
#include <math.h>

static int pass, fail;
#define CHECK(what, cond) do { if (cond) pass++; else { fail++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

static IUIAnimationManager *mgr;
static IUIAnimationTransitionLibrary *lib;

/* ---- a manager event handler and a variable change handler that count ---- */
typedef struct { const void *vtbl; int calls, now, was; } Counter;
static HRESULT STDMETHODCALLTYPE c_qi(Counter *c, REFIID riid, void **ppv) { *ppv = c; (void)riid; return S_OK; }
static ULONG STDMETHODCALLTYPE c_addref(Counter *c) { (void)c; return 2; }
static ULONG STDMETHODCALLTYPE c_release(Counter *c) { (void)c; return 1; }
static HRESULT STDMETHODCALLTYPE c_status(Counter *c, UI_ANIMATION_MANAGER_STATUS now, UI_ANIMATION_MANAGER_STATUS was)
{
    c->calls++; c->now = now; c->was = was;
    return S_OK;
}
static const struct { void *a, *b, *c, *d; } g_status_vtbl = { c_qi, c_addref, c_release, c_status };

typedef struct { const void *vtbl; int calls; double now, was; IUIAnimationVariable *var; } Changes;
static HRESULT STDMETHODCALLTYPE ch_value(Changes *c, IUIAnimationStoryboard *sb, IUIAnimationVariable *v, DOUBLE now, DOUBLE was)
{
    (void)sb;
    c->calls++; c->now = now; c->was = was; c->var = v;
    return S_OK;
}
static const struct { void *a, *b, *c, *d; } g_change_vtbl = { c_qi, c_addref, c_release, ch_value };

typedef struct { const void *vtbl; int calls; INT32 now, was; } IntChanges;
static HRESULT STDMETHODCALLTYPE ich_value(IntChanges *c, IUIAnimationStoryboard *sb, IUIAnimationVariable *v, INT32 now, INT32 was)
{
    (void)sb; (void)v;
    c->calls++; c->now = now; c->was = was;
    return S_OK;
}
static const struct { void *a, *b, *c, *d; } g_int_vtbl = { c_qi, c_addref, c_release, ich_value };

/* ---- a program's own interpolator: 100 up at 50 a second, whatever the start ---- */
typedef struct { const void *vtbl; LONG ref; double v0, u0, dur; } Interp;
static HRESULT STDMETHODCALLTYPE ip_qi(Interp *p, REFIID riid, void **ppv)
{
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IUIAnimationInterpolator)) { *ppv = p; p->ref++; return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE ip_addref(Interp *p) { return (ULONG)++p->ref; }
static ULONG STDMETHODCALLTYPE ip_release(Interp *p) { return (ULONG)--p->ref; }
static HRESULT STDMETHODCALLTYPE ip_init(Interp *p, DOUBLE v, DOUBLE u) { p->v0 = v; p->u0 = u; return S_OK; }
static HRESULT STDMETHODCALLTYPE ip_set_dur(Interp *p, UI_ANIMATION_SECONDS d) { p->dur = d; return S_OK; }
static HRESULT STDMETHODCALLTYPE ip_get_dur(Interp *p, UI_ANIMATION_SECONDS *d) { *d = p->dur; return S_OK; }
static HRESULT STDMETHODCALLTYPE ip_final(Interp *p, DOUBLE *v) { *v = p->v0 + 100; return S_OK; }
static HRESULT STDMETHODCALLTYPE ip_value(Interp *p, UI_ANIMATION_SECONDS t, DOUBLE *v) { *v = p->v0 + 50 * t; return S_OK; }
static HRESULT STDMETHODCALLTYPE ip_velocity(Interp *p, UI_ANIMATION_SECONDS t, DOUBLE *v) { (void)p; (void)t; *v = 50; return S_OK; }
static HRESULT STDMETHODCALLTYPE ip_deps(Interp *p, UI_ANIMATION_DEPENDENCIES *a, UI_ANIMATION_DEPENDENCIES *b, UI_ANIMATION_DEPENDENCIES *c)
{
    (void)p;
    *a = UI_ANIMATION_DEPENDENCY_FINAL_VALUE; *b = UI_ANIMATION_DEPENDENCY_NONE; *c = UI_ANIMATION_DEPENDENCY_NONE;
    return S_OK;
}
static const struct { void *a, *b, *c, *d, *e, *f, *g, *h, *i, *j; } g_interp_vtbl =
    { ip_qi, ip_addref, ip_release, ip_init, ip_set_dur, ip_get_dur, ip_final, ip_value, ip_velocity, ip_deps };

static double value_of(IUIAnimationVariable *v)
{
    double x = -12345;
    v->lpVtbl->GetValue(v, &x);
    return x;
}

static IUIAnimationVariable *variable(double initial)
{
    IUIAnimationVariable *v = NULL;
    mgr->lpVtbl->CreateAnimationVariable(mgr, initial, &v);
    return v;
}

static IUIAnimationTransition *linear(double dur, double final)
{
    IUIAnimationTransition *t = NULL;
    lib->lpVtbl->CreateLinearTransition(lib, dur, final, &t);
    return t;
}

static void first_transition(void)
{
    Counter status = { &g_status_vtbl, 0, 0, 0 };
    Changes changes = { &g_change_vtbl, 0, 0, 0, NULL };
    IntChanges ints = { &g_int_vtbl, 0, 0, 0 };
    UI_ANIMATION_MANAGER_STATUS st = 99;
    CHECK("SetManagerEventHandler", mgr->lpVtbl->SetManagerEventHandler(mgr, (IUIAnimationManagerEventHandler *)&status) == S_OK);
    CHECK("idle at first", mgr->lpVtbl->GetStatus(mgr, &st) == S_OK && st == UI_ANIMATION_MANAGER_IDLE);

    IUIAnimationVariable *v = variable(0);
    CHECK("CreateAnimationVariable", v != NULL);
    if (!v) return;
    INT32 i = -1;
    CHECK("its value", NEAR(value_of(v), 0) && v->lpVtbl->GetIntegerValue(v, &i) == S_OK && i == 0);
    v->lpVtbl->SetVariableChangeHandler(v, (IUIAnimationVariableChangeHandler *)&changes);
    v->lpVtbl->SetVariableIntegerChangeHandler(v, (IUIAnimationVariableIntegerChangeHandler *)&ints);
    IUIAnimationTransition *t = linear(1.0, 10);
    UI_ANIMATION_SECONDS d = -1;
    CHECK("a linear transition", t && t->lpVtbl->IsDurationKnown(t) == S_OK && t->lpVtbl->GetDuration(t, &d) == S_OK && NEAR(d, 1));
    CHECK("ScheduleTransition", mgr->lpVtbl->ScheduleTransition(mgr, v, t, 100.0) == S_OK);
    CHECK("busy, and told so", mgr->lpVtbl->GetStatus(mgr, &st) == S_OK && st == UI_ANIMATION_MANAGER_BUSY &&
                               status.calls == 1 && status.now == UI_ANIMATION_MANAGER_BUSY);
    double f = -1;
    CHECK("its final value", v->lpVtbl->GetFinalValue(v, &f) == S_OK && NEAR(f, 10));
    IUIAnimationStoryboard *sb = NULL;
    CHECK("its storyboard", v->lpVtbl->GetCurrentStoryboard(v, &sb) == S_OK && sb);
    UI_ANIMATION_STORYBOARD_STATUS ss = 99;
    CHECK("playing", sb && sb->lpVtbl->GetStatus(sb, &ss) == S_OK && ss == UI_ANIMATION_STORYBOARD_PLAYING);

    UI_ANIMATION_UPDATE_RESULT r = 99;
    CHECK("Update half way", mgr->lpVtbl->Update(mgr, 100.5, &r) == S_OK && r == UI_ANIMATION_UPDATE_VARIABLES_CHANGED);
    CHECK("half way there", NEAR(value_of(v), 5));
    CHECK("its change handler", changes.calls == 1 && NEAR(changes.now, 5) && NEAR(changes.was, 0) && changes.var == v);
    CHECK("its integer change handler", ints.calls == 1 && ints.now == 5 && ints.was == 0);
    double p = -1;
    CHECK("its previous value", v->lpVtbl->GetPreviousValue(v, &p) == S_OK && NEAR(p, 0));
    UI_ANIMATION_SECONDS el = -1;
    CHECK("its storyboard's time", sb && sb->lpVtbl->GetElapsedTime(sb, &el) == S_OK && NEAR(el, 0.5));
    CHECK("Update again at the same time", mgr->lpVtbl->Update(mgr, 100.5, &r) == S_OK && r == UI_ANIMATION_UPDATE_NO_CHANGE);
    CHECK("Update past the end", mgr->lpVtbl->Update(mgr, 101.5, &r) == S_OK && r == UI_ANIMATION_UPDATE_VARIABLES_CHANGED);
    CHECK("there", NEAR(value_of(v), 10) && changes.calls == 2);
    CHECK("idle again, and told so", mgr->lpVtbl->GetStatus(mgr, &st) == S_OK && st == UI_ANIMATION_MANAGER_IDLE &&
                                     status.calls == 2 && status.now == UI_ANIMATION_MANAGER_IDLE && status.was == UI_ANIMATION_MANAGER_BUSY);
    CHECK("its storyboard finished", sb && sb->lpVtbl->GetStatus(sb, &ss) == S_OK && ss == UI_ANIMATION_STORYBOARD_FINISHED);
    IUIAnimationStoryboard *none = (IUIAnimationStoryboard *)1;
    CHECK("no storyboard now", v->lpVtbl->GetCurrentStoryboard(v, &none) == S_OK && !none);
    CHECK("a time before the last update", mgr->lpVtbl->Update(mgr, 101.0, &r) == UI_E_TIME_BEFORE_LAST_UPDATE);
    CHECK("a transition used again", mgr->lpVtbl->ScheduleTransition(mgr, v, t, 102.0) == UI_E_TRANSITION_ALREADY_USED);
    mgr->lpVtbl->SetManagerEventHandler(mgr, NULL);
    v->lpVtbl->SetVariableChangeHandler(v, NULL);
    v->lpVtbl->SetVariableIntegerChangeHandler(v, NULL);
    if (sb) sb->lpVtbl->Release(sb);
    t->lpVtbl->Release(t);
    v->lpVtbl->Release(v);
}

static void a_storyboard(void)
{
    IUIAnimationVariable *a = variable(0), *b = variable(1);
    IUIAnimationStoryboard *sb = NULL;
    CHECK("CreateStoryboard", mgr->lpVtbl->CreateStoryboard(mgr, &sb) == S_OK && sb);
    if (!sb || !a || !b) return;
    IUIAnimationTransition *up = linear(1, 4), *hold = NULL, *b_up = linear(1, 3);
    lib->lpVtbl->CreateConstantTransition(lib, 1, &hold);
    CHECK("AddTransition", sb->lpVtbl->AddTransition(sb, a, up) == S_OK);
    CHECK("AddTransition after it", sb->lpVtbl->AddTransition(sb, a, hold) == S_OK);
    UI_ANIMATION_KEYFRAME k = NULL;
    CHECK("AddKeyframeAfterTransition", sb->lpVtbl->AddKeyframeAfterTransition(sb, up, &k) == S_OK && k);
    CHECK("AddTransitionAtKeyframe", sb->lpVtbl->AddTransitionAtKeyframe(sb, b, b_up, k) == S_OK);
    CHECK("HoldVariable", sb->lpVtbl->HoldVariable(sb, b) == S_OK);
    UI_ANIMATION_SCHEDULING_RESULT r = 99;
    CHECK("Schedule", sb->lpVtbl->Schedule(sb, 200, &r) == S_OK && r == UI_ANIMATION_SCHEDULING_SUCCEEDED);
    CHECK("Schedule again", sb->lpVtbl->Schedule(sb, 200, &r) == UI_E_STORYBOARD_ACTIVE && r == UI_ANIMATION_SCHEDULING_ALREADY_SCHEDULED);
    CHECK("a transition added once it is scheduled", sb->lpVtbl->AddTransition(sb, a, linear(1, 0)) == UI_E_STORYBOARD_ACTIVE);
    mgr->lpVtbl->Update(mgr, 200.5, NULL);
    CHECK("the first transition", NEAR(value_of(a), 2) && NEAR(value_of(b), 1));
    mgr->lpVtbl->Update(mgr, 201.5, NULL);
    CHECK("the one after it, and the keyframe", NEAR(value_of(a), 4) && NEAR(value_of(b), 2));
    UI_ANIMATION_STORYBOARD_STATUS ss = 99;
    mgr->lpVtbl->Update(mgr, 201.9, NULL);
    CHECK("still playing", sb->lpVtbl->GetStatus(sb, &ss) == S_OK && ss == UI_ANIMATION_STORYBOARD_PLAYING);
    mgr->lpVtbl->Update(mgr, 202.5, NULL);
    CHECK("finished", sb->lpVtbl->GetStatus(sb, &ss) == S_OK && ss == UI_ANIMATION_STORYBOARD_FINISHED &&
                      NEAR(value_of(a), 4) && NEAR(value_of(b), 3));

    /* a keyframe at an offset, and a transition stretched between two */
    IUIAnimationStoryboard *s2 = NULL;
    mgr->lpVtbl->CreateStoryboard(mgr, &s2);
    UI_ANIMATION_KEYFRAME k1 = NULL, k2 = NULL;
    CHECK("AddKeyframeAtOffset", s2->lpVtbl->AddKeyframeAtOffset(s2, UI_ANIMATION_KEYFRAME_STORYBOARD_START, 1, &k1) == S_OK &&
                                 s2->lpVtbl->AddKeyframeAtOffset(s2, k1, 2, &k2) == S_OK);
    CHECK("AddTransitionBetweenKeyframes", s2->lpVtbl->AddTransitionBetweenKeyframes(s2, a, linear(1, 0), k1, k2) == S_OK);
    s2->lpVtbl->Schedule(s2, 300, NULL);
    mgr->lpVtbl->Update(mgr, 300.5, NULL);
    CHECK("before its keyframe", NEAR(value_of(a), 4));
    mgr->lpVtbl->Update(mgr, 302, NULL);
    CHECK("stretched to two seconds", NEAR(value_of(a), 2));
    mgr->lpVtbl->Update(mgr, 303, NULL);
    CHECK("at its end", NEAR(value_of(a), 0));
    s2->lpVtbl->Release(s2);

    /* a repeated part */
    IUIAnimationStoryboard *s3 = NULL;
    mgr->lpVtbl->CreateStoryboard(mgr, &s3);
    IUIAnimationTransition *once = linear(1, 1);
    IUIAnimationVariable *c = variable(0);
    s3->lpVtbl->AddTransition(s3, c, once);
    UI_ANIMATION_KEYFRAME end = NULL;
    s3->lpVtbl->AddKeyframeAfterTransition(s3, once, &end);
    CHECK("RepeatBetweenKeyframes", s3->lpVtbl->RepeatBetweenKeyframes(s3, UI_ANIMATION_KEYFRAME_STORYBOARD_START, end, 3) == S_OK);
    s3->lpVtbl->Schedule(s3, 400, NULL);
    mgr->lpVtbl->Update(mgr, 401.5, NULL);
    CHECK("its second pass", NEAR(value_of(c), 0.5));
    mgr->lpVtbl->Update(mgr, 402.25, NULL);
    CHECK("its third pass", NEAR(value_of(c), 0.25) && s3->lpVtbl->GetStatus(s3, &ss) == S_OK && ss == UI_ANIMATION_STORYBOARD_PLAYING);
    mgr->lpVtbl->Update(mgr, 403.5, NULL);
    CHECK("done after three", NEAR(value_of(c), 1) && s3->lpVtbl->GetStatus(s3, &ss) == S_OK && ss == UI_ANIMATION_STORYBOARD_FINISHED);
    s3->lpVtbl->Release(s3);
    c->lpVtbl->Release(c);
    sb->lpVtbl->Release(sb);
    a->lpVtbl->Release(a);
    b->lpVtbl->Release(b);
}

static void takeover(void)
{
    IUIAnimationVariable *v = variable(0);
    IUIAnimationStoryboard *first = NULL;
    mgr->lpVtbl->CreateStoryboard(mgr, &first);
    first->lpVtbl->AddTransition(first, v, linear(10, 10));
    first->lpVtbl->Schedule(first, 500, NULL);
    mgr->lpVtbl->Update(mgr, 505, NULL);
    CHECK("the first storyboard", NEAR(value_of(v), 5));
    CHECK("a second one takes over", mgr->lpVtbl->ScheduleTransition(mgr, v, linear(1, 0), 505) == S_OK);
    mgr->lpVtbl->Update(mgr, 505.5, NULL);
    UI_ANIMATION_STORYBOARD_STATUS ss = 99;
    CHECK("from where the first left it", NEAR(value_of(v), 2.5));
    CHECK("the first is trimmed", first->lpVtbl->GetStatus(first, &ss) == S_OK && ss == UI_ANIMATION_STORYBOARD_TRUNCATED);
    mgr->lpVtbl->Update(mgr, 507, NULL);
    CHECK("and the second ends it", NEAR(value_of(v), 0));
    first->lpVtbl->Release(first);

    /* abandoned: the value stays where it is */
    IUIAnimationStoryboard *sb = NULL;
    mgr->lpVtbl->CreateStoryboard(mgr, &sb);
    sb->lpVtbl->AddTransition(sb, v, linear(2, 8));
    sb->lpVtbl->Schedule(sb, 600, NULL);
    mgr->lpVtbl->Update(mgr, 601, NULL);
    CHECK("Abandon", sb->lpVtbl->Abandon(sb) == S_OK);
    mgr->lpVtbl->Update(mgr, 603, NULL);
    CHECK("stays where it was", NEAR(value_of(v), 4));
    sb->lpVtbl->Release(sb);

    /* Finish: straight to the end at the next update */
    mgr->lpVtbl->CreateStoryboard(mgr, &sb);
    sb->lpVtbl->AddTransition(sb, v, linear(100, 0));
    sb->lpVtbl->Schedule(sb, 700, NULL);
    CHECK("Finish", sb->lpVtbl->Finish(sb, 0) == S_OK);
    mgr->lpVtbl->Update(mgr, 700.1, NULL);
    CHECK("at its end", NEAR(value_of(v), 0));
    sb->lpVtbl->Release(sb);

    /* paused: nothing moves, and it goes on from there */
    mgr->lpVtbl->ScheduleTransition(mgr, v, linear(2, 2), 800);
    mgr->lpVtbl->Update(mgr, 801, NULL);
    mgr->lpVtbl->Pause(mgr);
    mgr->lpVtbl->Update(mgr, 805, NULL);
    CHECK("Pause", NEAR(value_of(v), 1));
    mgr->lpVtbl->Resume(mgr);
    mgr->lpVtbl->Update(mgr, 805.5, NULL);
    CHECK("Resume", NEAR(value_of(v), 1.5));
    mgr->lpVtbl->Update(mgr, 807, NULL);
    v->lpVtbl->Release(v);
}

static void transitions(void)
{
    IUIAnimationTransition *t = NULL;
    IUIAnimationVariable *v = variable(0);
    double x;

    lib->lpVtbl->CreateAccelerateDecelerateTransition(lib, 1, 1, 0.5, 0.5, &t);
    mgr->lpVtbl->ScheduleTransition(mgr, v, t, 900);
    t->lpVtbl->Release(t);
    mgr->lpVtbl->Update(mgr, 900.25, NULL);
    x = value_of(v);
    CHECK("accelerating", NEAR(x, 0.125));
    mgr->lpVtbl->Update(mgr, 900.5, NULL);
    CHECK("accelerate-decelerate, half way", NEAR(value_of(v), 0.5));
    mgr->lpVtbl->Update(mgr, 901, NULL);

    lib->lpVtbl->CreateCubicTransition(lib, 2, 5, 0, &t);
    mgr->lpVtbl->ScheduleTransition(mgr, v, t, 1000);
    t->lpVtbl->Release(t);
    mgr->lpVtbl->Update(mgr, 1001, NULL);
    CHECK("cubic, half way", NEAR(value_of(v), 3));
    mgr->lpVtbl->Update(mgr, 1002, NULL);
    CHECK("cubic, there", NEAR(value_of(v), 5));

    lib->lpVtbl->CreateInstantaneousTransition(lib, 7, &t);
    mgr->lpVtbl->ScheduleTransition(mgr, v, t, 1100);
    t->lpVtbl->Release(t);
    mgr->lpVtbl->Update(mgr, 1100, NULL);
    CHECK("instantaneous", NEAR(value_of(v), 7));

    lib->lpVtbl->CreateDiscreteTransition(lib, 1, 3, 1, &t);
    mgr->lpVtbl->ScheduleTransition(mgr, v, t, 1200);
    t->lpVtbl->Release(t);
    mgr->lpVtbl->Update(mgr, 1200.5, NULL);
    CHECK("discrete, before its delay", NEAR(value_of(v), 7));
    mgr->lpVtbl->Update(mgr, 1201.5, NULL);
    CHECK("discrete, after it", NEAR(value_of(v), 3));
    mgr->lpVtbl->Update(mgr, 1203, NULL);

    lib->lpVtbl->CreateLinearTransitionFromSpeed(lib, 2, 7, &t);
    CHECK("a speed's duration hangs on where it starts", t->lpVtbl->IsDurationKnown(t) == S_FALSE);
    mgr->lpVtbl->ScheduleTransition(mgr, v, t, 1300);
    t->lpVtbl->Release(t);
    mgr->lpVtbl->Update(mgr, 1301, NULL);
    CHECK("linear from speed", NEAR(value_of(v), 5));
    mgr->lpVtbl->Update(mgr, 1303, NULL);
    CHECK("linear from speed, there", NEAR(value_of(v), 7));

    lib->lpVtbl->CreateSmoothStopTransition(lib, 1, 9, &t);
    mgr->lpVtbl->ScheduleTransition(mgr, v, t, 1400);
    t->lpVtbl->Release(t);
    mgr->lpVtbl->Update(mgr, 1401, NULL);
    CHECK("smooth stop", NEAR(value_of(v), 9));

    lib->lpVtbl->CreateSinusoidalTransitionFromRange(lib, 1, 0, 10, 4, UI_ANIMATION_SLOPE_INCREASING, &t);
    mgr->lpVtbl->ScheduleTransition(mgr, v, t, 1500);
    t->lpVtbl->Release(t);
    mgr->lpVtbl->Update(mgr, 1501, NULL);
    x = value_of(v);
    CHECK("sinusoidal, in its range", NEAR(x, 8));

    IUIAnimationTransitionFactory *fac = NULL;
    CHECK("the transition factory", CoCreateInstance(&CLSID_UIAnimationTransitionFactory, NULL, CLSCTX_INPROC_SERVER,
                                                     &IID_IUIAnimationTransitionFactory, (void **)&fac) == S_OK && fac);
    if (fac) {
        Interp ip = { &g_interp_vtbl, 1, 0, 0, 2 };
        CHECK("CreateTransition", fac->lpVtbl->CreateTransition(fac, (IUIAnimationInterpolator *)&ip, &t) == S_OK && t);
        CHECK("it keeps the interpolator", ip.ref == 2);
        mgr->lpVtbl->Update(mgr, 1600, NULL);
        double start = value_of(v);
        mgr->lpVtbl->ScheduleTransition(mgr, v, t, 1600);
        CHECK("the interpolator starts from the variable", NEAR(ip.v0, start));
        mgr->lpVtbl->Update(mgr, 1601, NULL);
        CHECK("the interpolator's value", NEAR(value_of(v), start + 50));
        mgr->lpVtbl->Update(mgr, 1603, NULL);
        CHECK("the interpolator's final value", NEAR(value_of(v), start + 100));
        t->lpVtbl->Release(t);
        CHECK("and lets it go", ip.ref == 1);
        fac->lpVtbl->Release(fac);
    }

    /* integers: rounding, and bounds */
    IUIAnimationVariable *r = variable(2.5);
    INT32 i = 0;
    CHECK("rounds to nearest", r->lpVtbl->GetIntegerValue(r, &i) == S_OK && i == 3);
    r->lpVtbl->SetRoundingMode(r, UI_ANIMATION_ROUNDING_FLOOR);
    CHECK("rounds down", r->lpVtbl->GetIntegerValue(r, &i) == S_OK && i == 2);
    r->lpVtbl->SetRoundingMode(r, UI_ANIMATION_ROUNDING_CEILING);
    CHECK("rounds up", r->lpVtbl->GetIntegerValue(r, &i) == S_OK && i == 3);
    CHECK("a rounding mode that isn't", r->lpVtbl->SetRoundingMode(r, 7) == E_INVALIDARG);
    r->lpVtbl->SetUpperBound(r, 4);
    mgr->lpVtbl->ScheduleTransition(mgr, r, linear(1, 10), 1700);
    mgr->lpVtbl->Update(mgr, 1701, NULL);
    CHECK("held to its upper bound", NEAR(value_of(r), 4));
    r->lpVtbl->Release(r);
    v->lpVtbl->Release(v);
}

/* the timer updates the manager on its own while it is busy */
static void timer(void)
{
    IUIAnimationTimer *tm = NULL;
    CHECK("the timer", CoCreateInstance(&CLSID_UIAnimationTimer, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAnimationTimer,
                                        (void **)&tm) == S_OK && tm);
    if (!tm) return;
    UI_ANIMATION_SECONDS a = 0, b = 0;
    tm->lpVtbl->GetTime(tm, &a);
    Sleep(20);
    tm->lpVtbl->GetTime(tm, &b);
    CHECK("its time goes on", b > a);
    CHECK("not enabled at first", tm->lpVtbl->IsEnabled(tm) == S_FALSE);
    IUnknown *upd = NULL;
    CHECK("the manager is an update handler",
          mgr->lpVtbl->QueryInterface(mgr, &IID_IUIAnimationTimerUpdateHandler, (void **)&upd) == S_OK && upd);
    CHECK("SetTimerUpdateHandler", tm->lpVtbl->SetTimerUpdateHandler(tm, upd, UI_ANIMATION_IDLE_BEHAVIOR_DISABLE) == S_OK);
    CHECK("Enable", tm->lpVtbl->Enable(tm) == S_OK && tm->lpVtbl->IsEnabled(tm) == S_OK);

    /* (the manager's time goes on from the timer's now) */
    IUIAnimationManager *m2 = NULL;
    CoCreateInstance(&CLSID_UIAnimationManager, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAnimationManager, (void **)&m2);
    IUnknown *upd2 = NULL;
    m2->lpVtbl->QueryInterface(m2, &IID_IUIAnimationTimerUpdateHandler, (void **)&upd2);
    tm->lpVtbl->SetTimerUpdateHandler(tm, upd2, UI_ANIMATION_IDLE_BEHAVIOR_DISABLE);
    IUIAnimationVariable *v = NULL;
    m2->lpVtbl->CreateAnimationVariable(m2, 0, &v);
    tm->lpVtbl->GetTime(tm, &a);
    m2->lpVtbl->ScheduleTransition(m2, v, linear(0.3, 1), a);
    double x = 0;
    for (int i = 0; i < 300 && x < 1; i++) { Sleep(10); v->lpVtbl->GetValue(v, &x); }
    CHECK("the timer moved it there", NEAR(x, 1));
    UI_ANIMATION_MANAGER_STATUS st = 99;
    for (int i = 0; i < 100 && st != UI_ANIMATION_MANAGER_IDLE; i++) { Sleep(10); m2->lpVtbl->GetStatus(m2, &st); }
    CHECK("and the manager is idle", st == UI_ANIMATION_MANAGER_IDLE);
    CHECK("Disable", tm->lpVtbl->Disable(tm) == S_OK && tm->lpVtbl->IsEnabled(tm) == S_FALSE);
    tm->lpVtbl->SetTimerUpdateHandler(tm, NULL, UI_ANIMATION_IDLE_BEHAVIOR_CONTINUE);
    v->lpVtbl->Release(v);
    upd2->lpVtbl->Release(upd2);
    m2->lpVtbl->Shutdown(m2);
    CHECK("nothing after Shutdown", m2->lpVtbl->CreateAnimationVariable(m2, 0, &v) == E_UNEXPECTED);
    m2->lpVtbl->Release(m2);
    upd->lpVtbl->Release(upd);
    tm->lpVtbl->Release(tm);
}

int main(void)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HRESULT hr = CoCreateInstance(&CLSID_UIAnimationManager, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAnimationManager, (void **)&mgr);
    CHECK("the manager", hr == S_OK && mgr);
    hr = CoCreateInstance(&CLSID_UIAnimationTransitionLibrary, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAnimationTransitionLibrary,
                          (void **)&lib);
    CHECK("the transition library", hr == S_OK && lib);
    if (mgr && lib) {
        first_transition();
        a_storyboard();
        takeover();
        transitions();
        timer();
        CHECK("Shutdown", mgr->lpVtbl->Shutdown(mgr) == S_OK);
        lib->lpVtbl->Release(lib);
        mgr->lpVtbl->Release(mgr);
    }
    CoUninitialize();
    printf("animtest: %d passed, %d failed\n", pass, fail);
    return fail ? 1 : 0;
}
