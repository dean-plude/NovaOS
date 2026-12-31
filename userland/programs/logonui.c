/*
 * logonui.exe — the sign-in and lock screen, and User Account Control's
 * prompt (Windows' LogonUI.exe and consent.exe), and what is on the screen
 * while the machine restarts or shuts down
 *
 * The desktop starts it as the system, and again if it ends
 * (kernel/wm/desktop.c).  The kernel says what is wanted and does what the
 * user answers (kernel/wm/logon.c, novalogon.h); lsass.exe checks the
 * passwords.  While one of these is wanted, its window, over everything,
 * is the only one with the keyboard and the mouse, and other programs
 * cannot reach it.
 *
 * Windows 11's sign-in screen: the desktop behind it frosted, the time and
 * date at the top, the account's picture or initial with its name below,
 * and the password box with its arrow; with more than one account the
 * others are listed in the corner.  A wrong password says so and refuses
 * the next try for a second.
 *
 * The prompt: the desktop behind it dimmed, "Do you want to allow this app
 * to make changes to your device?", the program's name, its publisher
 * (NovaOS checks no signature here yet: "Unknown") and where it is, then
 * Yes and No, or an administrator's user name and password.  Alt+Y and
 * Alt+N answer, Esc is No, Enter presses the focused button (Yes at first)
 * or, with the boxes, Yes; Tab moves between them.
 */
#include <novaui.h>
#include <stdio.h>
#include <string.h>
#include "logonui/ask.h"

#define C_TEXT    GDI_WHITE
#define C_ACCENT  UI_ACCENT_BG
#define C_NIGHT   GDI_C(0x0B, 0x1E, 0x3A)
#define ST_LOGON_FAILURE 0xC000006Du

static NovaLogon g_now;                     /* what is wanted */
static WND      *g_win;                     /* its window */
static unsigned  g_shown;                   /* ... for this one of them (serial); 0 none */
static int       g_w, g_h;                  /* the screen */
static int       g_sel;                     /* the account chosen */
static int       g_focus;                   /* the prompt: 0 user name, 1 password, 2 Yes, 3 No */
static char      g_user[LOGON_NAME_MAX + 1], g_pw[LOGON_PASSWORD_MAX + 1];
static int       g_userlen, g_pwlen;
static const char *g_msg;
static unsigned  g_tries;                   /* the last try that g_msg is about */
static UINT64    g_retry_at;                /* a wrong password: the next try not before (UiTicks) */

static bool sign_in_screen(void) { return g_now.screen == LOGON_BOOT || g_now.screen == LOGON_LOCK; }
static bool leaving(void)        { return g_now.screen >= LOGON_RESTARTING; }
static bool credentials(void)    { return g_now.screen == LOGON_CREDENTIALS; }

static void forget(void) { Wipe(g_pw, sizeof(g_pw)); g_pwlen = 0; }
static void redraw(void) { UiWake(g_win ? g_win->hwnd : NULL); }

/* What the user did with what is shown; the password is forgotten */
static void tell(unsigned op, unsigned rid, bool yes)
{
    static NovaLogon q;
    q.op = op;
    q.serial = g_shown;
    q.rid = rid;
    q.yes = yes;
    snprintf(q.name, sizeof(q.name), "%s", g_user);
    snprintf(q.password, sizeof(q.password), "%s", g_pw);
    AskTell(&q);
    forget();
    g_msg = NULL;
}

/* A typed character at the end of @s, or Backspace; whether it was either */
static bool edit(char *s, int *n, int max, const KeyEvent *k)
{
    if (k->scancode == KEY_BACKSPACE) {
        if (*n) s[--*n] = 0;
        return true;
    }
    if (k->ctrl || k->alt || k->ch < 0x20 || k->ch >= 0x7F || *n >= max) return false;
    s[(*n)++] = k->ch;
    s[*n] = 0;
    return true;
}

/* -----------------------------------------------------------------------
 * The sign-in and lock screen
 * ----------------------------------------------------------------------- */
#define FIELD_W 296
#define FIELD_H 36
#define TILE_W  232
#define TILE_H  48
#define L_DIM   GDI_C(0xC8, 0xD2, 0xE0)
#define L_ERROR GDI_C(0xFF, 0xB4, 0xA9)

static GdiRect l_field(void)  { return RECT(g_w / 2 - FIELD_W / 2, g_h / 2 + 52, FIELD_W, FIELD_H); }
static GdiRect l_arrow(void)  { GdiRect f = l_field(); return RECT(f.x + f.w - FIELD_H, f.y, FIELD_H, FIELD_H); }
static GdiRect l_button(void) { return RECT(g_w / 2 - 80, g_h / 2 + 52, 160, FIELD_H); }
static GdiRect l_tile(int i)  { return RECT(24, g_h - 24 - ((int)g_now.accounts - i) * (TILE_H + 8), TILE_W, TILE_H); }

static const char *full_name(const LogonAccount *a) { return a->full[0] ? a->full : a->name; }

static void avatar(int x, int y, int rad, const LogonAccount *a, bool large)
{
    GdiRect r = RECT(x - rad, y - rad, 2 * rad, 2 * rad);
    if (a->picture[0] && UiDrawPicture(a->picture, r)) { GdiRoundBorderAlpha(r, rad / 4, GDI_WHITE, 140); return; }
    GdiFillCircle(x, y, rad, C_ACCENT);
    char c = a->name[0], s[2] = { c >= 'a' && c <= 'z' ? (char)(c - 32) : c, 0 };
    if (large) GdiTextLarge(x - GdiTextLargeW(s) / 2, y - GDI_LARGE_H / 2, s, C_TEXT);
    else GdiTextCenter(x - rad, y - GDI_FONT_H / 2, 2 * rad, s, C_TEXT);
}

static void paint_clock(void)
{
    static const char *const months[12] = { "January", "February", "March", "April", "May", "June", "July",
                                            "August", "September", "October", "November", "December" };
    static const char *const days[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const int off[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    UiTime t;
    UiLocalTime(&t);
    int m = t.month >= 1 && t.month <= 12 ? t.month : 1, yy = t.year - (m < 3);
    int dow = (yy + yy / 4 - yy / 100 + yy / 400 + off[m - 1] + t.day) % 7, top = g_h / 8;
    char clock[16], date[48];
    snprintf(clock, sizeof(clock), "%d:%02d", t.hour % 12 ? t.hour % 12 : 12, t.minute);
    snprintf(date, sizeof(date), "%s, %s %d", days[dow], months[m - 1], t.day);
    GdiTextLarge(g_w / 2 - GdiTextLargeW(clock) / 2, top, clock, C_TEXT);
    GdiTextShadowCenter(0, top + GDI_LARGE_H + 4, g_w, date, C_TEXT, 120);
}

static void paint_sign_in(void)
{
    int cx = g_w / 2, cy = g_h / 2;
    GdiRect all = RECT(0, 0, g_w, g_h);
    /* (nobody's desktop is behind it yet, or it is another account's: the
     * wallpaper, small and drawn large, which blurs it) */
    if (g_now.screen == LOGON_BOOT && UiDrawPicture("C:\\Windows\\Web\\Wallpaper\\Aurora-Sunrise.png", all)) GdiAlphaFill(all, C_NIGHT, 110);
    paint_clock();
    if (g_sel >= (int)g_now.accounts) return;

    const LogonAccount *a = &g_now.account[g_sel];
    const char *name = full_name(a);
    bool mine = a->rid == g_now.me;
    avatar(cx, cy - 64, 56, a, true);
    GdiTextLarge(cx - GdiTextLargeW(name) / 2, cy + 6, name, C_TEXT);
    if (a->password) {
        GdiRect f = l_field(), ar = l_arrow();
        GdiRoundAlpha(f, 6, GDI_WHITE, 40);
        GdiRoundBorderAlpha(f, 6, GDI_WHITE, 110);
        if (!g_pwlen) GdiTextT(f.x + 12, f.y + (FIELD_H - GDI_FONT_H) / 2, "Password", L_DIM);
        int max = (f.w - FIELD_H - 16) / 12;
        for (int i = 0; i < g_pwlen && i < max; i++) GdiFillCircle(f.x + 16 + i * 12, f.y + FIELD_H / 2, 4, C_TEXT);
        GdiRoundRect(RECT(ar.x + 4, ar.y + 4, ar.w - 8, ar.h - 8), 4, C_ACCENT, GDI_TRANSPARENT);
        int ax = ar.x + ar.w / 2, ay = ar.y + ar.h / 2;
        GdiPoint tri[3] = { { (ax - 4) * 16, (ay - 7) * 16 }, { (ax + 5) * 16, ay * 16 }, { (ax - 4) * 16, (ay + 7) * 16 } };   /* (1/16 px) */
        GdiFillPolygon(tri, 3, C_TEXT);
    } else {
        GdiRect b = l_button();
        GdiRoundAlpha(b, 6, GDI_WHITE, 46);
        GdiRoundBorderAlpha(b, 6, GDI_WHITE, 110);
        GdiTextCenter(b.x, b.y + (FIELD_H - GDI_FONT_H) / 2, b.w, g_now.screen == LOGON_LOCK && mine ? "Unlock" : "Sign in", C_TEXT);
    }
    int below = l_field().y + FIELD_H;
    if (g_now.checking) GdiTextShadowCenter(0, below + 16, g_w, "Signing in...", C_TEXT, 140);
    else if (g_msg) GdiTextShadowCenter(0, below + 16, g_w, g_msg, L_ERROR, 140);
    if (g_now.screen == LOGON_LOCK && mine) GdiTextShadowCenter(0, below + 40, g_w, "Locked", L_DIM, 120);
    else if (a->signed_in && !mine) GdiTextShadowCenter(0, below + 40, g_w, "Signed in", L_DIM, 120);

    /* the accounts to choose from (another one switches in: its own
     * desktop, the others' programs still running behind it) */
    for (int i = 0; g_now.accounts > 1 && i < (int)g_now.accounts; i++) {
        const LogonAccount *o = &g_now.account[i];
        GdiRect r = l_tile(i);
        GdiRoundAlpha(r, 6, GDI_WHITE, i == g_sel ? 60 : 22);
        avatar(r.x + 24, r.y + TILE_H / 2, 16, o, false);
        int ty = o->signed_in ? r.y + 6 : r.y + (TILE_H - GDI_FONT_H) / 2;
        GdiTextT(r.x + 52, ty, full_name(o), C_TEXT);
        if (o->signed_in) GdiTextT(r.x + 52, ty + GDI_FONT_H + 1, "Signed in", L_DIM);
    }
}

static void submit(void)
{
    if (!g_now.checking && UiTicks() >= g_retry_at && g_sel < (int)g_now.accounts)
        tell(LOGON_SIGN_IN, g_now.account[g_sel].rid, true);
}

static void choose(int i)
{
    if (g_now.checking || i < 0 || i >= (int)g_now.accounts || i == g_sel) return;
    g_sel = i;
    forget();
    g_msg = NULL;
}

static void key_sign_in(const KeyEvent *k)
{
    int n = (int)g_now.accounts;
    bool up = k->extended && k->scancode == KEY_UP, down = k->extended && k->scancode == KEY_DOWN;
    if (g_now.checking || !n) return;
    if (k->scancode == KEY_ENTER && !k->alt) submit();
    else if (k->scancode == KEY_ESC) { forget(); g_msg = NULL; }
    else if (up || down || k->scancode == KEY_TAB) choose((g_sel + (up ? n - 1 : 1)) % n);
    else if (g_now.account[g_sel].password && edit(g_pw, &g_pwlen, LOGON_PASSWORD_MAX, k)) g_msg = NULL;
}

static void press_sign_in(int x, int y)
{
    for (int i = 0; g_now.accounts > 1 && i < (int)g_now.accounts; i++)
        if (UiHit(l_tile(i), x, y)) { choose(i); return; }
    if (g_sel < (int)g_now.accounts && UiHit(g_now.account[g_sel].password ? l_arrow() : l_button(), x, y)) submit();
}

/* -----------------------------------------------------------------------
 * UAC's prompt
 * ----------------------------------------------------------------------- */
#define DLG_W     456
#define BOX_H     32
#define P_DIM     GDI_C(0xC5, 0xC5, 0xC5)
#define P_ERROR   GDI_C(0xFF, 0x99, 0xA4)

static GdiRect p_dialog(void) { int h = credentials() ? 376 : 300; return RECT(g_w / 2 - DLG_W / 2, g_h / 2 - h / 2, DLG_W, h); }
static GdiRect p_box(int i)   { GdiRect d = p_dialog(); return RECT(d.x + 24, d.y + 196 + i * (BOX_H + 10), DLG_W - 48, BOX_H); }
static GdiRect p_button(int i)                             /* 0 Yes, 1 No */
{
    GdiRect d = p_dialog();
    int w = (DLG_W - 48 - 8) / 2;
    return RECT(d.x + 24 + i * (w + 8), d.y + d.h - 16 - BOX_H, w, BOX_H);
}

static const char *program(void)
{
    const char *base = g_now.path;
    for (const char *c = g_now.path; *c; c++) if (*c == '\\' || *c == '/') base = c + 1;
    return base;
}

static void paint_box(int i, const char *hint)
{
    GdiRect f = p_box(i);
    int ty = f.y + (BOX_H - GDI_FONT_H) / 2;
    GdiRoundRect(f, 4, GDI_C(0x1F, 0x1F, 0x1F), g_focus == i ? C_ACCENT : GDI_C(0x60, 0x60, 0x60));
    if (g_focus == i) GdiFillRect(RECT(f.x + 4, f.y + f.h - 2, f.w - 8, 2), C_ACCENT);
    if (i == 0 && g_userlen) GdiTextT(f.x + 10, ty, g_user, C_TEXT);
    else if (i == 1 && g_pwlen) {
        int max = (f.w - 20) / 10;
        for (int k = 0; k < g_pwlen && k < max; k++) GdiFillCircle(f.x + 14 + k * 10, f.y + BOX_H / 2, 3, C_TEXT);
    } else GdiTextT(f.x + 10, ty, hint, P_DIM);
}

static void paint_button(int i)
{
    GdiRect b = p_button(i);
    GdiRoundRect(b, 4, i ? GDI_C(0x3C, 0x3C, 0x3C) : C_ACCENT, g_focus == 2 + i ? C_TEXT : GDI_TRANSPARENT);
    GdiTextCenter(b.x, b.y + (BOX_H - GDI_FONT_H) / 2, b.w, i ? "No" : "Yes", C_TEXT);
}

static void paint_prompt(void)
{
    GdiRect d = p_dialog();
    int x = d.x + 24, y = d.y + 20;
    GdiDropShadow(d, 8, 24, 120);
    GdiRoundRect(d, 8, GDI_C(0x2B, 0x2B, 0x2B), GDI_C(0x45, 0x45, 0x45));
    GdiTextT(x, y, "User Account Control", P_DIM);
    GdiTextBold(x, y + 30, "Do you want to allow this app to make", C_TEXT);
    GdiTextBold(x, y + 50, "changes to your device?", C_TEXT);

    /* the program: its initial, its name, publisher and location */
    const char *name = program();
    char ini[2] = { name[0] >= 'a' && name[0] <= 'z' ? (char)(name[0] - 32) : name[0], 0 };
    GdiRoundRect(RECT(x, y + 86, 32, 32), 4, C_ACCENT, GDI_TRANSPARENT);
    GdiTextCenter(x, y + 86 + (32 - GDI_FONT_H) / 2, 32, ini, C_TEXT);
    GdiTextBold(x + 44, y + 86, name, C_TEXT);
    GdiTextT(x + 44, y + 104, "Publisher: Unknown", P_DIM);
    char where[200];
    snprintf(where, sizeof(where), "Program location: %s", g_now.path);
    while (GdiTextW(where) > DLG_W - 48 && strlen(where) > 24) {   /* (a long path: the end kept) */
        size_t n = strlen(where);
        memmove(where + 18, where + 22, n - 21);
        memcpy(where + 18, "...", 3);
    }
    GdiTextT(x, y + 136, where, P_DIM);

    if (credentials()) {
        GdiTextT(x, y + 160, "To continue, enter an admin user name and password.", C_TEXT);
        paint_box(0, "User name");
        paint_box(1, "Password");
        const char *msg = g_now.checking ? "Checking..." : g_msg;
        if (msg) GdiTextT(x, p_box(1).y + BOX_H + 6, msg, g_now.checking ? P_DIM : P_ERROR);
    }
    int foot = p_button(0).y - 16;
    GdiFillRect(RECT(d.x + 1, foot, d.w - 2, d.y + d.h - foot - 8), GDI_C(0x20, 0x20, 0x20));
    paint_button(0);
    paint_button(1);
}

static void answer(bool yes)
{
    if (yes && credentials() && (g_now.checking || UiTicks() < g_retry_at)) return;
    tell(LOGON_ANSWER, 0, yes);
}

static void key_prompt(const KeyEvent *k)
{
    bool left = k->extended && k->scancode == KEY_LEFT, right = k->extended && k->scancode == KEY_RIGHT;
    if (k->alt && k->scancode == 0x15) answer(true);                                 /* Alt+Y */
    else if ((k->alt && k->scancode == 0x31) || k->scancode == KEY_ESC) answer(false);   /* Alt+N */
    else if (k->scancode == KEY_ENTER) answer(g_focus != 3);
    else if (k->scancode == KEY_TAB || left || right) {
        int first = credentials() ? 0 : 2, n = 4 - first;
        g_focus = first + (g_focus - first + (k->shift || left ? n - 1 : 1)) % n;
    } else if (!g_now.checking && g_focus < 2) {
        if (g_focus ? edit(g_pw, &g_pwlen, LOGON_PASSWORD_MAX, k) : edit(g_user, &g_userlen, LOGON_NAME_MAX, k)) g_msg = NULL;
    }
}

static void press_prompt(int x, int y)
{
    if (UiHit(p_button(0), x, y)) answer(true);
    else if (UiHit(p_button(1), x, y)) answer(false);
    else for (int i = 0; credentials() && i < 2; i++) if (UiHit(p_box(i), x, y)) g_focus = i;
}

/* -----------------------------------------------------------------------
 * The window
 * ----------------------------------------------------------------------- */
/* The machine goes */
static bool g_painted, g_told;                             /* what says so was drawn; the kernel knows */
static void paint_leaving(void)
{
    const char *says = g_now.screen == LOGON_RESTARTING ? "Restarting" : g_now.screen == LOGON_SHUTTING_DOWN ? "Shutting down" :
                       "It's now safe to turn off your computer";
    GdiTextCenter(0, g_h / 2 - GDI_FONT_H / 2, g_w, says, C_TEXT);
    g_painted = true;
}

static void on_paint(WND *w)
{
    (void)w;
    if (leaving()) paint_leaving();
    else if (sign_in_screen()) paint_sign_in();
    else paint_prompt();
}

static void on_key(WND *w, const KeyEvent *k)
{
    (void)w;
    if (leaving()) return;
    if (sign_in_screen()) key_sign_in(k);
    else key_prompt(k);
}

static void on_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    (void)w;
    if (leaving() || (msg != WM_MOUSE_DOWN && msg != WM_MOUSE_DBLCLK)) return;
    if (sign_in_screen()) press_sign_in(x, y);
    else press_prompt(x, y);
}

static void show(void);

/* The clock's minute, and another display mode */
static bool on_tick(WND *w)
{
    static int minute;
    static bool fresh;
    UiTime t;
    int sw = g_w, sh = g_h;
    (void)w;
    UiLocalTime(&t);
    UiScreen(0, &sw, &sh);
    if (sw != g_w || sh != g_h) { show(); return false; }
    if (leaving()) {
        if (g_painted && !g_told) { g_told = true; tell(LOGON_SHOWN, 0, false); }   /* (what was drawn is in its window by now) */
        return false;
    }
    bool changed = t.minute != minute || fresh;
    minute = t.minute;
    fresh = false;
    return changed;
}

static void on_close(WND *w) { if (g_win == w) g_win = NULL; }

/* The window for what is wanted now, in place of the last one */
static void show(void)
{
    static const NovaLayer frosted = { LAYER_SECURE, 0, 28, (int)C_NIGHT, 150 }, dimmed = { LAYER_SECURE, 0, 0, (int)GDI_BLACK, 150 },
                           plain = { LAYER_SECURE, 0, 0, (int)C_NIGHT, 255 };
    if (g_win) WmDestroyWindow(g_win);
    UiScreen(0, &g_w, &g_h);
    g_painted = g_told = false;
    g_win = WmOpenLayer(leaving() ? "Goodbye" : sign_in_screen() ? "Sign in" : "User Account Control", 0, 0, 0, g_w, g_h,
                        leaving() ? &plain : sign_in_screen() ? &frosted : &dimmed);
    if (!g_win) return;
    g_win->on_paint = on_paint;
    g_win->on_key = on_key;
    g_win->on_mouse = on_mouse;
    g_win->on_tick = on_tick;
    g_win->on_close = on_close;
    WmShow(g_win);
}

static void on_news(void)
{
    unsigned rid = g_shown && g_sel < (int)g_now.accounts ? g_now.account[g_sel].rid : 0;
    AskNow(&g_now);
    bool fresh = g_now.serial != g_shown;
    if (fresh) {                                           /* another one is wanted, or none */
        if (g_win) WmDestroyWindow(g_win);
        g_shown = 0;
        forget();
        g_user[0] = 0;
        g_userlen = 0;
        g_msg = NULL;
        g_tries = g_now.tries;
        g_retry_at = 0;
        g_focus = credentials() ? 0 : 2;
        rid = g_now.rid;
        if (!g_now.screen) return;
        g_shown = g_now.serial;
    }
    g_sel = 0;
    for (unsigned i = 0; i < g_now.accounts; i++) if (g_now.account[i].rid == rid) g_sel = (int)i;
    if (g_now.tries != g_tries) {
        bool wrong = g_now.status == ST_LOGON_FAILURE;
        g_tries = g_now.tries;
        g_msg = sign_in_screen() ? (wrong ? "The password is incorrect. Try again." : "Signing in isn't available right now. Try again.")
                                 : (wrong ? "The user name or password is incorrect." : "This isn't available right now. Try again.");
        if (wrong) g_retry_at = UiTicks() + 100;
        g_focus = 1;
    }
    if (!fresh) { redraw(); return; }
    show();
    if (leaving()) return;
    /* (the tests type once these lines are there: the window has the keyboard) */
    if (sign_in_screen()) UiLog("[LOGON] %s screen (%s)\n", g_now.screen == LOGON_LOCK ? "Lock" : "Sign-in", g_now.account[g_sel].name);
    else UiLog("[UAC] %s prompt for %s\n", credentials() ? "Credential" : "Consent", g_now.path);
}

int main(void)
{
    UiStay(on_news);
    return AskStart() ? WmRun() : 1;
}
