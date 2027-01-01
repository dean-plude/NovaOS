/*
 * uianimation.dll — the Windows Animation Manager (UIAnimation.h, version 1)
 *
 * The animation manager (CLSID_UIAnimationManager) keeps animation
 * variables, each a double with its integer view, and the storyboards that
 * animate them; the transition library (CLSID_UIAnimationTransitionLibrary)
 * makes the standard transitions (instantaneous, constant, discrete,
 * linear, sinusoidal, accelerate-decelerate, reversal, cubic, smooth stop,
 * parabolic); the transition factory (CLSID_UIAnimationTransitionFactory)
 * makes a transition from a program's own interpolator; the animation timer
 * (CLSID_UIAnimationTimer) tells the time and, with an update handler (the
 * manager's IUIAnimationTimerUpdateHandler), updates the manager from a
 * thread of its own about 60 times a second while it is busy.
 *
 * A storyboard's transitions are laid out on keyframes (its start, an
 * offset from another keyframe, the end of a transition) when it is
 * scheduled, each starting from the value (and velocity) the variable has
 * there.  A storyboard that animates a variable another storyboard is
 * animating takes it over from where it is, as if the other one had been
 * trimmed; there is no priority comparison, so scheduling always succeeds.
 * Update(timeNow) moves every storyboard on to timeNow and calls the
 * variables' change handlers and the manager's event handler (busy, idle).
 *
 * Not here: the version 2 interfaces (vector variables, IUIAnimationManager2),
 * priority comparisons and the longest acceptable delay (taken, not used).
 */
#include <windows.h>
#include <objbase.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#ifndef CLASS_E_NOAGGREGATION
#define CLASS_E_NOAGGREGATION ((HRESULT)0x80040110L)
#endif
#ifndef CLASS_E_CLASSNOTAVAILABLE
#define CLASS_E_CLASSNOTAVAILABLE ((HRESULT)0x80040111L)
#endif

int _fltused = 0x9875;

#define EXPORT __declspec(dllexport)
#define M(ret) static ret STDMETHODCALLTYPE

typedef double SECS;                                  /* UI_ANIMATION_SECONDS */

/* the classes and interfaces (UIAnimation.h) */
static const GUID CLSID_Manager   = { 0x4C1FC63A, 0x695C, 0x47E8, { 0xA3, 0x39, 0x1A, 0x19, 0x4B, 0xE3, 0xD0, 0xB8 } };
static const GUID CLSID_Library   = { 0x1D6322AD, 0xAA85, 0x4EF5, { 0xA8, 0x28, 0x86, 0xD7, 0x10, 0x67, 0xD1, 0x45 } };
static const GUID CLSID_Factory   = { 0x8A9B1CDD, 0xFCD7, 0x419C, { 0x8B, 0x44, 0x42, 0xFD, 0x17, 0xDB, 0x18, 0x87 } };
static const GUID CLSID_Timer     = { 0xBFCD4A0C, 0x06B6, 0x4384, { 0xB7, 0x68, 0x0D, 0xAA, 0x79, 0x2C, 0x38, 0x0E } };
static const GUID IID_Manager_    = { 0x9169896C, 0xAC8D, 0x4E7D, { 0x94, 0xE5, 0x67, 0xFA, 0x4D, 0xC2, 0xF2, 0xE8 } };
static const GUID IID_Variable_   = { 0x8CEEB155, 0x2849, 0x4CE5, { 0x94, 0x48, 0x91, 0xFF, 0x70, 0xE1, 0xE4, 0xD9 } };
static const GUID IID_Storyboard_ = { 0xA8FF128F, 0x9BF9, 0x4AF1, { 0x9E, 0x67, 0xE5, 0xE4, 0x10, 0xDE, 0xFB, 0x84 } };
static const GUID IID_Transition_ = { 0xDC6CE252, 0xF731, 0x41CF, { 0xB6, 0x10, 0x61, 0x4B, 0x6C, 0xA0, 0x49, 0xAD } };
static const GUID IID_Library_    = { 0xCA5A14B1, 0xD24F, 0x48B8, { 0x8F, 0xE4, 0xC7, 0x81, 0x69, 0xBA, 0x95, 0x4E } };
static const GUID IID_Factory_    = { 0xFCD91E03, 0x3E3B, 0x45AD, { 0xBB, 0xB1, 0x6D, 0xFC, 0x81, 0x53, 0x74, 0x3D } };
static const GUID IID_Timer_      = { 0x6B0EFAD1, 0xA053, 0x41D6, { 0x90, 0x85, 0x33, 0xA6, 0x89, 0x14, 0x46, 0x65 } };
static const GUID IID_TimerUpdateHandler_ = { 0x195509B7, 0x5D5E, 0x4E3E, { 0xB2, 0x78, 0xEE, 0x37, 0x59, 0xB3, 0x67, 0xAD } };
static const GUID IID_Unknown_    = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID IID_ClassFactory_ = { 0x00000001, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

#define UI_E_STORYBOARD_ACTIVE          ((HRESULT)0x802A0001)
#define UI_E_STORYBOARD_NOT_PLAYING     ((HRESULT)0x802A0002)
#define UI_E_START_KEYFRAME_AFTER_END   ((HRESULT)0x802A0003)
#define UI_E_END_KEYFRAME_NOT_DETERMINED ((HRESULT)0x802A0004)
#define UI_E_LOOPS_OVERLAP              ((HRESULT)0x802A0005)
#define UI_E_TRANSITION_ALREADY_USED    ((HRESULT)0x802A0006)
#define UI_E_TRANSITION_NOT_IN_STORYBOARD ((HRESULT)0x802A0007)
#define UI_E_TIME_BEFORE_LAST_UPDATE    ((HRESULT)0x802A0009)
#define UI_E_TIMER_CLIENT_ALREADY_CONNECTED ((HRESULT)0x802A000A)
#define UI_E_VALUE_NOT_DETERMINED       ((HRESULT)0x802A000C)
#define UI_E_SHUTDOWN                   E_UNEXPECTED

enum { UPDATE_NO_CHANGE = 0, UPDATE_VARIABLES_CHANGED = 1 };
enum { MANAGER_IDLE = 0, MANAGER_BUSY = 1 };
enum { MODE_DISABLED = 0, MODE_SYSTEM_DEFAULT = 1, MODE_ENABLED = 2 };
enum { ROUND_NEAREST = 0, ROUND_FLOOR = 1, ROUND_CEILING = 2 };
enum { SCHEDULE_UNEXPECTED_FAILURE = 0, SCHEDULE_INSUFFICIENT_PRIORITY = 1, SCHEDULE_ALREADY_SCHEDULED = 2,
       SCHEDULE_SUCCEEDED = 3, SCHEDULE_DEFERRED = 4 };
enum { SB_BUILDING = 0, SB_SCHEDULED = 1, SB_CANCELLED = 2, SB_PLAYING = 3, SB_TRUNCATED = 4, SB_FINISHED = 5,
       SB_READY = 6, SB_INSUFFICIENT_PRIORITY = 7 };
enum { SLOPE_INCREASING = 0, SLOPE_DECREASING = 1 };
enum { IDLE_CONTINUE = 0, IDLE_DISABLE = 1 };
#define REPEAT_INDEFINITELY (-1)

typedef struct Mgr Mgr;
typedef struct Var Var;
typedef struct Sb Sb;
typedef struct Tr Tr;

/* the program's objects this calls */
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *OnManagerStatusChanged)(void *, int, int); } MgrHandlerVtbl;
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *OnValueChanged)(void *, void *, void *, double, double); } VarHandlerVtbl;
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *OnIntegerValueChanged)(void *, void *, void *, INT32, INT32); } IntHandlerVtbl;
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *OnStoryboardStatusChanged)(void *, void *, int, int);
    HRESULT (STDMETHODCALLTYPE *OnStoryboardUpdated)(void *, void *); } SbHandlerVtbl;
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *SetInitialValueAndVelocity)(void *, double, double);
    HRESULT (STDMETHODCALLTYPE *SetDuration)(void *, SECS);
    HRESULT (STDMETHODCALLTYPE *GetDuration)(void *, SECS *);
    HRESULT (STDMETHODCALLTYPE *GetFinalValue)(void *, double *);
    HRESULT (STDMETHODCALLTYPE *InterpolateValue)(void *, SECS, double *);
    HRESULT (STDMETHODCALLTYPE *InterpolateVelocity)(void *, SECS, double *);
    HRESULT (STDMETHODCALLTYPE *GetDependencies)(void *, int *, int *, int *); } InterpVtbl;
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *OnUpdate)(void *, SECS, int *);
    HRESULT (STDMETHODCALLTYPE *SetTimerClientEventHandler)(void *, void *);
    HRESULT (STDMETHODCALLTYPE *ClearTimerClientEventHandler)(void *); } UpdHandlerVtbl;
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *OnTimerClientStatusChanged)(void *, int, int); } ClientHandlerVtbl;
typedef struct { IUnknownVtbl u;
    HRESULT (STDMETHODCALLTYPE *OnPreUpdate)(void *);
    HRESULT (STDMETHODCALLTYPE *OnPostUpdate)(void *);
    HRESULT (STDMETHODCALLTYPE *OnRenderingTooSlow)(void *, UINT32); } TimerHandlerVtbl;

#define VT(obj, T) (*(const T **)(obj))
static void add_ref(void *o)  { if (o) VT(o, IUnknownVtbl)->AddRef(o); }
static void release(void *o)  { if (o) VT(o, IUnknownVtbl)->Release(o); }
static void set_ref(void **slot, void *o) { add_ref(o); release(*slot); *slot = o; }
static BOOL same(const GUID *a, const GUID *b) { return memcmp(a, b, sizeof(GUID)) == 0; }

static void *alloc0(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void mfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static void *grow(void *p, UINT *cap, UINT n, size_t each)
{
    if (n < *cap) return p;
    UINT c = *cap ? *cap * 2 : 8;
    void *q = p ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, c * each)
                : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, c * each);
    if (q) *cap = c;
    return q;
}

static LONG g_objects;                                  /* for DllCanUnloadNow */

/* =======================================================================
 * Transitions
 * ===================================================================== */
enum { T_INSTANT, T_CONSTANT, T_DISCRETE, T_LINEAR, T_LINEAR_SPEED, T_SIN_VELOCITY, T_SIN_RANGE, T_ACCEL_DECEL,
       T_REVERSAL, T_CUBIC, T_SMOOTH_STOP, T_PARABOLIC, T_CUSTOM };

struct Tr {
    const void *vtbl;
    LONG ref;
    int kind;
    double p[5];                     /* the transition's parameters, as given */
    void *interp;                    /* T_CUSTOM: the program's IUIAnimationInterpolator */
    BOOL used;                       /* in a storyboard already */
    BOOL set_value, set_vel;         /* SetInitialValue / SetInitialVelocity */
    double init_value, init_vel;
    /* laid out: */
    double v0, u0;                   /* where it starts */
    SECS dur, natural;               /* its duration (forced between keyframes), its own */
    double final;
    double a, b, c, d;               /* what the value is made of (per kind) */
};

#define TWO_PI 6.283185307179586

/* @t as the time in the transition's own duration (between keyframes it may
 * be stretched or squeezed) */
static SECS own_time(const Tr *t, SECS s)
{
    if (s <= 0) return 0;
    if (t->dur <= 0) return t->natural;
    if (s >= t->dur) return t->natural;
    return t->dur == t->natural ? s : s * t->natural / t->dur;
}

/* its value at @s seconds into it */
static double tr_value(Tr *t, SECS s)
{
    SECS x = own_time(t, s);
    if (s >= t->dur) return t->final;
    switch (t->kind) {
    case T_INSTANT: return t->final;
    case T_CONSTANT: return t->v0;
    case T_DISCRETE: return x < t->p[0] ? t->v0 : t->p[1];
    case T_LINEAR: case T_LINEAR_SPEED:
        return t->natural > 0 ? t->v0 + (t->final - t->v0) * x / t->natural : t->final;
    case T_SIN_VELOCITY: return t->v0 + t->a * sin(TWO_PI * x / t->p[1]);
    case T_SIN_RANGE: return t->a + t->b * sin(TWO_PI * x / t->p[3] + t->c);
    case T_ACCEL_DECEL: {            /* a: speed at the top, b: time accelerating, c: time decelerating */
        SECS T = t->natural;
        if (x < t->b) return t->v0 + 0.5 * t->a / t->b * x * x;
        double up = 0.5 * t->a * t->b;
        if (x <= T - t->c) return t->v0 + up + t->a * (x - t->b);
        SECS r = T - x;
        return t->final - 0.5 * t->a / t->c * r * r;
    }
    case T_REVERSAL: return t->v0 + t->u0 * x * (1 - x / t->natural);
    case T_CUBIC: case T_SMOOTH_STOP:    /* v0 + a x + b x^2 + c x^3 */
        return t->v0 + x * (t->a + x * (t->b + x * t->c));
    case T_PARABOLIC: return t->v0 + t->u0 * x + 0.5 * t->p[2] * x * x;
    case T_CUSTOM: {
        double v = t->final;
        if (t->interp) VT(t->interp, InterpVtbl)->InterpolateValue(t->interp, s, &v);
        return v;
    }
    }
    return t->final;
}

/* its velocity at @s seconds into it */
static double tr_velocity(Tr *t, SECS s)
{
    if (s >= t->dur || s < 0) return 0;
    double k = t->dur > 0 && t->natural > 0 ? t->natural / t->dur : 1;
    SECS x = own_time(t, s);
    switch (t->kind) {
    case T_LINEAR: case T_LINEAR_SPEED:
        return t->natural > 0 ? k * (t->final - t->v0) / t->natural : 0;
    case T_SIN_VELOCITY: return k * t->a * TWO_PI / t->p[1] * cos(TWO_PI * x / t->p[1]);
    case T_SIN_RANGE: return k * t->b * TWO_PI / t->p[3] * cos(TWO_PI * x / t->p[3] + t->c);
    case T_ACCEL_DECEL: {
        SECS T = t->natural;
        if (x < t->b) return k * t->a * x / t->b;
        if (x <= T - t->c) return k * t->a;
        return k * t->a * (T - x) / t->c;
    }
    case T_REVERSAL: return k * t->u0 * (1 - 2 * x / t->natural);
    case T_CUBIC: case T_SMOOTH_STOP: return k * (t->a + x * (2 * t->b + 3 * x * t->c));
    case T_PARABOLIC: return k * (t->u0 + t->p[2] * x);
    case T_CUSTOM: {
        double v = 0;
        if (t->interp) VT(t->interp, InterpVtbl)->InterpolateVelocity(t->interp, s, &v);
        return v;
    }
    }
    return 0;
}

/* a cubic from (v0, u0) to (v1, u1) in @T seconds */
static void cubic(Tr *t, double v1, double u1, SECS T)
{
    double D = v1 - t->v0;
    t->a = t->u0;
    t->b = (3 * D - (2 * t->u0 + u1) * T) / (T * T);
    t->c = ((t->u0 + u1) * T - 2 * D) / (T * T * T);
}

/* Lay @t out starting from @v0 at velocity @u0; @forced (>= 0): it must last
 * that long (between two keyframes) */
static HRESULT tr_layout(Tr *t, double v0, double u0, SECS forced)
{
    t->v0 = t->set_value ? t->init_value : v0;
    t->u0 = t->set_vel ? t->init_vel : u0;
    double *p = t->p;
    switch (t->kind) {
    case T_INSTANT: t->natural = 0; t->final = p[0]; break;
    case T_CONSTANT: t->natural = p[0]; t->final = t->v0; break;
    case T_DISCRETE: t->natural = p[0] + p[2]; t->final = p[1]; break;
    case T_LINEAR: t->natural = p[0]; t->final = p[1]; break;
    case T_LINEAR_SPEED: t->natural = p[0] > 0 ? fabs(p[1] - t->v0) / p[0] : 0; t->final = p[1]; break;
    case T_SIN_VELOCITY:               /* p: duration, period */
        t->natural = p[0];
        t->a = t->u0 * p[1] / TWO_PI;
        t->final = t->v0 + t->a * sin(TWO_PI * p[0] / p[1]);
        break;
    case T_SIN_RANGE: {                /* p: duration, minimum, maximum, period, slope */
        t->natural = p[0];
        t->a = (p[1] + p[2]) / 2;      /* the middle, the amplitude and the phase it starts at */
        t->b = (p[2] - p[1]) / 2;
        double s = t->b > 0 ? (t->v0 - t->a) / t->b : 0;
        if (s > 1) s = 1;
        if (s < -1) s = -1;
        t->c = asin(s);
        if ((int)p[4] == SLOPE_DECREASING) t->c = 3.141592653589793 - t->c;
        t->final = t->a + t->b * sin(TWO_PI * p[0] / p[3] + t->c);
        break;
    }
    case T_ACCEL_DECEL: {              /* p: duration, final, acceleration ratio, deceleration ratio */
        t->natural = p[0];
        t->final = p[1];
        t->b = p[0] * p[2];
        t->c = p[0] * p[3];
        double span = p[0] - t->b / 2 - t->c / 2;
        t->a = span > 0 ? (p[1] - t->v0) / span : 0;
        break;
    }
    case T_REVERSAL: t->natural = p[0]; t->final = t->v0; break;
    case T_CUBIC: t->natural = p[0]; t->final = p[1]; if (p[0] > 0) cubic(t, p[1], p[2], p[0]); break;
    case T_SMOOTH_STOP: {              /* p: longest duration, final */
        double D = p[1] - t->v0;
        SECS T = p[0];
        if (t->u0 != 0 && D / t->u0 > 0 && 2 * D / t->u0 < T) T = 2 * D / t->u0;   /* (it stops on its own sooner) */
        t->natural = D == 0 && t->u0 == 0 ? 0 : T;
        t->final = p[1];
        if (t->natural > 0) cubic(t, p[1], 0, t->natural);
        break;
    }
    case T_PARABOLIC: {                /* p: final, final velocity, acceleration */
        t->final = p[0];
        SECS T = p[2] != 0 ? (p[1] - t->u0) / p[2] : -1;
        if (T > 0) {
            t->natural = T;
            t->final = t->v0 + t->u0 * T + 0.5 * p[2] * T * T;
        } else
            t->natural = 0;
        break;
    }
    case T_CUSTOM: {
        const InterpVtbl *v = VT(t->interp, InterpVtbl);
        HRESULT hr = v->SetInitialValueAndVelocity(t->interp, t->v0, t->u0);
        if (FAILED(hr)) return hr;
        if (forced >= 0) v->SetDuration(t->interp, forced);
        SECS d = 0;
        if (FAILED(hr = v->GetDuration(t->interp, &d))) return hr;
        if (FAILED(hr = v->GetFinalValue(t->interp, &t->final))) return hr;
        t->natural = t->dur = d < 0 ? 0 : d;
        return S_OK;
    }
    }
    if (t->natural < 0) t->natural = 0;
    t->dur = forced >= 0 ? forced : t->natural;
    return S_OK;
}

static const void *g_tr_vtbl;

static Tr *tr_of(void *o) { return o && *(const void **)o == g_tr_vtbl ? (Tr *)o : NULL; }

M(HRESULT) tr_qi(Tr *t, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_) || same(riid, &IID_Transition_)) { *ppv = t; add_ref(t); return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
M(ULONG) tr_addref(Tr *t) { return (ULONG)InterlockedIncrement(&t->ref); }
M(ULONG) tr_release(Tr *t)
{
    LONG r = InterlockedDecrement(&t->ref);
    if (!r) { release(t->interp); mfree(t); InterlockedDecrement(&g_objects); }
    return (ULONG)r;
}
M(HRESULT) tr_set_value(Tr *t, double v) { t->set_value = TRUE; t->init_value = v; return S_OK; }
M(HRESULT) tr_set_velocity(Tr *t, double v) { t->set_vel = TRUE; t->init_vel = v; return S_OK; }
/* its duration is known when it doesn't hang on where it starts, or where it starts is set */
static BOOL tr_known(Tr *t)
{
    return t->set_value || (t->kind != T_LINEAR_SPEED && t->kind != T_SMOOTH_STOP && t->kind != T_PARABOLIC &&
                            t->kind != T_CUSTOM);
}
M(HRESULT) tr_is_known(Tr *t) { return tr_known(t) ? S_OK : S_FALSE; }
M(HRESULT) tr_get_duration(Tr *t, SECS *d)
{
    if (!d) return E_POINTER;
    if (!tr_known(t)) return UI_E_VALUE_NOT_DETERMINED;
    if (t->kind == T_CUSTOM) {                            /* (the interpolator says, from where it starts) */
        HRESULT hr = tr_layout(t, t->init_value, t->init_vel, -1);
        if (FAILED(hr)) return hr;
        *d = t->natural;
        return S_OK;
    }
    Tr tmp = *t;
    tr_layout(&tmp, t->init_value, t->init_vel, -1);
    *d = tmp.natural;
    return S_OK;
}
static const struct {
    void *qi, *addref, *release, *set_value, *set_velocity, *is_known, *get_duration;
} g_tr_methods = { tr_qi, tr_addref, tr_release, tr_set_value, tr_set_velocity, tr_is_known, tr_get_duration };
static const void *g_tr_vtbl = &g_tr_methods;

static HRESULT new_tr(int kind, const double *p, int np, void *interp, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    Tr *t = alloc0(sizeof *t);
    if (!t) return E_OUTOFMEMORY;
    t->vtbl = g_tr_vtbl;
    t->ref = 1;
    t->kind = kind;
    for (int i = 0; i < np; i++) t->p[i] = p[i];
    if (interp) { t->interp = interp; add_ref(interp); }
    InterlockedIncrement(&g_objects);
    *out = t;
    return S_OK;
}

/* ---- the transition library ---- */
typedef struct { const void *vtbl; LONG ref; } Lib;

M(HRESULT) lib_qi(Lib *l, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_) || same(riid, &IID_Library_)) { *ppv = l; add_ref(l); return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
M(ULONG) lib_addref(Lib *l) { return (ULONG)InterlockedIncrement(&l->ref); }
M(ULONG) lib_release(Lib *l)
{
    LONG r = InterlockedDecrement(&l->ref);
    if (!r) { mfree(l); InterlockedDecrement(&g_objects); }
    return (ULONG)r;
}
#define BAD(x) ((x) < 0 || isnan(x))
M(HRESULT) lib_instant(Lib *l, double final, void **out)
{ (void)l; double p[] = { final }; return new_tr(T_INSTANT, p, 1, NULL, out); }
M(HRESULT) lib_constant(Lib *l, SECS dur, void **out)
{ (void)l; if (BAD(dur)) return E_INVALIDARG; double p[] = { dur }; return new_tr(T_CONSTANT, p, 1, NULL, out); }
M(HRESULT) lib_discrete(Lib *l, SECS delay, double final, SECS hold, void **out)
{
    (void)l;
    if (BAD(delay) || BAD(hold)) return E_INVALIDARG;
    double p[] = { delay, final, hold };
    return new_tr(T_DISCRETE, p, 3, NULL, out);
}
M(HRESULT) lib_linear(Lib *l, SECS dur, double final, void **out)
{ (void)l; if (BAD(dur)) return E_INVALIDARG; double p[] = { dur, final }; return new_tr(T_LINEAR, p, 2, NULL, out); }
M(HRESULT) lib_linear_speed(Lib *l, double speed, double final, void **out)
{ (void)l; if (!(speed > 0)) return E_INVALIDARG; double p[] = { speed, final }; return new_tr(T_LINEAR_SPEED, p, 2, NULL, out); }
M(HRESULT) lib_sin_velocity(Lib *l, SECS dur, SECS period, void **out)
{
    (void)l;
    if (BAD(dur) || !(period > 0)) return E_INVALIDARG;
    double p[] = { dur, period };
    return new_tr(T_SIN_VELOCITY, p, 2, NULL, out);
}
M(HRESULT) lib_sin_range(Lib *l, SECS dur, double lo, double hi, SECS period, int slope, void **out)
{
    (void)l;
    if (BAD(dur) || !(period > 0) || hi < lo) return E_INVALIDARG;
    double p[] = { dur, lo, hi, period, (double)slope };
    return new_tr(T_SIN_RANGE, p, 5, NULL, out);
}
M(HRESULT) lib_accel_decel(Lib *l, SECS dur, double final, double accel, double decel, void **out)
{
    (void)l;
    if (BAD(dur) || accel < 0 || decel < 0 || accel + decel > 1) return E_INVALIDARG;
    double p[] = { dur, final, accel, decel };
    return new_tr(T_ACCEL_DECEL, p, 4, NULL, out);
}
M(HRESULT) lib_reversal(Lib *l, SECS dur, void **out)
{ (void)l; if (BAD(dur)) return E_INVALIDARG; double p[] = { dur }; return new_tr(T_REVERSAL, p, 1, NULL, out); }
M(HRESULT) lib_cubic(Lib *l, SECS dur, double final, double final_vel, void **out)
{
    (void)l;
    if (BAD(dur)) return E_INVALIDARG;
    double p[] = { dur, final, final_vel };
    return new_tr(T_CUBIC, p, 3, NULL, out);
}
M(HRESULT) lib_smooth_stop(Lib *l, SECS maxdur, double final, void **out)
{ (void)l; if (BAD(maxdur)) return E_INVALIDARG; double p[] = { maxdur, final }; return new_tr(T_SMOOTH_STOP, p, 2, NULL, out); }
M(HRESULT) lib_parabolic(Lib *l, double final, double final_vel, double accel, void **out)
{
    (void)l;
    double p[] = { final, final_vel, accel };
    return new_tr(T_PARABOLIC, p, 3, NULL, out);
}
static const struct {
    void *qi, *addref, *release;
    void *instant, *constant, *discrete, *linear, *linear_speed, *sin_velocity, *sin_range, *accel_decel,
         *reversal, *cubic, *smooth_stop, *parabolic;
} g_lib_vtbl = { lib_qi, lib_addref, lib_release, lib_instant, lib_constant, lib_discrete, lib_linear,
                 lib_linear_speed, lib_sin_velocity, lib_sin_range, lib_accel_decel, lib_reversal, lib_cubic,
                 lib_smooth_stop, lib_parabolic };

/* ---- the transition factory ---- */
typedef struct { const void *vtbl; LONG ref; } Fac;

M(HRESULT) fac_qi(Fac *f, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_) || same(riid, &IID_Factory_)) { *ppv = f; add_ref(f); return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
M(ULONG) fac_addref(Fac *f) { return (ULONG)InterlockedIncrement(&f->ref); }
M(ULONG) fac_release(Fac *f)
{
    LONG r = InterlockedDecrement(&f->ref);
    if (!r) { mfree(f); InterlockedDecrement(&g_objects); }
    return (ULONG)r;
}
M(HRESULT) fac_create(Fac *f, void *interp, void **out)
{
    (void)f;
    if (!interp) return E_POINTER;
    return new_tr(T_CUSTOM, NULL, 0, interp, out);
}
static const struct { void *qi, *addref, *release, *create; } g_fac_vtbl = { fac_qi, fac_addref, fac_release, fac_create };

/* =======================================================================
 * The manager, its variables and storyboards
 * ===================================================================== */
struct Var {
    const void *vtbl;
    LONG ref;
    Mgr *mgr;                        /* (its manager keeps a list, not a reference) */
    Var *next;
    double value, prev;
    double lower, upper;
    BOOL has_lower, has_upper;
    int rounding;
    Sb *sb;                          /* the storyboard animating it (weak: the manager keeps it) */
    void *handler, *int_handler;
    IUnknown *tag;
    UINT32 tag_id;
    BOOL tagged;
};

/* a keyframe: the storyboard's start, an offset from another, or the end of a transition */
typedef struct Kf {
    int kind;                        /* 0 start, 1 offset, 2 after an entry */
    struct Kf *base;
    SECS off;
    int entry;
    struct Kf *next;
    SECS t;                          /* laid out */
    int state;                       /* 0 not yet, 1 laying out, 2 laid out */
} Kf;
#define KF_START ((Kf *)(LONG_PTR)-1)

typedef struct {
    Var *var;
    Tr *tr;
    Kf *start, *end;                 /* end: only between two keyframes */
    SECS t0, t1;                     /* laid out: when it starts and ends, into the storyboard */
    double sv, su;                   /* its variable's value and velocity when the storyboard starts */
    int state;
} Entry;

struct Sb {
    const void *vtbl;
    LONG ref;
    Mgr *mgr;
    Sb *next;                        /* in the manager's list while it is scheduled */
    Entry *e;
    UINT ne, cap;
    Var **holds;
    UINT nholds, holds_cap;
    Kf *kfs;
    int status;
    SECS start;                      /* when it started (the manager's time) */
    SECS dur;                        /* laid out, one pass through its loop */
    Kf *rk1, *rk2;                   /* the part it repeats */
    INT32 repeats;
    SECS rt1, rlen;
    BOOL finish;                     /* Finish: jump to the end at the next update */
    SECS delay;
    IUnknown *tag;
    UINT32 tag_id;
    BOOL tagged;
    void *handler;
};

struct Mgr {
    const void *vtbl;
    const void *upd_vtbl;            /* IUIAnimationTimerUpdateHandler */
    LONG ref;
    CRITICAL_SECTION lock;
    Var *vars;
    Sb *sbs;
    SECS now;
    BOOL started;                    /* an update has set the time */
    int status, mode;
    BOOL paused, shut;
    void *handler;
    void *client;                    /* the timer's client event handler */
};

static const void *g_var_vtbl, *g_sb_vtbl;
static Var *var_of(void *o) { return o && *(const void **)o == g_var_vtbl ? (Var *)o : NULL; }
static Mgr *mgr_of_upd(void *o) { return (Mgr *)((char *)o - offsetof(Mgr, upd_vtbl)); }

static double clamp(Var *v, double x)
{
    if (v->has_lower && x < v->lower) x = v->lower;
    if (v->has_upper && x > v->upper) x = v->upper;
    return x;
}
static INT32 to_int(Var *v, double x)
{
    double r = v->rounding == ROUND_FLOOR ? floor(x) : v->rounding == ROUND_CEILING ? ceil(x) : floor(x + 0.5);
    if (r > 2147483647.0) return 0x7FFFFFFF;
    if (r < -2147483648.0) return (INT32)0x80000000;
    return (INT32)r;
}

/* ---- laying a storyboard out ---- */
static HRESULT lay_entry(Sb *s, UINT i);

static HRESULT kf_time(Sb *s, Kf *k, SECS *t)
{
    if (k == KF_START || !k) { *t = 0; return S_OK; }
    if (k->state == 2) { *t = k->t; return S_OK; }
    if (k->state == 1) return UI_E_END_KEYFRAME_NOT_DETERMINED;       /* (a loop in the keyframes) */
    k->state = 1;
    HRESULT hr = S_OK;
    if (k->kind == 1) {
        SECS b;
        if (SUCCEEDED(hr = kf_time(s, k->base, &b))) k->t = b + k->off;
    } else if (k->kind == 2) {
        UINT i = (UINT)k->entry;
        if (s->e[i].state != 2) hr = lay_entry(s, i);
        if (SUCCEEDED(hr)) k->t = s->e[i].t1;
    } else
        k->t = 0;
    k->state = SUCCEEDED(hr) ? 2 : 0;
    *t = k->t;
    return hr;
}

/* @var's value (and velocity) at @t into @s, from the entries laid out so far */
static double laid_value(Sb *s, Var *var, SECS t, double before, double *vel)
{
    double v = before;
    SECS best = -1;
    *vel = 0;
    for (UINT i = 0; i < s->ne; i++) {
        Entry *e = &s->e[i];
        if (e->var != var || e->state != 2 || e->t0 > t || e->t0 < best) continue;
        best = e->t0;
        if (t < e->t1) { v = tr_value(e->tr, t - e->t0); *vel = tr_velocity(e->tr, t - e->t0); }
        else v = e->tr->final;
    }
    return v;
}

/* Lay entry @i out: it starts at its keyframe, from where the variable is there */
static HRESULT lay_entry(Sb *s, UINT i)
{
    Entry *e = &s->e[i];
    if (e->state == 2) return S_OK;
    if (e->state == 1) return UI_E_END_KEYFRAME_NOT_DETERMINED;
    e->state = 1;
    SECS t0, t1 = -1;
    HRESULT hr = kf_time(s, e->start, &t0);
    if (SUCCEEDED(hr) && e->end) {
        hr = kf_time(s, e->end, &t1);
        if (SUCCEEDED(hr) && t1 < t0) hr = UI_E_START_KEYFRAME_AFTER_END;
    }
    if (FAILED(hr)) { e->state = 0; return hr; }
    double vel;
    double v0 = laid_value(s, e->var, t0, e->sv, &vel);
    BOOL first = TRUE;
    for (UINT j = 0; j < s->ne; j++)
        if (j != i && s->e[j].var == e->var && s->e[j].state == 2 && s->e[j].t0 <= t0) first = FALSE;
    if (first) vel = e->su;
    hr = tr_layout(e->tr, v0, vel, e->end ? t1 - t0 : -1);
    if (FAILED(hr)) { e->state = 0; return hr; }
    e->t0 = t0;
    e->t1 = t0 + e->tr->dur;
    e->state = 2;
    return S_OK;
}

/* the time through its part that repeats */
static SECS loop_time(Sb *s, SECS t, BOOL *done)
{
    *done = FALSE;
    if (!s->rlen || t < s->rt1) { *done = t >= s->dur; return t > s->dur ? s->dur : t; }
    SECS in = t - s->rt1;
    if (s->repeats == REPEAT_INDEFINITELY) return s->rt1 + fmod(in, s->rlen);
    SECS all = s->rlen * (s->repeats > 0 ? s->repeats : 1);
    if (in < all) return s->rt1 + fmod(in, s->rlen);
    SECS after = s->rt1 + s->rlen + (in - all);
    if (after >= s->dur) { *done = TRUE; return s->dur; }
    return after;
}

/* the value @s gives @var at @t into it */
static double sb_value(Sb *s, Var *var, SECS t, double *vel)
{
    double before = 0;
    BOOL have = FALSE;
    SECS first = 0;
    for (UINT i = 0; i < s->ne; i++)        /* before its first transition: where it started */
        if (s->e[i].var == var && (!have || s->e[i].t0 < first)) {
            first = s->e[i].t0;
            before = s->e[i].tr->v0;
            have = TRUE;
        }
    return laid_value(s, var, t, before, vel);
}

/* =======================================================================
 * Variables
 * ===================================================================== */
M(HRESULT) var_qi(Var *v, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_) || same(riid, &IID_Variable_)) { *ppv = v; add_ref(v); return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
M(ULONG) var_addref(Var *v) { return (ULONG)InterlockedIncrement(&v->ref); }
M(ULONG) var_release(Var *v)
{
    LONG r = InterlockedDecrement(&v->ref);
    if (!r) {
        Mgr *m = v->mgr;
        EnterCriticalSection(&m->lock);
        for (Var **pp = &m->vars; *pp; pp = &(*pp)->next)
            if (*pp == v) { *pp = v->next; break; }
        LeaveCriticalSection(&m->lock);
        release(v->handler);
        release(v->int_handler);
        release(v->tag);
        mfree(v);
        release((IUnknown *)m);
        InterlockedDecrement(&g_objects);
    }
    return (ULONG)r;
}
M(HRESULT) var_get_value(Var *v, double *out) { if (!out) return E_POINTER; *out = v->value; return S_OK; }
static double final_of(Var *v)
{
    Sb *s = v->sb;
    if (!s) return v->value;
    double f = v->value;
    SECS best = -1;
    for (UINT i = 0; i < s->ne; i++)
        if (s->e[i].var == v && s->e[i].state == 2 && s->e[i].t1 >= best) { best = s->e[i].t1; f = s->e[i].tr->final; }
    return clamp(v, f);
}
M(HRESULT) var_get_final(Var *v, double *out)
{
    if (!out) return E_POINTER;
    EnterCriticalSection(&v->mgr->lock);
    *out = final_of(v);
    LeaveCriticalSection(&v->mgr->lock);
    return S_OK;
}
M(HRESULT) var_get_prev(Var *v, double *out) { if (!out) return E_POINTER; *out = v->prev; return S_OK; }
M(HRESULT) var_get_int(Var *v, INT32 *out) { if (!out) return E_POINTER; *out = to_int(v, v->value); return S_OK; }
M(HRESULT) var_get_final_int(Var *v, INT32 *out)
{
    double f;
    if (!out) return E_POINTER;
    var_get_final(v, &f);
    *out = to_int(v, f);
    return S_OK;
}
M(HRESULT) var_get_prev_int(Var *v, INT32 *out) { if (!out) return E_POINTER; *out = to_int(v, v->prev); return S_OK; }
M(HRESULT) var_get_storyboard(Var *v, void **out)
{
    if (!out) return E_POINTER;
    EnterCriticalSection(&v->mgr->lock);
    *out = v->sb;
    add_ref(v->sb);
    LeaveCriticalSection(&v->mgr->lock);
    return S_OK;
}
M(HRESULT) var_set_lower(Var *v, double x) { v->has_lower = TRUE; v->lower = x; return S_OK; }
M(HRESULT) var_set_upper(Var *v, double x) { v->has_upper = TRUE; v->upper = x; return S_OK; }
M(HRESULT) var_set_rounding(Var *v, int mode)
{
    if (mode < ROUND_NEAREST || mode > ROUND_CEILING) return E_INVALIDARG;
    v->rounding = mode;
    return S_OK;
}
M(HRESULT) var_set_tag(Var *v, IUnknown *obj, UINT32 id)
{
    set_ref((void **)&v->tag, obj);
    v->tag_id = id;
    v->tagged = TRUE;
    return S_OK;
}
M(HRESULT) var_get_tag(Var *v, IUnknown **obj, UINT32 *id)
{
    if (!v->tagged) return UI_E_VALUE_NOT_DETERMINED;
    if (obj) { *obj = v->tag; add_ref(v->tag); }
    if (id) *id = v->tag_id;
    return S_OK;
}
M(HRESULT) var_set_handler(Var *v, void *h)
{
    EnterCriticalSection(&v->mgr->lock);
    set_ref(&v->handler, h);
    LeaveCriticalSection(&v->mgr->lock);
    return S_OK;
}
M(HRESULT) var_set_int_handler(Var *v, void *h)
{
    EnterCriticalSection(&v->mgr->lock);
    set_ref(&v->int_handler, h);
    LeaveCriticalSection(&v->mgr->lock);
    return S_OK;
}
static const struct {
    void *qi, *addref, *release, *get_value, *get_final, *get_prev, *get_int, *get_final_int, *get_prev_int,
         *get_storyboard, *set_lower, *set_upper, *set_rounding, *set_tag, *get_tag, *set_handler, *set_int_handler;
} g_var_methods = { var_qi, var_addref, var_release, var_get_value, var_get_final, var_get_prev, var_get_int,
                    var_get_final_int, var_get_prev_int, var_get_storyboard, var_set_lower, var_set_upper,
                    var_set_rounding, var_set_tag, var_get_tag, var_set_handler, var_set_int_handler };
static const void *g_var_vtbl = &g_var_methods;

/* =======================================================================
 * Storyboards
 * ===================================================================== */
M(HRESULT) sb_qi(Sb *s, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_) || same(riid, &IID_Storyboard_)) { *ppv = s; add_ref(s); return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
M(ULONG) sb_addref(Sb *s) { return (ULONG)InterlockedIncrement(&s->ref); }
M(ULONG) sb_release(Sb *s)
{
    LONG r = InterlockedDecrement(&s->ref);
    if (!r) {
        for (UINT i = 0; i < s->ne; i++) { release(s->e[i].var); release(s->e[i].tr); }
        for (UINT i = 0; i < s->nholds; i++) release(s->holds[i]);
        mfree(s->e);
        mfree(s->holds);
        for (Kf *k = s->kfs, *n; k; k = n) { n = k->next; mfree(k); }
        release(s->tag);
        release(s->handler);
        release((IUnknown *)s->mgr);
        mfree(s);
        InterlockedDecrement(&g_objects);
    }
    return (ULONG)r;
}

static BOOL kf_ok(Sb *s, Kf *k)
{
    if (k == KF_START) return TRUE;
    for (Kf *q = s->kfs; q; q = q->next) if (q == k) return TRUE;
    return FALSE;
}

/* the end of the last transition @var has so far, or the start */
static Kf *after_last(Sb *s, Var *var, HRESULT *hr);

static HRESULT add_entry(Sb *s, void *var, void *tr, Kf *start, Kf *end)
{
    Var *v = var_of(var);
    Tr *t = tr_of(tr);
    if (!v || !t) return E_INVALIDARG;
    if (s->status != SB_BUILDING) return UI_E_STORYBOARD_ACTIVE;
    if (t->used) return UI_E_TRANSITION_ALREADY_USED;
    if (!kf_ok(s, start) || (end && !kf_ok(s, end))) return E_INVALIDARG;
    Entry *e = grow(s->e, &s->cap, s->ne, sizeof *e);
    if (!e) return E_OUTOFMEMORY;
    s->e = e;
    e = &s->e[s->ne++];
    memset(e, 0, sizeof *e);
    e->var = v; add_ref(v);
    e->tr = t; add_ref(t);
    e->start = start;
    e->end = end;
    t->used = TRUE;
    return S_OK;
}

static Kf *new_kf(Sb *s, int kind, Kf *base, SECS off, int entry)
{
    Kf *k = alloc0(sizeof *k);
    if (!k) return NULL;
    k->kind = kind; k->base = base; k->off = off; k->entry = entry;
    k->next = s->kfs;
    s->kfs = k;
    return k;
}

static Kf *after_last(Sb *s, Var *var, HRESULT *hr)
{
    *hr = S_OK;
    for (int i = (int)s->ne - 1; i >= 0; i--)
        if (s->e[i].var == var) {
            for (Kf *k = s->kfs; k; k = k->next) if (k->kind == 2 && k->entry == i) return k;
            Kf *k = new_kf(s, 2, NULL, 0, i);
            if (!k) *hr = E_OUTOFMEMORY;
            return k;
        }
    return KF_START;
}

M(HRESULT) sb_add_transition(Sb *s, void *var, void *tr)
{
    Var *v = var_of(var);
    if (!v) return E_INVALIDARG;
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr;
    Kf *start = after_last(s, v, &hr);
    if (SUCCEEDED(hr)) hr = add_entry(s, var, tr, start, NULL);
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_kf_at_offset(Sb *s, Kf *base, SECS off, Kf **out)
{
    if (!out) return E_POINTER;
    if (off < 0) return E_INVALIDARG;
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = S_OK;
    if (s->status != SB_BUILDING) hr = UI_E_STORYBOARD_ACTIVE;
    else if (!kf_ok(s, base)) hr = E_INVALIDARG;
    else if (!(*out = new_kf(s, 1, base, off, 0))) hr = E_OUTOFMEMORY;
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_kf_after(Sb *s, void *tr, Kf **out)
{
    if (!out) return E_POINTER;
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = UI_E_TRANSITION_NOT_IN_STORYBOARD;
    if (s->status != SB_BUILDING) hr = UI_E_STORYBOARD_ACTIVE;
    else
        for (UINT i = 0; i < s->ne; i++)
            if ((void *)s->e[i].tr == tr) { hr = (*out = new_kf(s, 2, NULL, 0, (int)i)) ? S_OK : E_OUTOFMEMORY; break; }
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_add_at_kf(Sb *s, void *var, void *tr, Kf *start)
{
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = add_entry(s, var, tr, start, NULL);
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_add_between(Sb *s, void *var, void *tr, Kf *start, Kf *end)
{
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = add_entry(s, var, tr, start, end);
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_repeat(Sb *s, Kf *k1, Kf *k2, INT32 count)
{
    if (count < REPEAT_INDEFINITELY) return E_INVALIDARG;
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = S_OK;
    if (s->status != SB_BUILDING) hr = UI_E_STORYBOARD_ACTIVE;
    else if (!kf_ok(s, k1) || !kf_ok(s, k2)) hr = E_INVALIDARG;
    else if (s->rk1 || s->rk2) hr = UI_E_LOOPS_OVERLAP;
    else { s->rk1 = k1; s->rk2 = k2; s->repeats = count; }
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_hold(Sb *s, void *var)
{
    Var *v = var_of(var);
    if (!v) return E_INVALIDARG;
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = S_OK;
    Var **h = grow(s->holds, &s->holds_cap, s->nholds, sizeof *h);
    if (s->status != SB_BUILDING) hr = UI_E_STORYBOARD_ACTIVE;
    else if (!h) hr = E_OUTOFMEMORY;
    else { s->holds = h; s->holds[s->nholds++] = v; add_ref(v); }
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_set_delay(Sb *s, SECS d) { if (d < -1) return E_INVALIDARG; s->delay = d; return S_OK; }

static void mgr_add(Mgr *m, Sb *s) { add_ref(s); s->next = m->sbs; m->sbs = s; }

/* Lay @s out and start it at @now (the manager's lock held) */
static HRESULT schedule(Sb *s, SECS now, int *result)
{
    Mgr *m = s->mgr;
    if (result) *result = SCHEDULE_UNEXPECTED_FAILURE;
    if (m->shut) return UI_E_SHUTDOWN;
    if (s->status != SB_BUILDING) {
        if (result) *result = SCHEDULE_ALREADY_SCHEDULED;
        return UI_E_STORYBOARD_ACTIVE;
    }
    /* where each variable starts: its value now, at the velocity its storyboard gives it now */
    for (UINT i = 0; i < s->ne; i++) {
        Var *v = s->e[i].var;
        s->e[i].sv = v->value;
        s->e[i].su = 0;
        if (v->sb && v->sb != s) {
            BOOL done;
            double vel;
            sb_value(v->sb, v, loop_time(v->sb, now - v->sb->start, &done), &vel);
            s->e[i].su = done ? 0 : vel;
        }
    }
    HRESULT hr = S_OK;
    for (UINT i = 0; i < s->ne && SUCCEEDED(hr); i++) hr = lay_entry(s, i);
    SECS end = 0;
    for (UINT i = 0; i < s->ne && SUCCEEDED(hr); i++) if (s->e[i].t1 > end) end = s->e[i].t1;
    for (Kf *k = s->kfs; k && SUCCEEDED(hr); k = k->next) {
        SECS t;
        if (SUCCEEDED(hr = kf_time(s, k, &t)) && t > end) end = t;
    }
    if (SUCCEEDED(hr) && (s->rk1 || s->rk2)) {
        SECS a, b;
        if (SUCCEEDED(hr = kf_time(s, s->rk1, &a)) && SUCCEEDED(hr = kf_time(s, s->rk2, &b))) {
            if (b < a) hr = UI_E_START_KEYFRAME_AFTER_END;
            else { s->rt1 = a; s->rlen = b - a; }
        }
    }
    if (FAILED(hr)) {
        for (UINT i = 0; i < s->ne; i++) s->e[i].state = 0;
        for (Kf *k = s->kfs; k; k = k->next) k->state = 0;
        return hr;
    }
    s->dur = end;
    s->start = now;
    s->status = SB_PLAYING;
    /* it takes its variables over from whatever was animating them */
    for (UINT i = 0; i < s->ne; i++) s->e[i].var->sb = s;
    for (UINT i = 0; i < s->nholds; i++) s->holds[i]->sb = s;
    if (m->mode == MODE_DISABLED) s->finish = TRUE;
    mgr_add(m, s);
    if (result) *result = SCHEDULE_SUCCEEDED;
    return S_OK;
}

M(HRESULT) sb_schedule(Sb *s, SECS now, int *result)
{
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = schedule(s, now, result);
    int was = s->mgr->status;
    if (SUCCEEDED(hr)) s->mgr->status = MANAGER_BUSY;
    void *h = s->mgr->handler, *c = s->mgr->client;
    add_ref(h); add_ref(c);
    LeaveCriticalSection(&s->mgr->lock);
    if (SUCCEEDED(hr) && was != MANAGER_BUSY) {
        if (h) VT(h, MgrHandlerVtbl)->OnManagerStatusChanged(h, MANAGER_BUSY, was);
        if (c) VT(c, ClientHandlerVtbl)->OnTimerClientStatusChanged(c, 1, 0);
    }
    release(h); release(c);
    return hr;
}
M(HRESULT) sb_conclude(Sb *s)
{
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = S_OK;
    if (s->status != SB_PLAYING) hr = UI_E_STORYBOARD_NOT_PLAYING;
    else if (s->rlen > 0 && s->repeats == REPEAT_INDEFINITELY) {   /* the loop ends at the end of this pass */
        SECS in = s->mgr->now - s->start - s->rt1;
        s->repeats = in < 0 ? 1 : (INT32)floor(in / s->rlen) + 1;
    }
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_finish(Sb *s, SECS deadline)
{
    (void)deadline;
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = s->status == SB_PLAYING ? S_OK : UI_E_STORYBOARD_NOT_PLAYING;
    if (SUCCEEDED(hr)) s->finish = TRUE;
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
static void unlink_sb(Mgr *m, Sb *s)
{
    for (Sb **pp = &m->sbs; *pp; pp = &(*pp)->next)
        if (*pp == s) { *pp = s->next; s->next = NULL; break; }
    for (Var *v = m->vars; v; v = v->next) if (v->sb == s) v->sb = NULL;
}
M(HRESULT) sb_abandon(Sb *s)
{
    Mgr *m = s->mgr;
    EnterCriticalSection(&m->lock);
    BOOL in = s->status == SB_PLAYING;
    if (in) { unlink_sb(m, s); s->status = SB_CANCELLED; }
    else if (s->status == SB_BUILDING) s->status = SB_CANCELLED;
    LeaveCriticalSection(&m->lock);
    if (in) release(s);
    return S_OK;
}
M(HRESULT) sb_set_tag(Sb *s, IUnknown *obj, UINT32 id)
{
    set_ref((void **)&s->tag, obj);
    s->tag_id = id;
    s->tagged = TRUE;
    return S_OK;
}
M(HRESULT) sb_get_tag(Sb *s, IUnknown **obj, UINT32 *id)
{
    if (!s->tagged) return UI_E_VALUE_NOT_DETERMINED;
    if (obj) { *obj = s->tag; add_ref(s->tag); }
    if (id) *id = s->tag_id;
    return S_OK;
}
M(HRESULT) sb_get_status(Sb *s, int *out) { if (!out) return E_POINTER; *out = s->status; return S_OK; }
M(HRESULT) sb_get_elapsed(Sb *s, SECS *out)
{
    if (!out) return E_POINTER;
    EnterCriticalSection(&s->mgr->lock);
    HRESULT hr = s->status == SB_PLAYING ? S_OK : UI_E_STORYBOARD_NOT_PLAYING;
    if (SUCCEEDED(hr)) *out = s->mgr->now > s->start ? s->mgr->now - s->start : 0;
    LeaveCriticalSection(&s->mgr->lock);
    return hr;
}
M(HRESULT) sb_set_handler(Sb *s, void *h)
{
    EnterCriticalSection(&s->mgr->lock);
    set_ref(&s->handler, h);
    LeaveCriticalSection(&s->mgr->lock);
    return S_OK;
}
static const struct {
    void *qi, *addref, *release, *add_transition, *kf_at_offset, *kf_after, *add_at_kf, *add_between, *repeat,
         *hold, *set_delay, *schedule, *conclude, *finish, *abandon, *set_tag, *get_tag, *get_status,
         *get_elapsed, *set_handler;
} g_sb_methods = { sb_qi, sb_addref, sb_release, sb_add_transition, sb_kf_at_offset, sb_kf_after, sb_add_at_kf,
                   sb_add_between, sb_repeat, sb_hold, sb_set_delay, sb_schedule, sb_conclude, sb_finish,
                   sb_abandon, sb_set_tag, sb_get_tag, sb_get_status, sb_get_elapsed, sb_set_handler };
static const void *g_sb_vtbl = &g_sb_methods;

/* =======================================================================
 * The manager
 * ===================================================================== */
M(ULONG) mgr_addref(Mgr *m) { return (ULONG)InterlockedIncrement(&m->ref); }
static void shutdown_mgr(Mgr *m);
M(ULONG) mgr_release(Mgr *m)
{
    LONG r = InterlockedDecrement(&m->ref);
    if (!r) {
        shutdown_mgr(m);
        DeleteCriticalSection(&m->lock);
        mfree(m);
        InterlockedDecrement(&g_objects);
    }
    return (ULONG)r;
}
M(HRESULT) mgr_qi(Mgr *m, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_) || same(riid, &IID_Manager_)) *ppv = m;
    else if (same(riid, &IID_TimerUpdateHandler_)) *ppv = &m->upd_vtbl;
    else { *ppv = NULL; return E_NOINTERFACE; }
    mgr_addref(m);
    return S_OK;
}
M(HRESULT) mgr_create_variable(Mgr *m, double initial, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (m->shut) return UI_E_SHUTDOWN;
    Var *v = alloc0(sizeof *v);
    if (!v) return E_OUTOFMEMORY;
    v->vtbl = g_var_vtbl;
    v->ref = 1;
    v->mgr = m;
    mgr_addref(m);                           /* (a variable keeps its manager) */
    v->value = v->prev = initial;
    EnterCriticalSection(&m->lock);
    v->next = m->vars;
    m->vars = v;
    LeaveCriticalSection(&m->lock);
    InterlockedIncrement(&g_objects);
    *out = v;
    return S_OK;
}
M(HRESULT) mgr_create_storyboard(Mgr *m, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (m->shut) return UI_E_SHUTDOWN;
    Sb *s = alloc0(sizeof *s);
    if (!s) return E_OUTOFMEMORY;
    s->vtbl = g_sb_vtbl;
    s->ref = 1;
    s->mgr = m;
    mgr_addref(m);
    s->status = SB_BUILDING;
    InterlockedIncrement(&g_objects);
    *out = s;
    return S_OK;
}
M(HRESULT) mgr_schedule_transition(Mgr *m, void *var, void *tr, SECS now)
{
    void *s;
    HRESULT hr = mgr_create_storyboard(m, &s);
    if (FAILED(hr)) return hr;
    int result;
    if (SUCCEEDED(hr = sb_add_transition(s, var, tr))) hr = sb_schedule(s, now, &result);
    release(s);
    return hr;
}

/* What an update calls, after it lets go of the lock */
typedef struct { Var *var; Sb *sb; double now, was; BOOL ints; INT32 inow, iwas; } Change;
typedef struct { Sb *sb; int now, was; } SbChange;

static HRESULT update(Mgr *m, SECS now, int *result)
{
    if (result) *result = UPDATE_NO_CHANGE;
    Change *ch = NULL;
    SbChange *sc = NULL;
    UINT nch = 0, chcap = 0, nsc = 0, sccap = 0;
    EnterCriticalSection(&m->lock);
    if (m->shut) { LeaveCriticalSection(&m->lock); return UI_E_SHUTDOWN; }
    if (m->started && now < m->now) { LeaveCriticalSection(&m->lock); return UI_E_TIME_BEFORE_LAST_UPDATE; }
    if (m->paused) {                          /* a paused manager's storyboards wait */
        if (m->started) for (Sb *s = m->sbs; s; s = s->next) s->start += now - m->now;
        m->now = now;
        m->started = TRUE;
        LeaveCriticalSection(&m->lock);
        return S_OK;
    }
    m->now = now;
    m->started = TRUE;
    Sb *done = NULL;                          /* finished ones, released after */
    for (Sb **pp = &m->sbs; *pp; ) {
        Sb *s = *pp;
        BOOL over;
        SECS t = s->finish ? s->dur : loop_time(s, now - s->start, &over);
        if (s->finish) over = TRUE;
        BOOL owns = FALSE;
        for (Var *v = m->vars; v; v = v->next) {
            if (v->sb != s) continue;
            owns = TRUE;
            BOOL in = FALSE;
            for (UINT i = 0; i < s->ne && !in; i++) in = s->e[i].var == v;
            if (!in) continue;                /* (only held) */
            double vel, x = clamp(v, sb_value(s, v, t, &vel));
            if (x == v->value) continue;
            Change *c = grow(ch, &chcap, nch, sizeof *c);
            if (!c) continue;
            ch = c;
            c = &ch[nch++];
            c->var = v; add_ref(v);
            c->sb = s; add_ref(s);
            c->was = v->value;
            c->now = x;
            c->iwas = to_int(v, v->value);
            c->inow = to_int(v, x);
            c->ints = c->iwas != c->inow;
            v->prev = v->value;
            v->value = x;
        }
        if (over || !owns) {
            *pp = s->next;
            for (Var *v = m->vars; v; v = v->next) if (v->sb == s) v->sb = NULL;
            SbChange *q = grow(sc, &sccap, nsc, sizeof *q);
            if (q) {
                sc = q;
                sc[nsc].sb = s; add_ref(s);
                sc[nsc].was = s->status;
                sc[nsc].now = over ? SB_FINISHED : SB_TRUNCATED;
                nsc++;
            }
            s->status = over ? SB_FINISHED : SB_TRUNCATED;
            s->next = done;
            done = s;
            continue;
        }
        pp = &s->next;
    }
    int was = m->status;
    m->status = m->sbs ? MANAGER_BUSY : MANAGER_IDLE;
    void *h = was != m->status ? m->handler : NULL, *cl = was != m->status ? m->client : NULL;
    add_ref(h); add_ref(cl);
    LeaveCriticalSection(&m->lock);

    for (UINT i = 0; i < nch; i++) {
        Change *c = &ch[i];
        void *vh = c->var->handler, *ih = c->var->int_handler;
        if (vh) VT(vh, VarHandlerVtbl)->OnValueChanged(vh, c->sb, c->var, c->now, c->was);
        if (ih && c->ints) VT(ih, IntHandlerVtbl)->OnIntegerValueChanged(ih, c->sb, c->var, c->inow, c->iwas);
    }
    for (UINT i = 0; i < nsc; i++) {
        void *sh = sc[i].sb->handler;
        if (sh) VT(sh, SbHandlerVtbl)->OnStoryboardStatusChanged(sh, sc[i].sb, sc[i].now, sc[i].was);
        release(sc[i].sb);
    }
    if (h) VT(h, MgrHandlerVtbl)->OnManagerStatusChanged(h, m->status, was);
    if (cl) VT(cl, ClientHandlerVtbl)->OnTimerClientStatusChanged(cl, m->status == MANAGER_BUSY, was == MANAGER_BUSY);
    release(h); release(cl);
    for (UINT i = 0; i < nch; i++) { release(ch[i].var); release(ch[i].sb); }
    if (result && nch) *result = UPDATE_VARIABLES_CHANGED;
    mfree(ch);
    mfree(sc);
    for (Sb *s = done, *n; s; s = n) { n = s->next; s->next = NULL; release(s); }
    return S_OK;
}

M(HRESULT) mgr_finish_all(Mgr *m, SECS deadline)
{
    (void)deadline;
    EnterCriticalSection(&m->lock);
    for (Sb *s = m->sbs; s; s = s->next) s->finish = TRUE;
    LeaveCriticalSection(&m->lock);
    return m->shut ? UI_E_SHUTDOWN : S_OK;
}
M(HRESULT) mgr_abandon_all(Mgr *m)
{
    EnterCriticalSection(&m->lock);
    Sb *all = m->sbs;
    m->sbs = NULL;
    for (Var *v = m->vars; v; v = v->next) v->sb = NULL;
    for (Sb *s = all; s; s = s->next) s->status = SB_CANCELLED;
    int was = m->status;
    m->status = MANAGER_IDLE;
    void *h = was != MANAGER_IDLE ? m->handler : NULL;
    add_ref(h);
    LeaveCriticalSection(&m->lock);
    for (Sb *s = all, *n; s; s = n) { n = s->next; s->next = NULL; release(s); }
    if (h) { VT(h, MgrHandlerVtbl)->OnManagerStatusChanged(h, MANAGER_IDLE, was); release(h); }
    return S_OK;
}
M(HRESULT) mgr_update(Mgr *m, SECS now, int *result) { return update(m, now, result); }
static HRESULT by_tag(Mgr *m, IUnknown *obj, UINT32 id, void **out, BOOL want_sb)
{
    if (!out) return E_POINTER;
    *out = NULL;
    EnterCriticalSection(&m->lock);
    if (want_sb) {
        for (Sb *s = m->sbs; s && !*out; s = s->next) if (s->tagged && s->tag == obj && s->tag_id == id) *out = s;
    } else
        for (Var *v = m->vars; v && !*out; v = v->next) if (v->tagged && v->tag == obj && v->tag_id == id) *out = v;
    add_ref(*out);
    LeaveCriticalSection(&m->lock);
    return *out ? S_OK : UI_E_VALUE_NOT_DETERMINED;
}
M(HRESULT) mgr_var_from_tag(Mgr *m, IUnknown *obj, UINT32 id, void **out) { return by_tag(m, obj, id, out, FALSE); }
M(HRESULT) mgr_sb_from_tag(Mgr *m, IUnknown *obj, UINT32 id, void **out) { return by_tag(m, obj, id, out, TRUE); }
M(HRESULT) mgr_get_status(Mgr *m, int *out) { if (!out) return E_POINTER; *out = m->status; return m->shut ? UI_E_SHUTDOWN : S_OK; }
M(HRESULT) mgr_set_mode(Mgr *m, int mode)
{
    if (mode < MODE_DISABLED || mode > MODE_ENABLED) return E_INVALIDARG;
    m->mode = mode;
    if (mode == MODE_DISABLED) mgr_finish_all(m, 0);
    return S_OK;
}
M(HRESULT) mgr_pause(Mgr *m) { m->paused = TRUE; return S_OK; }
M(HRESULT) mgr_resume(Mgr *m) { m->paused = FALSE; return S_OK; }
M(HRESULT) mgr_set_handler(Mgr *m, void *h)
{
    EnterCriticalSection(&m->lock);
    set_ref(&m->handler, h);
    LeaveCriticalSection(&m->lock);
    return S_OK;
}
M(HRESULT) mgr_set_comparison(Mgr *m, void *c) { (void)m; (void)c; return S_OK; }   /* (priorities: not compared) */
M(HRESULT) mgr_set_delay(Mgr *m, SECS d) { (void)m; return d < -1 ? E_INVALIDARG : S_OK; }
static void shutdown_mgr(Mgr *m)
{
    EnterCriticalSection(&m->lock);
    m->shut = TRUE;
    Sb *all = m->sbs;
    m->sbs = NULL;
    for (Var *v = m->vars; v; v = v->next) v->sb = NULL;
    void *h = m->handler, *c = m->client;
    m->handler = m->client = NULL;
    LeaveCriticalSection(&m->lock);
    for (Sb *s = all, *n; s; s = n) { n = s->next; s->next = NULL; s->status = SB_CANCELLED; release(s); }
    release(h);
    release(c);
}
M(HRESULT) mgr_shutdown(Mgr *m) { shutdown_mgr(m); return S_OK; }
static const struct {
    void *qi, *addref, *release, *create_variable, *schedule_transition, *create_storyboard, *finish_all,
         *abandon_all, *update, *var_from_tag, *sb_from_tag, *get_status, *set_mode, *pause, *resume,
         *set_handler, *set_cancel, *set_trim, *set_compress, *set_conclude, *set_delay, *shutdown;
} g_mgr_vtbl = { mgr_qi, mgr_addref, mgr_release, mgr_create_variable, mgr_schedule_transition,
                 mgr_create_storyboard, mgr_finish_all, mgr_abandon_all, mgr_update, mgr_var_from_tag,
                 mgr_sb_from_tag, mgr_get_status, mgr_set_mode, mgr_pause, mgr_resume, mgr_set_handler,
                 mgr_set_comparison, mgr_set_comparison, mgr_set_comparison, mgr_set_comparison, mgr_set_delay,
                 mgr_shutdown };

/* the manager as the timer's IUIAnimationTimerUpdateHandler */
M(HRESULT) upd_qi(void *u, REFIID riid, void **ppv) { return mgr_qi(mgr_of_upd(u), riid, ppv); }
M(ULONG) upd_addref(void *u) { return mgr_addref(mgr_of_upd(u)); }
M(ULONG) upd_release(void *u) { return mgr_release(mgr_of_upd(u)); }
M(HRESULT) upd_on_update(void *u, SECS now, int *result) { return update(mgr_of_upd(u), now, result); }
M(HRESULT) upd_set_client(void *u, void *h)
{
    Mgr *m = mgr_of_upd(u);
    EnterCriticalSection(&m->lock);
    HRESULT hr = m->client && h && h != m->client ? UI_E_TIMER_CLIENT_ALREADY_CONNECTED : S_OK;
    if (SUCCEEDED(hr)) set_ref(&m->client, h);
    LeaveCriticalSection(&m->lock);
    return hr;
}
M(HRESULT) upd_clear_client(void *u)
{
    Mgr *m = mgr_of_upd(u);
    EnterCriticalSection(&m->lock);
    void *c = m->client;
    m->client = NULL;
    LeaveCriticalSection(&m->lock);
    release(c);
    return S_OK;
}
static const struct { void *qi, *addref, *release, *on_update, *set_client, *clear_client; } g_upd_vtbl =
    { upd_qi, upd_addref, upd_release, upd_on_update, upd_set_client, upd_clear_client };

static HRESULT new_mgr(void **out)
{
    Mgr *m = alloc0(sizeof *m);
    if (!m) return E_OUTOFMEMORY;
    m->vtbl = &g_mgr_vtbl;
    m->upd_vtbl = &g_upd_vtbl;
    m->ref = 1;
    m->mode = MODE_SYSTEM_DEFAULT;
    InitializeCriticalSection(&m->lock);
    InterlockedIncrement(&g_objects);
    *out = m;
    return S_OK;
}

/* =======================================================================
 * The timer: the time, and updates about 60 times a second while enabled
 * ===================================================================== */
typedef struct {
    const void *vtbl;
    const void *client_vtbl;         /* IUIAnimationTimerClientEventHandler, given to the update handler */
    LONG ref;
    CRITICAL_SECTION lock;
    void *upd;                       /* IUIAnimationTimerUpdateHandler */
    void *events;                    /* IUIAnimationTimerEventHandler */
    int idle;                        /* UI_ANIMATION_IDLE_BEHAVIOR */
    BOOL enabled, client_busy;
    UINT32 min_fps;
    HANDLE thread, wake;
    DWORD tid;
    volatile LONG stop;
} Timer;

static LARGE_INTEGER g_freq;
static SECS now_secs(void)
{
    LARGE_INTEGER c;
    if (!g_freq.QuadPart) QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&c);
    return (SECS)c.QuadPart / (SECS)g_freq.QuadPart;
}

static Timer *timer_of_client(void *c) { return (Timer *)((char *)c - offsetof(Timer, client_vtbl)); }

static DWORD WINAPI timer_thread(void *arg)
{
    Timer *t = arg;
    while (!t->stop) {
        EnterCriticalSection(&t->lock);
        BOOL run = t->enabled && t->upd && (t->idle == IDLE_CONTINUE || t->client_busy);
        void *upd = run ? t->upd : NULL, *ev = run ? t->events : NULL;
        add_ref(upd); add_ref(ev);
        LeaveCriticalSection(&t->lock);
        if (!run) { WaitForSingleObject(t->wake, INFINITE); continue; }
        int result;
        if (ev) VT(ev, TimerHandlerVtbl)->OnPreUpdate(ev);
        VT(upd, UpdHandlerVtbl)->OnUpdate(upd, now_secs(), &result);
        if (ev) VT(ev, TimerHandlerVtbl)->OnPostUpdate(ev);
        release(upd); release(ev);
        WaitForSingleObject(t->wake, 16);
    }
    return 0;
}

static void timer_kick(Timer *t)
{
    if (!t->thread && t->upd) {
        t->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
        t->thread = CreateThread(NULL, 0, timer_thread, t, 0, &t->tid);
    }
    if (t->wake) SetEvent(t->wake);
}

M(HRESULT) tm_qi(Timer *t, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_) || same(riid, &IID_Timer_)) { *ppv = t; add_ref(t); return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
M(ULONG) tm_addref(Timer *t) { return (ULONG)InterlockedIncrement(&t->ref); }
M(ULONG) tm_release(Timer *t)
{
    LONG r = InterlockedDecrement(&t->ref);
    if (!r) {
        if (t->thread) {
            t->stop = 1;
            SetEvent(t->wake);
            if (t->tid != GetCurrentThreadId()) WaitForSingleObject(t->thread, INFINITE);
            CloseHandle(t->thread);
            CloseHandle(t->wake);
        }
        if (t->upd) VT(t->upd, UpdHandlerVtbl)->ClearTimerClientEventHandler(t->upd);
        release(t->upd);
        release(t->events);
        DeleteCriticalSection(&t->lock);
        mfree(t);
        InterlockedDecrement(&g_objects);
    }
    return (ULONG)r;
}
M(HRESULT) tm_set_update_handler(Timer *t, void *h, int idle)
{
    if (idle != IDLE_CONTINUE && idle != IDLE_DISABLE) return E_INVALIDARG;
    void *old;
    EnterCriticalSection(&t->lock);
    old = t->upd;
    t->upd = h;
    add_ref(h);
    t->idle = idle;
    t->client_busy = FALSE;
    LeaveCriticalSection(&t->lock);
    if (old) { VT(old, UpdHandlerVtbl)->ClearTimerClientEventHandler(old); release(old); }
    HRESULT hr = S_OK;
    if (h) {
        hr = VT(h, UpdHandlerVtbl)->SetTimerClientEventHandler(h, &t->client_vtbl);
        if (FAILED(hr)) {
            EnterCriticalSection(&t->lock);
            t->upd = NULL;
            LeaveCriticalSection(&t->lock);
            release(h);
            return hr;
        }
        /* (busy from the start when the manager already is) */
        Mgr *m = VT(h, void) == (const void *)&g_upd_vtbl ? mgr_of_upd(h) : NULL;
        if (m) t->client_busy = m->status == MANAGER_BUSY;
    }
    EnterCriticalSection(&t->lock);
    if (t->enabled) timer_kick(t);
    LeaveCriticalSection(&t->lock);
    return hr;
}
M(HRESULT) tm_set_event_handler(Timer *t, void *h)
{
    EnterCriticalSection(&t->lock);
    set_ref(&t->events, h);
    LeaveCriticalSection(&t->lock);
    return S_OK;
}
M(HRESULT) tm_enable(Timer *t)
{
    EnterCriticalSection(&t->lock);
    HRESULT hr = t->enabled ? S_FALSE : S_OK;
    t->enabled = TRUE;
    timer_kick(t);
    LeaveCriticalSection(&t->lock);
    return hr;
}
M(HRESULT) tm_disable(Timer *t)
{
    EnterCriticalSection(&t->lock);
    HRESULT hr = t->enabled ? S_OK : S_FALSE;
    t->enabled = FALSE;
    LeaveCriticalSection(&t->lock);
    return hr;
}
M(HRESULT) tm_is_enabled(Timer *t) { return t->enabled ? S_OK : S_FALSE; }
M(HRESULT) tm_get_time(Timer *t, SECS *out) { (void)t; if (!out) return E_POINTER; *out = now_secs(); return S_OK; }
M(HRESULT) tm_set_min_fps(Timer *t, UINT32 fps) { t->min_fps = fps; return S_OK; }
static const struct {
    void *qi, *addref, *release, *set_update_handler, *set_event_handler, *enable, *disable, *is_enabled,
         *get_time, *set_min_fps;
} g_tm_vtbl = { tm_qi, tm_addref, tm_release, tm_set_update_handler, tm_set_event_handler, tm_enable, tm_disable,
                tm_is_enabled, tm_get_time, tm_set_min_fps };

/* the timer as its update handler's IUIAnimationTimerClientEventHandler
 * (held by the manager: it does not keep the timer alive) */
M(HRESULT) cl_qi(void *c, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    if (same(riid, &IID_Unknown_)) { *ppv = c; return S_OK; }
    *ppv = NULL;
    return E_NOINTERFACE;
}
M(ULONG) cl_addref(void *c) { (void)c; return 2; }
M(ULONG) cl_release(void *c) { (void)c; return 1; }
M(HRESULT) cl_changed(void *c, int now, int was)
{
    (void)was;
    Timer *t = timer_of_client(c);
    EnterCriticalSection(&t->lock);
    t->client_busy = now == 1;
    if (t->enabled && t->client_busy) timer_kick(t);
    LeaveCriticalSection(&t->lock);
    return S_OK;
}
static const struct { void *qi, *addref, *release, *changed; } g_cl_vtbl = { cl_qi, cl_addref, cl_release, cl_changed };

static HRESULT new_timer(void **out)
{
    Timer *t = alloc0(sizeof *t);
    if (!t) return E_OUTOFMEMORY;
    t->vtbl = &g_tm_vtbl;
    t->client_vtbl = &g_cl_vtbl;
    t->ref = 1;
    InitializeCriticalSection(&t->lock);
    InterlockedIncrement(&g_objects);
    *out = t;
    return S_OK;
}

/* =======================================================================
 * The class factories
 * ===================================================================== */
typedef struct { const void *vtbl; int which; } CF;
M(HRESULT) cf_qi(CF *cf, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = same(riid, &IID_Unknown_) || same(riid, &IID_ClassFactory_) ? cf : NULL;
    return *ppv ? S_OK : E_NOINTERFACE;
}
M(ULONG) cf_addref(CF *cf) { (void)cf; return 2; }
M(ULONG) cf_release(CF *cf) { (void)cf; return 1; }
M(HRESULT) cf_create(CF *cf, IUnknown *outer, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    void *obj = NULL;
    HRESULT hr;
    switch (cf->which) {
    case 0: hr = new_mgr(&obj); break;
    case 1: {
        Lib *l = alloc0(sizeof *l);
        hr = l ? S_OK : E_OUTOFMEMORY;
        if (l) { l->vtbl = &g_lib_vtbl; l->ref = 1; InterlockedIncrement(&g_objects); obj = l; }
        break;
    }
    case 2: {
        Fac *f = alloc0(sizeof *f);
        hr = f ? S_OK : E_OUTOFMEMORY;
        if (f) { f->vtbl = &g_fac_vtbl; f->ref = 1; InterlockedIncrement(&g_objects); obj = f; }
        break;
    }
    default: hr = new_timer(&obj); break;
    }
    if (FAILED(hr)) return hr;
    hr = VT(obj, IUnknownVtbl)->QueryInterface(obj, riid, ppv);
    release(obj);
    return hr;
}
M(HRESULT) cf_lock(CF *cf, BOOL lock) { (void)cf; (void)lock; return S_OK; }
static const struct { void *qi, *addref, *release, *create, *lock; } g_cf_vtbl =
    { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static CF g_cfs[4] = { { &g_cf_vtbl, 0 }, { &g_cf_vtbl, 1 }, { &g_cf_vtbl, 2 }, { &g_cf_vtbl, 3 } };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    const GUID *cls[4] = { &CLSID_Manager, &CLSID_Library, &CLSID_Factory, &CLSID_Timer };
    for (int i = 0; i < 4; i++)
        if (same(clsid, cls[i])) return cf_qi(&g_cfs[i], riid, ppv);
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return g_objects ? S_FALSE : S_OK; }
