/*
 * welcome.exe — "Welcome to NovaOS": the first-boot setup
 *
 *   welcome              all its screens again, by hand
 *   welcome /firstboot   the same, without a way to cancel
 *   welcome /timezone    the time zone page alone (Settings)
 *   welcome /keyboard    the keyboard page alone (Settings)
 *
 * The first time an installed NovaOS starts (Setup put it on this disk and
 * nobody has finished these screens yet), the desktop starts this program
 * before anything else: a welcome, the user's name, the time zone, the
 * keyboard layout, the display resolution, and a last page that hands
 * over to the desktop.
 * Nothing here needs the Terminal.  The answers go where Windows keeps
 * them (welcome/system.c):
 *
 *   the name of the account signed in (NetUserSetInfo)
 *   HKLM\SOFTWARE\NovaOS\Setup  UserName, TimeZone, FirstBootDone (1 once finished)
 *   HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion  RegisteredOwner
 *   the time zone (SetDynamicTimeZoneInformation)
 *   HKCU\Keyboard Layout\Preload "1" (SPI_SETDEFAULTINPUTLANG)
 *   the display mode (ChangeDisplaySettings)
 *
 * All but the last two are an administrator's to change: the desktop
 * starts it as one, and started any other way it asks (novaui-admin.manifest).
 */
#include <novaui.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "welcome/system.h"

enum { PG_WELCOME, PG_NAME, PG_TIMEZONE, PG_KEYBOARD, PG_DISPLAY, PG_DONE, N_PAGES };

#define W        720
#define H        480
#define SIDE_W   200
#define PAD      28
#define BTN_W    132
#define BTN_H    32
#define NAME_MAX 20                    /* Windows' limit for a user name */
#define CHIP_W   108
#define CHIP_H   36
#define CHIP_GAP 8
#define MAX_MODES 20
#define ROW_H    26                    /* Time zone: a row of the list */
#define FIND_MAX 24
#define TEST_MAX 40                    /* Keyboard: what the test field holds */

typedef struct {
    int  page;
    char name[NAME_MAX + 1];
    int  len;
    int  mode;                         /* Display: the chosen mode, an index into the list */
    int  tz, tz_top;                   /* Time zone: the chosen zone (welcome/system.h), the first row shown */
    char find[FIND_MAX + 1];           /* ... the text typed to find one */
    int  flen;
    int  kbd, kbd_top;                 /* Keyboard: the chosen layout (welcome/system.h), the first row shown */
    UINT16 test[TEST_MAX + 1];         /* ... what was typed to try it */
    int  tlen;
    bool first;                        /* opened at first boot (not by `start welcome`) */
    bool tz_only;                      /* only the time zone page (from Settings) */
    bool kbd_only;                     /* only the keyboard page (from Settings) */
} Welcome;

/* ---------------------------------------------------------------------------
 * The user's name
 * ------------------------------------------------------------------------- */
/* A character Windows allows in a user name */
static bool name_char(char c)
{
    return c >= ' ' && c <= '~' && !strchr("\"/\\[]:;|=,+*?<>@", c);
}

/* The name without its leading and trailing spaces, if one is left
 * (and it does not end with a dot, which Windows refuses) */
static bool name_ok(const Welcome *s, char *out)
{
    int a = 0, b = s->len;
    while (a < b && s->name[a] == ' ') a++;
    while (b > a && s->name[b - 1] == ' ') b--;
    if (a == b || s->name[b - 1] == '.') return false;
    if (out) { memcpy(out, s->name + a, (size_t)(b - a)); out[b - a] = '\0'; }
    return true;
}

/* ---------------------------------------------------------------------------
 * Layout (client-relative)
 * ------------------------------------------------------------------------- */
static GdiRect r_next(GdiRect c) { return RECT(c.w - PAD - BTN_W, c.h - PAD - BTN_H, BTN_W, BTN_H); }
static GdiRect r_back(GdiRect c) { return RECT(c.w - PAD - 2 * BTN_W - 12, c.h - PAD - BTN_H, BTN_W, BTN_H); }
static GdiRect r_field(void)     { return RECT(SIDE_W + PAD, PAD + 110, W - SIDE_W - 2 * PAD, 40); }
static int     mode_cols(void)   { return (W - SIDE_W - 2 * PAD + CHIP_GAP) / (CHIP_W + CHIP_GAP); }
static GdiRect r_chip(int i)
{
    return RECT(SIDE_W + PAD + (i % mode_cols()) * (CHIP_W + CHIP_GAP),
                PAD + 96 + (i / mode_cols()) * (CHIP_H + CHIP_GAP), CHIP_W, CHIP_H);
}
static GdiRect off(GdiRect r, GdiRect c) { r.x += c.x; r.y += c.y; return r; }
static GdiRect r_find(void)      { return RECT(SIDE_W + PAD, PAD + 72, W - SIDE_W - 2 * PAD, 32); }
static GdiRect r_list(GdiRect c)                /* c: the client size */
{
    int y = PAD + 72 + 32 + 8, h = r_next(c).y - 12 - y;
    return RECT(SIDE_W + PAD, y, W - SIDE_W - 2 * PAD, h - h % ROW_H);
}
static int     tz_rows(GdiRect c) { return r_list(c).h / ROW_H; }
static GdiRect r_test(GdiRect c)                /* Keyboard: the field to try the layout in */
{
    return RECT(SIDE_W + PAD, r_next(c).y - 16 - 40, W - SIDE_W - 2 * PAD, 40);
}
static GdiRect r_klist(GdiRect c)
{
    int y = PAD + 72, h = r_test(c).y - 12 - y;
    return RECT(SIDE_W + PAD, y, W - SIDE_W - 2 * PAD, h - h % ROW_H);
}
static int     kbd_rows(GdiRect c) { return r_klist(c).h / ROW_H; }

static int nmodes(void)
{
    static int n = -1;
    int w, h;
    if (n < 0) for (n = 0; n < MAX_MODES && SysModeAt(n, &w, &h); n++) {}
    return n;
}

static int current_mode(void)
{
    int cw, ch, mw, mh;
    SysModeNow(&cw, &ch);
    for (int i = 0; i < nmodes(); i++)
        if (SysModeAt(i, &mw, &mh) && mw == cw && mh == ch) return i;
    return -1;
}

/* ---------------------------------------------------------------------------
 * Painting
 * ------------------------------------------------------------------------- */
static void button(GdiRect r, const char *label, bool primary, bool enabled)
{
    if (enabled) { UiButton(r, label, primary); return; }
    GdiRoundRect(r, 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, label, UI_TEXT3);
}

static int wrap(int x, int y, int w, const char *text, GdiColor col)
{
    char line[160];
    const char *p = text;
    while (*p) {
        int n = 0, last_space = -1;
        while (p[n] && p[n] != '\n' && n < (int)sizeof(line) - 1) {
            line[n] = p[n];
            line[n + 1] = '\0';
            if (p[n] == ' ') last_space = n;
            if (GdiTextW(line) > w && last_space > 0) { n = last_space; break; }
            n++;
        }
        line[n] = '\0';
        GdiTextT(x, y, line, col);
        y += 22;
        p += n;
        if (*p == '\n') y += 10;
        while (*p == ' ' || *p == '\n') p++;
    }
    return y;
}

/* Keyboard: the test field's text.  The desktop's font has ASCII only, so
 * an accented letter is drawn as its letter with the accent over (or
 * under) it, and anything else as an empty box.  Returns the x after it;
 * the start scrolls out of a field @w wide */
static int char_w(UINT16 ch)
{
    UINT16 base, acc;
    char one[2] = { (char)ch, 0 };
    if (ch < 0x80) return GdiTextW(one);
    if (SysDecompose(ch, &base, &acc)) { one[0] = (char)base; return GdiTextW(one); }
    return 9;
}

static void accent(int x, int y, int w, UINT16 acc, GdiColor col)
{
    int m = x + w / 2, t = y + 1;                       /* (over a lower-case letter's top) */
    switch (acc) {
    case 0xB4:  GdiLine(GDI_PT(m - 1, t + 3), GDI_PT(m + 2, t), 20, col); break;                 /* acute */
    case 0x60:  GdiLine(GDI_PT(m - 2, t), GDI_PT(m + 1, t + 3), 20, col); break;                 /* grave */
    case 0x5E:  GdiLine(GDI_PT(m - 3, t + 3), GDI_PT(m, t), 20, col);                            /* circumflex */
                GdiLine(GDI_PT(m, t), GDI_PT(m + 3, t + 3), 20, col); break;
    case 0x2C7: GdiLine(GDI_PT(m - 3, t), GDI_PT(m, t + 3), 20, col);                            /* caron */
                GdiLine(GDI_PT(m, t + 3), GDI_PT(m + 3, t), 20, col); break;
    case 0xA8:  GdiFillRect(RECT(m - 3, t + 1, 2, 2), col); GdiFillRect(RECT(m + 1, t + 1, 2, 2), col); break;
    case 0x7E:  GdiLine(GDI_PT(m - 3, t + 3), GDI_PT(m - 1, t + 1), 18, col);                    /* tilde */
                GdiLine(GDI_PT(m - 1, t + 1), GDI_PT(m + 1, t + 3), 18, col);
                GdiLine(GDI_PT(m + 1, t + 3), GDI_PT(m + 3, t + 1), 18, col); break;
    case 0xB8: case 0x2DB:                                                              /* cedilla, ogonek */
                GdiLine(GDI_PT(m, y + GDI_FONT_H - 3), GDI_PT(m + 1, y + GDI_FONT_H), 20, col); break;
    case 0x2DA: GdiFillCircle(m, t + 1, 2, col); break;                                 /* ring */
    default:    GdiFillRect(RECT(m - 1, t + 1, 2, 2), col); break;                     /* dot, macron... */
    }
}

static int test_text(int x, int y, const UINT16 *t, int n, int w, GdiColor col)
{
    int first = 0, width = 0;
    for (int i = 0; i < n; i++) width += char_w(t[i]);
    while (first < n && width > w) width -= char_w(t[first++]);
    for (int i = first; i < n; i++) {
        UINT16 ch = t[i], base, acc;
        char one[2] = { (char)ch, 0 };
        int cw = char_w(ch);
        if (ch < 0x80) GdiTextT(x, y, one, col);
        else if (SysDecompose(ch, &base, &acc)) {
            one[0] = (char)base;
            GdiTextT(x, y, one, col);
            accent(x, base >= 'A' && base <= 'Z' ? y - 4 : y, cw, acc, col);
        } else {
            GdiRoundBorderAlpha(RECT(x + 1, y + 2, cw - 2, GDI_FONT_H - 4), 1, col, 160);
        }
        x += cw;
    }
    return x;
}

static void paint_side(Welcome *s, GdiRect c)
{
    GdiFillRect(RECT(c.x, c.y, SIDE_W, c.h), UI_PANEL);
    AppDrawIcon(APP_WELCOME, c.x + 24, c.y + 28, 48);
    GdiTextBold(c.x + 24, c.y + 92, "Set up NovaOS", UI_TEXT);
    static const char *steps[N_PAGES] = { "Welcome", "Your name", "Time zone", "Keyboard", "Display", "Finish" };
    if (s->tz_only || s->kbd_only) {
        GdiTextT(c.x + 46, c.y + 140, steps[s->page], UI_TEXT);
        GdiFillCircle(c.x + 30, c.y + 148, 5, UI_ACCENT);
        return;
    }
    for (int i = 0; i < N_PAGES; i++) {
        int y = c.y + 140 + i * 30;
        bool done = i < s->page, now = i == s->page;
        GdiFillCircle(c.x + 30, y + 8, 5, now ? UI_ACCENT : done ? UI_TEXT2 : UI_LINE);
        GdiTextT(c.x + 46, y, steps[i], now ? UI_TEXT : done ? UI_TEXT2 : UI_TEXT3);
    }
}

static void welcome_paint(WND *w)
{
    Welcome *s = w->user;
    GdiRect c = WmClientRect(w);
    paint_side(s, c);
    int x = c.x + SIDE_W + PAD, y = c.y + PAD, tw = W - SIDE_W - 2 * PAD;
    char buf[256], nm[NAME_MAX + 1];

    switch (s->page) {
    case PG_WELCOME:
        GdiTextLarge(x, y, "Welcome to NovaOS", UI_TEXT);
        wrap(x, y + 48, tw, s->first
             ? "NovaOS is installed on this PC. Before you start, choose the name you go by on it, "
               "your time zone, your keyboard layout and the resolution of your display.\nSettings "
               "changes the time zone, keyboard and resolution later on, and `start welcome` in the "
               "Terminal brings these screens back."
             : "These are the screens NovaOS shows the first time it starts after it is installed: "
               "the name you go by on this PC, your time zone, your keyboard layout and the "
               "resolution of your display.", UI_TEXT2);
        button(off(r_next(c), c), "Next", true, true);
        if (!s->first) button(off(r_back(c), c), "Cancel", false, true);
        break;

    case PG_NAME: {
        GdiTextLarge(x, y, "Who's going to use this PC?", UI_TEXT);
        GdiTextT(x, y + 40, "Your name is shown on the Start menu and given to programs.", UI_TEXT2);
        GdiRect f = off(r_field(), c);
        GdiRoundRect(f, 6, UI_CARD, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(f, 6, UI_ACCENT, 200);
        GdiTextT(f.x + 12, f.y + (f.h - GDI_FONT_H) / 2, s->name, UI_TEXT);
        int cx = f.x + 12 + GdiTextW(s->name) + 1;
        GdiFillRect(RECT(cx, f.y + 10, 2, f.h - 20), UI_ACCENT);            /* the caret */
        snprintf(buf, sizeof(buf), "Up to %d characters, without \" / \\ [ ] : ; | = , + * ? < > @", NAME_MAX);
        GdiTextT(x, f.y + f.h + 12, buf, UI_TEXT3);
        button(off(r_next(c), c), "Next", true, name_ok(s, NULL));
        button(off(r_back(c), c), "Back", false, true);
        break; }

    case PG_TIMEZONE: {
        int hour, minute;
        bool dst;
        SysZoneNow(s->tz, &hour, &minute, &dst);
        GdiTextLarge(x, y, "Choose your time zone", UI_TEXT);
        snprintf(buf, sizeof(buf), "It is %d:%02d there now%s. Type a city to find its zone.",
                  hour, minute, dst ? " (daylight saving time)" : "");
        GdiTextT(x, y + 40, buf, UI_TEXT2);
        GdiRect f = off(r_find(), c);
        GdiRoundRect(f, 6, UI_CARD, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(f, 6, UI_ACCENT, s->flen ? 200 : 80);
        if (s->flen) {
            GdiTextT(f.x + 12, f.y + (f.h - GDI_FONT_H) / 2, s->find, UI_TEXT);
            GdiFillRect(RECT(f.x + 12 + GdiTextW(s->find) + 1, f.y + 8, 2, f.h - 16), UI_ACCENT);
        } else {
            GdiTextT(f.x + 12, f.y + (f.h - GDI_FONT_H) / 2, "Find a city", UI_TEXT3);
        }
        GdiRect cl = RECT(0, 0, c.w, c.h), l = off(r_list(cl), c);
        GdiRoundRect(l, 6, UI_CARD, GDI_TRANSPARENT);
        for (int r = 0; r < tz_rows(cl) && s->tz_top + r < SysZones(); r++) {
            int i = s->tz_top + r;
            GdiRect row = RECT(l.x, l.y + r * ROW_H, l.w, ROW_H);
            if (i == s->tz) GdiRoundRect(row, 6, UI_ACCENT, GDI_TRANSPARENT);
            GdiTextT(row.x + 10, row.y + (ROW_H - GDI_FONT_H) / 2, SysZoneName(i), i == s->tz ? GDI_WHITE : UI_TEXT);
        }
        button(off(r_next(c), c), s->tz_only ? "Save" : "Next", true, true);
        button(off(r_back(c), c), s->tz_only ? "Cancel" : "Back", false, true);
        break; }

    case PG_KEYBOARD: {
        GdiTextLarge(x, y, "Choose your keyboard layout", UI_TEXT);
        GdiTextT(x, y + 40, "Pick the layout of the keys on your keyboard, then try it in the box below.", UI_TEXT2);
        GdiRect cl = RECT(0, 0, c.w, c.h), l = off(r_klist(cl), c);
        GdiRoundRect(l, 6, UI_CARD, GDI_TRANSPARENT);
        for (int r = 0; r < kbd_rows(cl) && s->kbd_top + r < SysKeyboards(); r++) {
            int i = s->kbd_top + r;
            GdiRect row = RECT(l.x, l.y + r * ROW_H, l.w, ROW_H);
            if (i == s->kbd) GdiRoundRect(row, 6, UI_ACCENT, GDI_TRANSPARENT);
            GdiTextT(row.x + 10, row.y + (ROW_H - GDI_FONT_H) / 2, SysKeyboardName(i), i == s->kbd ? GDI_WHITE : UI_TEXT);
        }
        GdiRect f = off(r_test(cl), c);
        GdiRoundRect(f, 6, UI_CARD, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(f, 6, UI_ACCENT, s->tlen ? 200 : 80);
        int ty = f.y + (f.h - GDI_FONT_H) / 2;
        if (s->tlen) {
            int cx = test_text(f.x + 12, ty, s->test, s->tlen, f.w - 24, UI_TEXT);
            GdiFillRect(RECT(cx + 1, f.y + 8, 2, f.h - 16), UI_ACCENT);
        } else {
            GdiTextT(f.x + 12, ty, "Type here to try the layout", UI_TEXT3);
        }
        button(off(r_next(c), c), s->kbd_only ? "Save" : "Next", true, true);
        button(off(r_back(c), c), s->kbd_only ? "Close" : "Back", false, true);
        break; }

    case PG_DISPLAY: {
        int cw, ch, mw, mh;
        SysModeNow(&cw, &ch);
        GdiTextLarge(x, y, "Choose a resolution", UI_TEXT);
        snprintf(buf, sizeof(buf), "The display shows %d x %d now. Pick another to try it; it is kept from then on.",
                  cw, ch);
        wrap(x, y + 40, tw, buf, UI_TEXT2);
        int n = nmodes();
        if (!n) wrap(x, y + 96, tw, "This display offers no other modes.", UI_TEXT3);
        for (int i = 0; i < n; i++) {
            if (!SysModeAt(i, &mw, &mh)) continue;
            GdiRect r = off(r_chip(i), c);
            bool on = i == s->mode;
            GdiRoundRect(r, 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
            snprintf(buf, sizeof(buf), "%d x %d", mw, mh);
            GdiTextCenter(r.x, r.y + (r.h - GDI_FONT_H) / 2, r.w, buf, on ? GDI_WHITE : UI_TEXT);
        }
        button(off(r_next(c), c), "Next", true, true);
        button(off(r_back(c), c), "Back", false, true);
        break; }

    case PG_DONE: {
        name_ok(s, nm);
        snprintf(buf, sizeof(buf), "You're all set, %s", nm);
        GdiTextLarge(x, y, buf, UI_TEXT);
        wrap(x, y + 48, tw, "Your desktop is ready. Programs are in the Start menu and the App Store, and "
                            "Settings changes the time zone, keyboard, resolution, sound, network and more.",
             UI_TEXT2);
        button(off(r_next(c), c), "Start", true, true);
        button(off(r_back(c), c), "Back", false, true);
        break; }
    }
}

/* ---------------------------------------------------------------------------
 * Actions
 * ------------------------------------------------------------------------- */
static void choose_mode(WND *w, int i)
{
    Welcome *s = w->user;
    int mw, mh;
    if (i == s->mode || !SysModeAt(i, &mw, &mh)) return;
    if (!SysModeSet(mw, mh)) { UiLog("[WELCOME] The display cannot show %dx%d\n", mw, mh); return; }
    s->mode = i;
    UiLog("[WELCOME] Display %dx%d\n", mw, mh);
    WmCenter(w);
}

/* Time zone: show the chosen row, and find a typed city */
static void tz_show(WND *w)
{
    Welcome *s = w->user;
    GdiRect c = WmClientRect(w);
    int rows = tz_rows(RECT(0, 0, c.w, c.h));
    if (rows < 1) rows = 1;
    if (s->tz < s->tz_top) s->tz_top = s->tz;
    if (s->tz >= s->tz_top + rows) s->tz_top = s->tz - rows + 1;
    if (s->tz_top > SysZones() - rows) s->tz_top = SysZones() - rows;
    if (s->tz_top < 0) s->tz_top = 0;
}

/* Keyboard: show the chosen row; choose a layout (in effect at once, so
 * the test field and everything else type with it) */
static void kbd_show(WND *w)
{
    Welcome *s = w->user;
    GdiRect c = WmClientRect(w);
    int rows = kbd_rows(RECT(0, 0, c.w, c.h));
    if (rows < 1) rows = 1;
    if (s->kbd < s->kbd_top) s->kbd_top = s->kbd;
    if (s->kbd >= s->kbd_top + rows) s->kbd_top = s->kbd - rows + 1;
    if (s->kbd_top > SysKeyboards() - rows) s->kbd_top = SysKeyboards() - rows;
    if (s->kbd_top < 0) s->kbd_top = 0;
}

static void choose_kbd(WND *w, int i)
{
    Welcome *s = w->user;
    if (i < 0) i = 0;
    if (i >= SysKeyboards()) i = SysKeyboards() - 1;
    s->kbd = i;
    kbd_show(w);
    if (i != SysKeyboardCurrent()) SysKeyboardSet(i);
}

static void test_log(Welcome *s)
{
    char buf[TEST_MAX * 8 + 1];
    int n = 0;
    for (int i = 0; i < s->tlen; i++)
        n += (int)snprintf(buf + n, sizeof(buf) - (size_t)n, s->test[i] < 0x80 && s->test[i] >= ' ' ? "%c" : "<U+%04X>",
                            s->test[i]);
    buf[n] = '\0';
    UiLog("[WELCOME] Typed \"%s\" with %s\n", buf, SysKeyboardId(SysKeyboardCurrent()));
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool contains(const char *hay, const char *needle)
{
    for (; *hay; hay++) {
        int i = 0;
        while (needle[i] && lower(hay[i]) == lower(needle[i])) i++;
        if (!needle[i]) return true;
    }
    return false;
}

static void tz_find(WND *w)
{
    Welcome *s = w->user;
    for (int i = 0; s->flen && i < SysZones(); i++)
        if (contains(SysZoneName(i), s->find) || contains(SysZoneKey(i), s->find)) {
            s->tz = i;
            break;
        }
    tz_show(w);
}

static void tz_save(WND *w)
{
    Welcome *s = w->user;
    if (s->tz != SysZoneCurrent() && !SysZoneSet(s->tz)) UiLog("[WELCOME] The time zone could not be set\n");
}

static void finish(WND *w)
{
    Welcome *s = w->user;
    char nm[NAME_MAX + 1];
    if (!name_ok(s, nm)) return;
    if (!SysFinish(nm)) UiLog("[WELCOME] The answers could not be kept\n");
    int mw, mh;
    SysModeNow(&mw, &mh);
    UiLog("[WELCOME] Finished: user \"%s\", time zone %s, keyboard %s, display %dx%d\n", nm,
          SysZoneKey(SysZoneCurrent()), SysKeyboardId(SysKeyboardCurrent()), mw, mh);
    WmDestroyWindow(w);
}

static void next(WND *w)
{
    Welcome *s = w->user;
    switch (s->page) {
    case PG_WELCOME: s->page = PG_NAME; break;
    case PG_NAME:    if (name_ok(s, NULL)) s->page = PG_TIMEZONE; break;
    case PG_TIMEZONE:
        tz_save(w);
        if (s->tz_only) { WmDestroyWindow(w); return; }
        s->page = PG_KEYBOARD;
        s->kbd = SysKeyboardCurrent();
        kbd_show(w);
        break;
    case PG_KEYBOARD:
        if (s->kbd_only) { WmDestroyWindow(w); return; }
        s->page = PG_DISPLAY;
        s->mode = current_mode();
        break;
    case PG_DISPLAY: s->page = PG_DONE; break;
    case PG_DONE:    finish(w); return;
    }
    UiLog("[WELCOME] Page %d\n", s->page + 1);
}

static void back(WND *w)
{
    Welcome *s = w->user;
    if (s->page == PG_WELCOME || s->tz_only || s->kbd_only) { if (!s->first) WmDestroyWindow(w); return; }
    s->page--;
}

static void welcome_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Welcome *s = w->user;
    GdiRect c = WmClientRect(w);
    GdiRect cl = RECT(0, 0, c.w, c.h);
    if (s->page == PG_DISPLAY && msg == WM_MOUSE_DOWN)
        for (int i = 0; i < nmodes(); i++)
            if (UiHit(r_chip(i), x, y)) { choose_mode(w, i); return; }
    if (s->page == PG_TIMEZONE) {
        GdiRect l = r_list(cl);
        if (msg == WM_MOUSE_WHEEL) {
            s->tz_top -= 3 * WmWheelDelta();
            if (s->tz_top > SysZones() - tz_rows(cl)) s->tz_top = SysZones() - tz_rows(cl);
            if (s->tz_top < 0) s->tz_top = 0;
            return;
        }
        if (msg == WM_MOUSE_DOWN && UiHit(l, x, y)) {
            int i = s->tz_top + (y - l.y) / ROW_H;
            if (i < SysZones()) s->tz = i;
            return;
        }
    }
    if (s->page == PG_KEYBOARD) {
        GdiRect l = r_klist(cl);
        if (msg == WM_MOUSE_WHEEL) {
            s->kbd_top -= 3 * WmWheelDelta();
            if (s->kbd_top > SysKeyboards() - kbd_rows(cl)) s->kbd_top = SysKeyboards() - kbd_rows(cl);
            if (s->kbd_top < 0) s->kbd_top = 0;
            return;
        }
        if (msg == WM_MOUSE_DOWN && UiHit(l, x, y)) {
            int i = s->kbd_top + (y - l.y) / ROW_H;
            if (i < SysKeyboards()) choose_kbd(w, i);
            return;
        }
    }
    if (msg != WM_MOUSE_UP) return;
    if (UiHit(r_next(cl), x, y)) next(w);
    else if ((s->page != PG_WELCOME || !s->first) && UiHit(r_back(cl), x, y)) back(w);
}

static void welcome_key(WND *w, const KeyEvent *k)
{
    Welcome *s = w->user;
    if (k->scancode == KEY_ENTER && !k->extended) { next(w); return; }
    if (k->scancode == KEY_ESC) { back(w); return; }
    if (s->page == PG_NAME) {
        if (k->ch == '\b') { if (s->len) s->name[--s->len] = '\0'; }
        else if (!k->ctrl && !k->alt && name_char(k->ch) && s->len < NAME_MAX &&
                 (s->len || k->ch != ' ')) { s->name[s->len++] = k->ch; s->name[s->len] = '\0'; }
        return;
    }
    if (s->page == PG_TIMEZONE) {
        GdiRect c = WmClientRect(w);
        int rows = tz_rows(RECT(0, 0, c.w, c.h)), i = s->tz;
        if (k->extended) {
            if (k->scancode == KEY_UP)   i--;
            if (k->scancode == KEY_DOWN) i++;
            if (k->scancode == KEY_PGUP) i -= rows;
            if (k->scancode == KEY_PGDN) i += rows;
            if (k->scancode == KEY_HOME) i = 0;
            if (k->scancode == KEY_END)  i = SysZones() - 1;
            s->tz = i < 0 ? 0 : i >= SysZones() ? SysZones() - 1 : i;
            tz_show(w);
        } else if (k->ch == '\b') {
            if (s->flen) s->find[--s->flen] = '\0';
            tz_find(w);
        } else if (!k->ctrl && !k->alt && k->ch >= ' ' && k->ch <= '~' && s->flen < FIND_MAX) {
            s->find[s->flen++] = k->ch;
            s->find[s->flen] = '\0';
            tz_find(w);
        }
        return;
    }
    if (s->page == PG_KEYBOARD) {
        if (!k->pressed) return;
        GdiRect c = WmClientRect(w);
        int rows = kbd_rows(RECT(0, 0, c.w, c.h)), i = s->kbd;
        if (k->extended) {
            if (k->scancode == KEY_UP)   i--;
            if (k->scancode == KEY_DOWN) i++;
            if (k->scancode == KEY_PGUP) i -= rows;
            if (k->scancode == KEY_PGDN) i += rows;
            if (k->scancode == KEY_HOME) i = 0;
            if (k->scancode == KEY_END)  i = SysKeyboards() - 1;
            if (i != s->kbd) choose_kbd(w, i);
        } else if (k->wch == '\b') {
            if (s->tlen) s->test[--s->tlen] = 0;
        } else if (!k->ctrl && !k->alt && k->wch >= ' ' && k->wch != 0x7F) {
            if (s->tlen == TEST_MAX) { memmove(s->test, s->test + 1, TEST_MAX * sizeof(UINT16)); s->tlen--; }
            s->test[s->tlen++] = k->wch;
            s->test[s->tlen] = 0;
            test_log(s);
        }
        return;
    }
    if (s->page == PG_DISPLAY && k->extended && nmodes()) {
        int cols = mode_cols(), i = s->mode < 0 ? 0 : s->mode;
        if (k->scancode == KEY_LEFT)  i--;
        if (k->scancode == KEY_RIGHT) i++;
        if (k->scancode == KEY_UP)    i -= cols;
        if (k->scancode == KEY_DOWN)  i += cols;
        if (i >= 0 && i < nmodes()) choose_mode(w, i);
    }
}

static void welcome_close(WND *w)
{
    free(w->user);
    w->user = NULL;
}

int main(void)
{
    bool tz_only = UiHasArg("timezone"), kbd_only = !tz_only && UiHasArg("keyboard");
    const char *title = tz_only ? "Time zone" : kbd_only ? "Keyboard" : "Welcome to NovaOS";
    if (WmActivateOpen(title)) return 0;
    Welcome *s = calloc(1, sizeof(Welcome));
    if (!s) return 1;
    s->first = !tz_only && !kbd_only && UiHasArg("firstboot");
    s->tz_only = tz_only;
    s->kbd_only = kbd_only;
    s->mode = -1;
    s->tz = SysZoneCurrent();
    s->kbd = SysKeyboardCurrent();
    if (tz_only) s->page = PG_TIMEZONE;
    if (kbd_only) s->page = PG_KEYBOARD;
    if (!s->first) {                            /* opened again: start from the name given */
        char nm[128];
        if (SysUserName(nm, sizeof(nm)))
            for (int i = 0; nm[i] && s->len < NAME_MAX; i++) s->name[s->len++] = nm[i];
    }
    WND *w = WmOpen(title, W, H, UI_BG);
    if (!w) { free(s); return 1; }
    w->user     = s;
    w->on_paint = welcome_paint;
    w->on_mouse = welcome_mouse;
    w->on_key   = welcome_key;
    w->on_close = welcome_close;
    WmCenter(w);
    tz_show(w);
    kbd_show(w);
    WmShow(w);
    UiLog("[WELCOME] Open (%s)\n", s->first ? "first boot" : tz_only ? "time zone" : kbd_only ? "keyboard" : "started by hand");
    return WmRun();
}
