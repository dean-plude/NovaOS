/*
 * dock.c — the dock and the tray, programs' balloons over the tray, and
 *          Alt+Tab's picture (shell.h)
 *
 * The dock and the tray are one window along the bottom of the primary
 * monitor, high enough for their tooltips; only their glass takes the
 * mouse.
 */
#include "shell.h"
#include <stdio.h>
#include <string.h>

enum { K_START = 1, K_SEARCH, K_APP, K_TASK, K_TRAY, K_NET, K_CLOCK };

static const AppId g_apps[] = {
    APP_TERMINAL, APP_EXPLORER, APP_NOTEPAD, APP_SETTINGS, APP_CALENDAR, APP_FIREFOX, APP_STORE,
};
#define N_APPS     ((int)(sizeof(g_apps) / sizeof(g_apps[0])))
#define MAX_TASKS  8
#define STRIP_H    136                                     /* the window's height */
#define ITEM       40                                      /* hit target */
#define ICON       28                                      /* app tiles; line glyphs are 22 */
#define GLYPH      22
#define GAP        6
#define PAD        10
#define DOCK_H     56
#define TRAY_W     176
#define TRAY_SLOT  30
#define TRAY_ICON  20

typedef struct { int kind, arg; char tip[64]; GdiRect r; bool badge; UINT32 badge_px[16 * 16]; } Item;
static Pane    g_dock;
static Item    g_item[2 + N_APPS + MAX_TASKS];
static int     g_nitem, g_nfixed, g_w, g_h;                /* (the screen) */
static GdiRect g_box, g_tray, g_clock, g_net;              /* in the window */
static char    g_net_tip[80];
static bool    g_net_up;

static struct { NovaShellTray t; GdiRect r; UINT32 px[SHELL_ICON_PX * SHELL_ICON_PX]; } g_icon[SHELL_TRAY_MAX];
static int     g_nicon;

/* What a program's icon hears (a click's mouse messages, a balloon's NIN_*) */
enum { H_MOVE = 0x0200, H_LDOWN, H_LUP, H_LDBL, H_RDOWN, H_RUP,
       H_BALLOON_SHOW = 0x0402, H_BALLOON_HIDE, H_BALLOON_TIMEOUT, H_BALLOON_CLICK };

/* -----------------------------------------------------------------------
 * What it has, and where
 * ----------------------------------------------------------------------- */
static void read_tray(void)
{
    static NovaShellTray t[SHELL_TRAY_MAX];
    int n = (int)SysShell(0, SHELL_TRAY, t);
    for (int i = 0; i < n; i++) {
        bool same = i < g_nicon && g_icon[i].t.slot == t[i].slot && g_icon[i].t.pixels == t[i].pixels;
        g_icon[i].t = t[i];
        if (!same && t[i].pixels && !SysShell((unsigned)t[i].slot, SHELL_TRAY_PIXELS, g_icon[i].px)) g_icon[i].t.pixels = 0;
    }
    g_nicon = n;
}

static const NovaShellWindow *window_of(const Item *it)
{
    return it->kind == K_APP ? WindowOfApp((AppId)it->arg) : it->kind == K_TASK ? WindowById(it->arg) : NULL;
}

/* Start, search, the pinned apps, then a button for each window of
 * another program's, in the order they came */
static void read_items(void)
{
    int n, k = 0, id[SHELL_WINDOWS_MAX];
    const NovaShellWindow *w = Windows(&n);
    g_nitem = 0;
    g_item[g_nitem++] = (Item){ .kind = K_START, .tip = "Start" };
    g_item[g_nitem++] = (Item){ .kind = K_SEARCH, .tip = "Search" };
    for (int i = 0; i < N_APPS; i++) {
        Item *it = &g_item[g_nitem++];
        *it = (Item){ .kind = K_APP, .arg = (int)g_apps[i] };
        snprintf(it->tip, sizeof(it->tip), "%s", AppGetInfo(g_apps[i])->name);
    }
    g_nfixed = g_nitem;
    for (int i = 0; i < n; i++) {
        bool pinned = (w[i].flags & SHELL_W_OWNED) != 0;
        for (int j = 0; j < N_APPS; j++) if (AppOfWindow(&w[i]) == (int)g_apps[j]) pinned = true;
        if (pinned) continue;
        int j = k++;
        for (; j > 0 && id[j - 1] > w[i].id; j--) id[j] = id[j - 1];
        id[j] = w[i].id;
    }
    for (int i = 0; i < k && i < MAX_TASKS; i++) {
        Item *it = &g_item[g_nitem++];
        *it = (Item){ .kind = K_TASK, .arg = id[i] };
        snprintf(it->tip, sizeof(it->tip), "%s", WindowById(id[i])->title);
    }
    for (int i = 2; i < g_nitem; i++) {
        const NovaShellWindow *o = window_of(&g_item[i]);
        g_item[i].badge = o && (o->flags & SHELL_W_BADGE) && SysShell((unsigned)o->id, SHELL_BADGE, g_item[i].badge_px);
    }
}

/* The dock is centred; the tray (network, clock) is its own glass block at
 * the right edge */
static void layout(void)
{
    int sep = g_nitem > g_nfixed ? 13 : 0, y = STRIP_H - DOCK_H - 12;
    int dw = 2 * PAD + g_nitem * ITEM + (g_nitem - 1) * GAP + sep, tw = TRAY_W + g_nicon * TRAY_SLOT;
    g_tray = RECT(g_w - tw - 12, y, tw, DOCK_H);
    int dx = (g_w - dw) / 2;
    if (dx + dw > g_tray.x - 12) dx = g_tray.x - 12 - dw;                          /* narrow screens */
    if (dx < 12) dx = 12;
    g_box = RECT(dx, y, dw, DOCK_H);
    for (int i = 0; i < g_nitem; i++)
        g_item[i].r = RECT(dx + PAD + i * (ITEM + GAP) + (i >= g_nfixed ? sep : 0), y + (DOCK_H - ITEM) / 2 - 2, ITEM, ITEM);
    for (int i = 0; i < g_nicon; i++) g_icon[i].r = RECT(g_tray.x + 6 + i * TRAY_SLOT, y + 8, TRAY_SLOT - 2, DOCK_H - 16);
    g_net = RECT(g_tray.x + 6 + g_nicon * TRAY_SLOT, y + 8, 40, DOCK_H - 16);
    int cx = g_net.x + g_net.w + 4;
    g_clock = RECT(cx, y + 6, g_tray.x + g_tray.w - 6 - cx, DOCK_H - 12);
}

static NovaLayer look(void)
{
    NovaLayer l = GlassLayer(true);
    l.yields = 1;
    l.nrect = 2;
    l.rect[0] = (NovaLayerRect){ g_box.x, g_box.y, g_box.w, g_box.h };
    l.rect[1] = (NovaLayerRect){ g_tray.x, g_tray.y, g_tray.w, g_tray.h };
    return l;
}

/* On the screen */
static GdiRect on_screen(GdiRect r) { return RECT(r.x, r.y + g_h - STRIP_H, r.w, r.h); }

/* Programs ask where their icon is (Shell_NotifyIconGetRect) */
static void tell_places(void)
{
    static NovaShellPlace was[SHELL_TRAY_MAX];
    static int nwas = -1;
    NovaShellPlace p[SHELL_TRAY_MAX];
    memset(p, 0, sizeof(p));
    for (int i = 0; i < g_nicon; i++) {
        GdiRect r = on_screen(g_icon[i].r);
        p[i].slot = g_icon[i].t.slot;
        p[i].r = (NovaShellRect){ r.x, r.y, r.w, r.h };
    }
    if (g_nicon == nwas && !memcmp(p, was, sizeof(p))) return;
    if (SysShell((unsigned)g_nicon, SHELL_TRAY_PLACES, p)) { memcpy(was, p, sizeof(p)); nwas = g_nicon; }
}

static void hear(int slot, int what, GdiRect r)
{
    int say[3];
    r = on_screen(r);
    say[0] = what;
    say[1] = r.x + r.w / 2;
    say[2] = r.y + r.h / 2;
    SysShell((unsigned)slot, SHELL_TRAY_HEAR, say);
}

/* -----------------------------------------------------------------------
 * Drawing
 * ----------------------------------------------------------------------- */
static void tooltip(GdiRect over, const char *text)
{
    char buf[128];
    if (!text[0]) return;
    Fit(text, 300, buf, sizeof(buf), false);
    int w = GdiTextW(buf) + 20, h = GDI_FONT_H + 12, x = over.x + over.w / 2 - w / 2;
    if (x + w > g_w - 4) x = g_w - 4 - w;
    if (x < 4) x = 4;
    GdiRect r = RECT(x, g_box.y - 8 - h, w, h);
    GdiDropShadow(RECT(r.x, r.y + 2, r.w, r.h), 6, 8, 60);
    GdiRoundRect(r, 6, POP_BG, POP_LINE);
    GdiTextT(x + 10, r.y + 6, buf, POP_TEXT);
}

static void draw_item(Pane *p, int i)
{
    Item *it = &g_item[i];
    GdiRect r = it->r;
    const NovaShellWindow *w = window_of(it);
    bool active = w && (w->flags & SHELL_W_ACTIVE), over = Over(p, it->kind, it->arg);
    if (Aurora() && over) {
        r = RECT(r.x - 2, r.y - 7, r.w + 4, r.h + 4);
        GdiDropShadow(r, 10, 8, 70);
    }
    if (over || (it->kind == K_START && StartIsOpen() && !StartSearching()) || (it->kind == K_SEARCH && StartIsOpen() && StartSearching()))
        GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA + 8);
    /* A window that asks to be looked at (FlashWindowEx: a download done, a
     * message come in, an installer finished behind another window): its
     * button lit orange until it is activated, as the taskbar button stays
     * on Windows */
    if (w && (w->flags & SHELL_W_ATTENTION) && !active) GdiRoundAlpha(r, 8, GDI_C(0xF0, 0x96, 0x28), 170);
    int io = (r.w - ICON) / 2, go = (r.w - GLYPH) / 2;
    switch (it->kind) {
    case K_START:  AppDrawGlyph(GL_NOVA, r.x + go, r.y + go, GLYPH, ACCENT); break;
    case K_SEARCH: AppDrawGlyph(GL_SEARCH, r.x + go + 1, r.y + go + 1, GLYPH - 2, SH_TEXT); break;
    case K_APP:    AppDrawIcon((AppId)it->arg, r.x + io, r.y + io, ICON); break;
    case K_TASK:   if (w) DrawWindowIcon(w, r.x + io, r.y + io, ICON); break;
    }
    /* Its overlay icon (ITaskbarList3::SetOverlayIcon: a status, a count of
     * new messages): at the icon's bottom right, as Windows puts it */
    if (it->badge) GdiDrawImage(RECT(r.x + io + ICON - 13, r.y + io + ICON - 13, 18, 18), it->badge_px, 16, 16);
    /* A program's progress (ITaskbarList3: a copy, an upload, a download):
     * a bar under the icon in place of the running indicator, green,
     * yellow when paused, red after an error; an indeterminate one is a
     * short segment in the middle */
    if (w && w->progress_state) {
        GdiRect bar = RECT(r.x + 6, r.y + r.h, r.w - 12, 4);
        GdiColor c = w->progress_state == 4 ? GDI_C(0xE8, 0x4A, 0x4A) : w->progress_state == 8 ? GDI_C(0xE8, 0xC0, 0x3A) : GDI_C(0x3C, 0xC8, 0x6A);
        GdiRoundRect(bar, 2, SH_LINE, GDI_TRANSPARENT);
        int fw = w->progress_state == 1 ? bar.w / 3 : bar.w * (int)w->progress / 1000;
        int fx = w->progress_state == 1 ? bar.x + (bar.w - fw) / 2 : bar.x;
        if (fw > 0) GdiRoundRect(RECT(fx, bar.y, fw < 4 ? 4 : fw, bar.h), 2, c, GDI_TRANSPARENT);
    } else if (w) {                                        /* running: a pill under the icon, wider when it is active */
        int pw = active ? 14 : 5;
        GdiRoundRect(RECT(r.x + (r.w - pw) / 2, r.y + r.h + 1, pw, 3), 1, active ? ACCENT : SH_TEXT2, GDI_TRANSPARENT);
    }
    PaneHot(p, RECT(it->r.x - GAP / 2, g_box.y, it->r.w + GAP, g_box.h), it->kind, it->arg);
    if (i == g_nfixed - 1 && g_nitem > g_nfixed) GdiVLine(it->r.x + it->r.w + GAP / 2 + 6, g_box.y + 14, g_box.y + g_box.h - 14, SH_LINE);
}

static void paint(WND *w)
{
    Pane *p = w->user;
    p->n = 0;
    GlassEdge(g_box, 16);
    GlassEdge(g_tray, 16);
    for (int i = 0; i < g_nitem; i++) draw_item(p, i);
    for (int i = 0; i < g_nicon; i++) {
        GdiRect r = g_icon[i].r, ic = RECT(r.x + (r.w - TRAY_ICON) / 2, r.y + (r.h - TRAY_ICON) / 2, TRAY_ICON, TRAY_ICON);
        if (Over(p, K_TRAY, i)) GdiRoundAlpha(r, 8, GDI_WHITE, HOVER_ALPHA + 8);
        if (g_icon[i].t.pixels) GdiDrawImage(ic, g_icon[i].px, SHELL_ICON_PX, SHELL_ICON_PX);
        else GdiRoundRect(RECT(ic.x + 3, ic.y + 3, ic.w - 6, ic.h - 6), 3, GDI_TRANSPARENT, SH_TEXT2);
        PaneHot(p, r, K_TRAY, i);
    }
    if (Over(p, K_NET, 0)) GdiRoundAlpha(g_net, 8, GDI_WHITE, HOVER_ALPHA + 8);
    AppDrawGlyph(g_net_up ? GL_NETWORK : GL_NETWORK_OFF, g_net.x + (g_net.w - 20) / 2, g_net.y + (g_net.h - 20) / 2, 20, g_net_up ? SH_TEXT : SH_TEXT2);
    PaneHot(p, g_net, K_NET, 0);
    if (Over(p, K_CLOCK, 0)) GdiRoundAlpha(g_clock, 8, GDI_WHITE, HOVER_ALPHA + 8);
    int right = g_clock.x + g_clock.w - 10;
    GdiTextBold(right - GdiTextBoldW(g_clock_time), g_clock.y + 5, g_clock_time, SH_TEXT);
    GdiTextT(right - GdiTextW(g_clock_date), g_clock.y + 23, g_clock_date, SH_TEXT2);
    PaneHot(p, g_clock, K_CLOCK, 0);

    /* The tooltip of what the pointer is on (not while a menu or Start is up) */
    if (MenuIsOpen()) return;
    int k = p->over_kind, a = p->over_arg;
    for (int i = 0; i < g_nitem; i++)
        if (g_item[i].kind == k && g_item[i].arg == a && !(StartIsOpen() && i < 2)) tooltip(g_item[i].r, g_item[i].tip);
    if (k == K_CLOCK) tooltip(g_clock, g_clock_long);
    else if (k == K_NET) tooltip(g_net, g_net_tip);
    else if (k == K_TRAY && a < g_nicon) tooltip(g_icon[a].r, g_icon[a].t.tip);
}

/* -----------------------------------------------------------------------
 * The mouse
 * ----------------------------------------------------------------------- */
/* A program hears its icon's button go down and up, and opens its menu or
 * its window itself, as on Windows */
static void icon_click(int i, int down, int up)
{
    if (i >= g_nicon) return;
    int slot = g_icon[i].t.slot;
    GdiRect r = g_icon[i].r;
    hear(slot, down, r);
    hear(slot, up, r);
}

static void press(const Hot *h, bool dbl)
{
    int kind = h->kind, arg = h->arg;
    const NovaShellWindow *w;
    MenuClose();
    switch (kind) {
    case K_START:  StartOpen(!(StartIsOpen() && !StartSearching())); return;
    case K_SEARCH: StartOpen(true); return;
    }
    StartOpen(false);
    switch (kind) {
    case K_APP:   AppToggle((AppId)arg); break;
    case K_TASK:  if ((w = WindowById(arg))) WindowToggle(w); break;
    case K_CLOCK: AppToggle(APP_CALENDAR); break;
    case K_NET:   OpenSettings("network /ask"); break;
    case K_TRAY:  icon_click(arg, dbl ? H_LDBL : H_LDOWN, H_LUP); break;
    }
}

static void right_press(const Hot *h, int x)
{
    int kind = h->kind, arg = h->arg, y = g_h - STRIP_H + g_box.y - 6;
    const NovaShellWindow *w;
    ShellCloseAll();
    switch (kind) {
    case K_START: MenuForStart(x, y); break;
    case K_APP:   MenuForApp((AppId)arg, x, y); break;
    case K_TASK:  if ((w = WindowById(arg))) MenuForTask(w, x, y); break;
    case K_TRAY:  icon_click(arg, H_RDOWN, H_RUP); break;  /* the program's own menu */
    }
}

static void mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Pane *p = w->user;
    if (PaneHover(p, msg, x, y)) {
        UiRedraw(w);
        if (p->over_kind == K_TRAY && p->over_arg < g_nicon)       /* (programs refresh their tip as the pointer comes) */
            hear(g_icon[p->over_arg].t.slot, H_MOVE, g_icon[p->over_arg].r);
    }
    const Hot *h = PaneAt(p, x, y);
    if (!h) { if (msg == WM_MOUSE_DOWN) ShellCloseAll(); return; }
    if (msg == WM_MOUSE_DOWN || msg == WM_MOUSE_DBLCLK) press(h, msg == WM_MOUSE_DBLCLK);
    else if (msg == WM_MOUSE_RUP) right_press(h, x);
}

/* -----------------------------------------------------------------------
 * A program's balloon (NIF_INFO) over the tray: its icon (the program's,
 * or NIIF_INFO / WARNING / ERROR's mark), title, text and a close button
 * ----------------------------------------------------------------------- */
#define BALLOON_W     360
#define BALLOON_TICKS 600                                  /* (6 s; not while the pointer is on it) */
#define LINES         4
#define MARGIN        20
static Pane             g_balloon;
static NovaShellBalloon g_b;                               /* the one shown (seq; 0: none) */
static UINT32           g_b_px[SHELL_ICON_PX * SHELL_ICON_PX];
static UINT64           g_b_since;
static char             g_b_line[LINES][128];
static int              g_b_n, g_b_h;

/* @text in lines at most @maxw wide (at its line breaks, else between
 * words, else anywhere), at most LINES, the last cut with "..." */
static int wrap(const char *text, int maxw, char out[][128])
{
    int n = 0;
    const char *p = text;
    while (*p && n < LINES) {
        char line[128];
        int len = 0, brk = -1;
        while (p[len] && p[len] != '\n' && len < 127) {
            memcpy(line, p, (size_t)len + 1);
            line[len + 1] = '\0';
            if (GdiTextW(line) > maxw && len > 0) break;
            if (p[len] == ' ') brk = len;
            len++;
        }
        if (p[len] && p[len] != '\n' && brk > 0) len = brk;                         /* (between words) */
        memcpy(out[n], p, (size_t)len);
        out[n++][len] = '\0';
        p += len;
        while (*p == ' ') p++;
        if (*p == '\n') p++;
    }
    if (*p && n == LINES) {                                /* (more than fits) */
        char more[128 + 4];
        snprintf(more, sizeof(more), "%.120s...", out[n - 1]);
        Fit(more, maxw, out[n - 1], 128, false);
    }
    return n;
}

/* The balloon's icon in the tray hears @what; the tray itself, if it has none */
static void balloon_hear(int what)
{
    for (int i = 0; i < g_nicon; i++) if (g_icon[i].t.slot == g_b.slot) { hear(g_b.slot, what, g_icon[i].r); return; }
    hear(g_b.slot, what, g_tray);
}

static void balloon_end(int what)
{
    if (what) { balloon_hear(what); SysShell(g_b.seq, SHELL_BALLOON_END, NULL); }
    g_b.seq = 0;
    PaneClose(&g_balloon);
}

static bool balloon_mark(void) { unsigned k = g_b.flags & 0xF; return k >= 1 && k <= 3; }
static bool balloon_icon(void) { return balloon_mark() || ((g_b.flags & 0xF) == 4 && g_b.pixels); }

static void balloon_paint(WND *w)
{
    Pane *p = w->user;
    GdiRect r = RECT(MARGIN, MARGIN, BALLOON_W, g_b_h);
    unsigned kind = g_b.flags & 0xF;                       /* NIIF_INFO 1, WARNING 2, ERROR 3, USER 4 (its icon) */
    int tx = balloon_icon() ? 16 + 32 + 12 : 16, ix = r.x + 16, iy = r.y + 16, y = r.y + 14;
    p->n = 0;
    GdiDropShadowAround(RECT(r.x, r.y + 4, r.w, r.h), 16, 14, 70, r, 12);
    GdiRoundRect(r, 12, POP_BG, POP_LINE);
    if (balloon_mark()) {
        static const char *const mark[] = { "", "i", "!", "x" };
        GdiFillCircle(ix + 16, iy + 16, 15, kind == 1 ? GDI_C(0x3A, 0x8D, 0xE0) : kind == 2 ? GDI_C(0xF0, 0xA0, 0x20) : GDI_C(0xE0, 0x45, 0x45));
        GdiTextBold(ix + 16 - GdiTextBoldW(mark[kind]) / 2, iy + 16 - GDI_FONT_H / 2, mark[kind], GDI_WHITE);
    } else if (balloon_icon()) GdiDrawImage(RECT(ix, iy, 32, 32), g_b_px, SHELL_ICON_PX, SHELL_ICON_PX);
    if (g_b.title[0]) {
        char title[64];
        Fit(g_b.title, BALLOON_W - tx - 36, title, sizeof(title), true);
        GdiTextBold(r.x + tx, y, title, POP_TEXT);
        y += GDI_FONT_H + 6;
    }
    for (int i = 0; i < g_b_n; i++, y += GDI_FONT_H + 2) GdiTextT(r.x + tx, y, g_b_line[i], g_b.title[0] ? POP_TEXT2 : POP_TEXT);
    PaneHot(p, r, 1, 0);
    GdiRect x = RECT(r.x + r.w - 32, r.y + 8, 24, 24);     /* close */
    if (p->over_kind) GdiTextCenter(x.x, x.y + 4, x.w, "x", POP_TEXT2);
    PaneHot(p, x, 1, 1);
}

/* A click: the program hears NIN_BALLOONUSERCLICK (NIN_BALLOONTIMEOUT for
 * the close button, as on Windows; a toast's hears NIN_BALLOONHIDE, so
 * twinapi.appcore can tell the user's closing it from its time running
 * out) and the balloon goes */
static void balloon_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Pane *p = w->user;
    if (PaneHover(p, msg, x, y)) UiRedraw(w);
    const Hot *h = msg == WM_MOUSE_DOWN || msg == WM_MOUSE_DBLCLK ? PaneAt(p, x, y) : NULL;
    if (h) balloon_end(!h->arg ? H_BALLOON_CLICK : g_b.toast ? H_BALLOON_HIDE : H_BALLOON_TIMEOUT);
}

/* A new one shows, and one shown long enough goes; the time stops while
 * the pointer is on it, and while it cannot show (it waits) */
static void balloon_tick(void)
{
    static NovaShellBalloon b;
    UINT64 now = UiTicks();
    if (!g_state.balloon) { if (g_b.seq) balloon_end(0); return; }
    if (StartIsOpen() || MenuIsOpen() || (g_state.flags & SHELL_COVERED) || !(g_state.flags & SHELL_ON_SCREEN)) {
        PaneClose(&g_balloon);
        g_b_since = now;
        return;
    }
    if (g_state.balloon != g_b.seq || !g_balloon.w) {
        if (!SysShell(0, SHELL_BALLOON, &b)) return;
        bool another = b.seq != g_b.seq;
        g_b = b;
        g_b_since = now;
        if (g_b.pixels && !SysShell((unsigned)g_b.slot, SHELL_TRAY_PIXELS, g_b_px)) g_b.pixels = 0;
        g_b_n = wrap(g_b.text, BALLOON_W - (balloon_icon() ? 60 : 16) - 36, g_b_line);
        g_b_h = 16 + (g_b.title[0] ? GDI_FONT_H + 6 : 0) + g_b_n * (GDI_FONT_H + 2) + 14;
        if (g_b_h < 64) g_b_h = 64;
        GdiRect t = on_screen(g_tray);
        int x = t.x + t.w - BALLOON_W;
        if (x < 4) x = 4;
        NovaLayer l = PlainLayer(true);
        l.yields = 1;
        l.radius = 12;
        l.rect[0] = (NovaLayerRect){ MARGIN, MARGIN, BALLOON_W, g_b_h };
        PaneClose(&g_balloon);
        if (!PaneOpen(&g_balloon, "Notification", 0, RECT(x - MARGIN, t.y - 10 - g_b_h - MARGIN, BALLOON_W + 2 * MARGIN, g_b_h + 2 * MARGIN), &l)) return;
        g_balloon.w->on_paint = balloon_paint;
        g_balloon.w->on_mouse = balloon_mouse;
        WmShow(g_balloon.w);
        if (another) balloon_hear(H_BALLOON_SHOW);
        return;
    }
    if (g_balloon.over_kind) g_b_since = now;
    if (now - g_b_since >= BALLOON_TICKS) balloon_end(H_BALLOON_TIMEOUT);
}

/* -----------------------------------------------------------------------
 * The window
 * ----------------------------------------------------------------------- */
void DockUpdate(void)
{
    if (!g_dock.w) return;
    GdiRect box = g_box, tray = g_tray;
    read_tray();
    read_items();
    layout();
    if (memcmp(&box, &g_box, sizeof(box)) || memcmp(&tray, &g_tray, sizeof(tray))) {
        NovaLayer l = look();
        WmSetLook(g_dock.w, &l);
    }
    tell_places();
    UiRedraw(g_dock.w);
}

static bool tick(WND *w)
{
    static int turn;
    if (++turn % 5 == 1) {                                 /* the network, twice a second */
        char tip[sizeof(g_net_tip)];
        bool up = SysNetwork(tip, sizeof(tip));
        if (up != g_net_up || strcmp(tip, g_net_tip)) {
            g_net_up = up;
            strcpy(g_net_tip, tip);
            UiRedraw(w);
        }
    }
    balloon_tick();
    ShellTick();                                           /* (may open this window anew: nothing after it) */
    return false;
}

void DockPlace(void)
{
    g_w = g_state.monitor[0].w;
    g_h = g_state.monitor[0].h;
    PaneClose(&g_balloon);
    PaneClose(&g_dock);
    read_tray();
    read_items();
    layout();
    NovaLayer l = look();
    if (!PaneOpen(&g_dock, "Dock", 0, RECT(0, g_h - STRIP_H, g_w, STRIP_H), &l)) return;
    g_dock.w->on_paint = paint;
    g_dock.w->on_mouse = mouse;
    g_dock.w->on_tick = tick;
    WmShow(g_dock.w);
    tell_places();
}

/* -----------------------------------------------------------------------
 * Alt+Tab (the kernel has the keys: kernel/wm/desktop.c)
 * ----------------------------------------------------------------------- */
#define CARD_W 168
#define CARD_H 132
#define CARD_GAP 12
static Pane g_switch;
static int  g_cols;

static void switch_paint(WND *w)
{
    GdiRect c = WmClientRect(w), box = RECT(24, 24, c.w - 48, c.h - 48);
    GdiDropShadowAround(RECT(box.x, box.y + 4, box.w, box.h), 12, 20, 90, box, 12);
    GdiRoundRect(box, 12, GDI_C(0x20, 0x20, 0x20), POP_LINE);
    for (int i = 0; i < g_state.switch_n; i++) {
        const NovaShellWindow *o = WindowById(g_state.switch_id[i]);
        bool sel = i == g_state.switch_sel;
        char t[64];
        if (!o) continue;
        int x = box.x + 8 + CARD_GAP + (i % g_cols) * (CARD_W + CARD_GAP), y = box.y + 8 + CARD_GAP + (i / g_cols) * (CARD_H + CARD_GAP);
        GdiRoundRect(RECT(x, y, CARD_W, CARD_H), 8, sel ? GDI_C(0x3A, 0x3A, 0x3A) : POP_BG, sel ? GDI_C(0x60, 0xB8, 0xF8) : POP_LINE);
        if (sel) GdiRoundRect(RECT(x - 2, y - 2, CARD_W + 4, CARD_H + 4), 10, GDI_TRANSPARENT, GDI_C(0x60, 0xB8, 0xF8));
        DrawWindowIcon(o, x + (CARD_W - 48) / 2, y + 22, 48);
        Fit(o->title, CARD_W - 16, t, sizeof(t), false);
        GdiTextCenter(x, y + 84, CARD_W, t, POP_TEXT);
        if (o->flags & SHELL_W_MINIMIZED) GdiTextCenter(x, y + 104, CARD_W, "Minimized", POP_TEXT2);
    }
}

void SwitcherUpdate(void)
{
    static int shown, sel;
    int n = g_state.switch_n;
    if (!n) { PaneClose(&g_switch); return; }
    if (g_switch.w && n == shown) {
        if (sel != g_state.switch_sel) UiRedraw(g_switch.w);
        sel = g_state.switch_sel;
        return;
    }
    PaneClose(&g_switch);
    shown = n;
    sel = g_state.switch_sel;
    int most = (g_w - 80) / (CARD_W + CARD_GAP);
    if (most < 1) most = 1;
    g_cols = n < most ? n : most;
    int rows = (n + g_cols - 1) / g_cols, w = g_cols * (CARD_W + CARD_GAP) + CARD_GAP + 16, h = rows * (CARD_H + CARD_GAP) + CARD_GAP + 16;
    int x = (g_w - w) / 2, y = (g_h - h) / 2 - 40;
    NovaLayer l = PlainLayer(true);
    l.rect[0] = (NovaLayerRect){ 24, 24, w, h };
    if (!PaneOpen(&g_switch, "Alt+Tab", 0, RECT(x - 24, y - 24, w + 48, h + 48), &l)) return;
    g_switch.w->on_paint = switch_paint;
    WmShow(g_switch.w);
}
