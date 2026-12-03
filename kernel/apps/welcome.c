/*
 * welcome.c — "Welcome to NovaOS": the first-boot setup
 *
 * The first time an installed NovaOS starts (Setup put it on this disk and
 * nobody has finished these screens yet), the desktop opens this window
 * before anything else: a welcome, the user's name, the time zone, the
 * keyboard layout, the display resolution, and a last page that hands
 * over to the desktop.
 * Nothing here needs the Terminal.  The answers go to the registry (saved
 * on drive C: like every other setting):
 *
 *   HKLM\SOFTWARE\NovaOS\Setup  UserName, TimeZone, FirstBootDone (1 once finished)
 *   HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion  RegisteredOwner
 *   HKLM\SYSTEM\CurrentControlSet\Control\TimeZoneInformation (ke/timezone.c)
 *   HKCU\Keyboard Layout\Preload "1" (wm/kbdlayout.c)
 *   the display mode as Settings saves it (DesktopSaveHeadMode)
 *
 * The name becomes USERNAME (GetUserName) for programs started from then
 * on, and is shown on the Start menu.  Systems started from the
 * installation media, and disks NovaOS was not installed on (the QEMU
 * images), never open it on their own; `start welcome` opens it anywhere.
 * Settings' Time & language page opens the time zone page alone
 * (WelcomeTimeZone) to change the zone later, and the keyboard page alone
 * (WelcomeKeyboard) to change the layout.
 */

#include "apps.h"
#include "welcome_snapshot.h"
#include "welcome_view.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"
#include "../ke/timezone.h"
#include "../fs/setup.h"
#include "../fs/persist.h"
#include "../fs/recovery.h"
#include "../hal/display.h"
#include "../um/um.h"
#include "../wm/desktop.h"
#include "../wm/kbdlayout.h"

enum { PG_WELCOME = NOVA_WM_WELCOME_INTRO, PG_NAME = NOVA_WM_WELCOME_NAME,
       PG_TIMEZONE = NOVA_WM_WELCOME_TIMEZONE, PG_KEYBOARD = NOVA_WM_WELCOME_KEYBOARD,
       PG_DISPLAY = NOVA_WM_WELCOME_DISPLAY, PG_DONE = NOVA_WM_WELCOME_FINISH };

#define W        WELCOME_WIDTH
#define H        WELCOME_HEIGHT
#define NAME_MAX ((int)NOVA_WM_WELCOME_NAME_MAX)
#define MAX_MODES ((int)NOVA_WM_WELCOME_MODE_COUNT)
#define ROW_H    WELCOME_LIST_ROW_H
#define FIND_MAX ((int)NOVA_WM_WELCOME_TZ_FIND)
#define TEST_MAX ((int)NOVA_WM_WELCOME_KBD_TEST)

#define OWNER_KEY "Machine\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"
#define OWNER_KEY_WOW "Machine\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows NT\\CurrentVersion"   /* (32-bit programs' view) */

typedef struct {
    int  page;
    char name[NAME_MAX + 1];
    int  len;
    int  mode;                         /* Display: the chosen mode, an index into the list */
    int  tz, tz_top;                   /* Time zone: the chosen zone (ke/timezone.h), the first row shown */
    char find[FIND_MAX + 1];           /* ... the text typed to find one */
    int  flen;
    int  kbd, kbd_top;                 /* Keyboard: the chosen layout (wm/kbdlayout.h), the first row shown */
    UINT16 test[TEST_MAX + 1];         /* ... what was typed to try it */
    int  tlen;
    bool first;                        /* opened at first boot (not by `start welcome`) */
    bool tz_only;                      /* only the time zone page (from Settings) */
    bool kbd_only;                     /* only the keyboard page (from Settings) */
} Welcome;

static WND *g_welcome;

/* ---------------------------------------------------------------------------
 * The user's name
 * ------------------------------------------------------------------------- */
void AppUserName(char *out, int cap)
{
    UmAccount a;                                        /* the account signed in (um_accounts.c) */
    if (um_account_get(um_session_rid(), &a) && (a.full[0] || a.name[0])) {
        ksnprintf(out, (size_t)cap, "%s", a.full[0] ? a.full : a.name);
        return;
    }
    if (!um_registry_get_sz(UM_SETUP_KEY, "UserName", out, cap) || !out[0])
        ksnprintf(out, (size_t)cap, "Dean Plude");
}

/* A character Windows allows in a user name */
static bool name_char(char c)
{
    return c >= ' ' && c <= '~' && !strchr("\"/\\[]:;|=,+*?<>@", c);
}

/* The name without its leading and trailing spaces, if one is left
 * (and it does not end with a dot, which Windows refuses) */
static bool name_ok(const Welcome *s, char *out)
{
    return WelcomeNameValid(s->name, (unsigned)s->len, out);
}

/* ---------------------------------------------------------------------------
 * When it opens by itself
 * ------------------------------------------------------------------------- */
bool WelcomeNeeded(void)
{
    UINT32 done = 0;
    if (SetupIsLive() || (um_registry_get_dword(UM_SETUP_KEY, "FirstBootDone", &done) && done))
        return false;
    /* NovaOS was installed on the disk drive C: is kept on: Setup's two
     * partitions, NOVA_EFI and NOVADATA (fs/setup.h) */
    BlockDev *d = PersistDevice();
    char labels[64];
    bool blank;
    return d && PersistDiskLabels(d, labels, sizeof(labels), &blank) >= 2 &&
           strstr(labels, "NOVA_EFI") && strstr(labels, "NOVADATA");
}

/* ---------------------------------------------------------------------------
 * Layout (client-relative)
 * ------------------------------------------------------------------------- */
static int tz_rows(GdiRect c) { return WelcomeTimezoneList(c).h / ROW_H; }
static int kbd_rows(GdiRect c) { return WelcomeKeyboardList(c).h / ROW_H; }

static int nmodes(void)
{
    int n = DisplayHeadModeCount(0);
    return n > MAX_MODES ? MAX_MODES : n;
}

static int current_mode(void)
{
    DisplayMode cur = DisplayHeadMode(0), m;
    for (int i = 0; i < nmodes(); i++)
        if (DisplayHeadModeAt(0, i, &m) && m.w == cur.w && m.h == cur.h) return i;
    return -1;
}

/* ---------------------------------------------------------------------------
 * Painting
 * ------------------------------------------------------------------------- */
static void welcome_keyboard_test(const Welcome *s, NovaWmWelcomeGlyph *test)
{
    for (int i = 0; i < s->tlen; i++) {
        UINT16 ch = s->test[i], base, acc;
        if (ch < 0x80) test[i] = (NovaWmWelcomeGlyph){ .base = ch };
        else if (KbdDecompose(ch, &base, &acc)) test[i] = (NovaWmWelcomeGlyph){ base, acc };
        else test[i] = (NovaWmWelcomeGlyph){ 0 };
    }
}

static const char *native_keyboard_row(const void *context, unsigned index)
{
    const Welcome *s = context;
    return KbdName(s->kbd_top + (int)index);
}

static unsigned welcome_keyboard_rows(const Welcome *s, GdiRect c)
{
    int rows = kbd_rows(c), remaining = KbdCount() - s->kbd_top;
    if (remaining < rows) rows = remaining;
    return rows > 0 ? (unsigned)rows : 0;
}

/* Selection is relative to the visible list and zero when off screen. */
static unsigned visible_selection(int selected, int top, unsigned rows)
{
    int row = selected - top;
    return row >= 0 && (unsigned)row < rows ? (unsigned)row + 1 : 0;
}

static void welcome_display(const Welcome *s, NovaWmWelcomeDisplay *display)
{
    DisplayMode cur = DisplayHeadMode(0);
    ksnprintf(display->headline, sizeof(display->headline),
              "The display shows %d x %d now. Pick another to try it; it is kept from then on.", cur.w, cur.h);
    display->count = (unsigned)nmodes();
    display->selected = visible_selection(s->mode, 0, display->count);
    for (unsigned i = 0; i < display->count; i++) {
        DisplayMode mode;
        if (DisplayHeadModeAt(0, (int)i, &mode))
            ksnprintf(display->modes[i], sizeof(display->modes[i]), "%d x %d", mode.w, mode.h);
    }
}

static void welcome_finish(const Welcome *s, NovaWmWelcomeFinish *finish)
{
    char name[NAME_MAX + 1] = "";
    name_ok(s, name);
    ksnprintf(finish->headline, sizeof(finish->headline), "You're all set, %s", name);
}

static void draw_welcome_icon(void *context, int x, int y, int size)
{
    (void)context;
    AppDrawIcon(APP_WELCOME, x, y, size);
}

static void export_welcome_icon(uint32_t scale, NovaWmIconPaint *icon, uint32_t *pixels)
{
    AppDescribeIcon(APP_WELCOME, NOVA_WM_WELCOME_ICON_SIDE, (int)scale, icon, pixels);
}

static const char *native_timezone_row(const void *context, unsigned index)
{
    const Welcome *s = context;
    return TzAt(s->tz_top + (int)index)->display;
}

static int welcome_timezone_rows(const Welcome *s, GdiRect c)
{
    int rows = tz_rows(c);
    int remaining = TzCount() - s->tz_top;
    return rows < remaining ? rows : remaining;
}

static void welcome_timezone_headline(const Welcome *s, char *out, size_t bytes)
{
    RtcTime t;
    bool dst;
    TzZoneLocalNow(s->tz, &t, &dst);
    ksnprintf(out, bytes, "It is %u:%02u there now%s. Type a city to find its zone.",
              t.hour, t.minute, dst ? " (daylight saving time)" : "");
}

static void welcome_paint(WND *w)
{
    Welcome *s = w->user;
    GdiRect c = WmClientRect(w);
    if (s->page == PG_WELCOME || s->page == PG_NAME) {
        WelcomePaintEarly(c, (unsigned)s->page, s->first, s->name, (unsigned)s->len,
                          draw_welcome_icon, NULL);
        return;
    }
    WelcomePaintSidebar(c, (unsigned)s->page, s->tz_only || s->kbd_only, draw_welcome_icon, NULL);

    switch (s->page) {
    case PG_TIMEZONE: {
        char buf[256];
        welcome_timezone_headline(s, buf, sizeof(buf));
        int visible = welcome_timezone_rows(s, c);
        unsigned rows = visible > 0 ? (unsigned)visible : 0;
        WelcomePaintTimezone(c, s->tz_only, buf, s->find, rows,
                             visible_selection(s->tz, s->tz_top, rows), native_timezone_row, s);
        break; }

    case PG_KEYBOARD: {
        NovaWmWelcomeGlyph test[NOVA_WM_WELCOME_KBD_TEST];
        unsigned rows = welcome_keyboard_rows(s, c);
        welcome_keyboard_test(s, test);
        WelcomePaintKeyboard(c, s->kbd_only, rows, visible_selection(s->kbd, s->kbd_top, rows),
                             native_keyboard_row, s, test, (unsigned)s->tlen);
        break;
    }
    case PG_DISPLAY: {
        NovaWmWelcomeDisplay display = {0};
        welcome_display(s, &display);
        WelcomePaintDisplay(c, &display);
        break;
    }
    case PG_DONE: {
        NovaWmWelcomeFinish finish = {0};
        welcome_finish(s, &finish);
        WelcomePaintFinish(c, &finish);
        break;
    }
    }
}

/* ---------------------------------------------------------------------------
 * Actions
 * ------------------------------------------------------------------------- */
static void center(WND *w)
{
    GdiRect f = w->frame, work = WmWorkArea();
    WmSetFrame(w, RECT(work.x + (work.w - f.w) / 2, work.y + (work.h - f.h) / 2, f.w, f.h));
}

static void choose_mode(WND *w, int i)
{
    Welcome *s = w->user;
    DisplayMode m;
    if (i == s->mode || !DisplayHeadModeAt(0, i, &m)) return;
    if (!DesktopSetHeadMode(0, m.w, m.h)) { kprintf("[WELCOME] The display cannot show %dx%d\n", m.w, m.h); return; }
    DesktopSaveHeadMode(0, m.w, m.h);
    s->mode = i;
    kprintf("[WELCOME] Display %dx%d\n", m.w, m.h);
    center(w);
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
    if (s->tz_top > TzCount() - rows) s->tz_top = TzCount() - rows;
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
    if (s->kbd_top > KbdCount() - rows) s->kbd_top = KbdCount() - rows;
    if (s->kbd_top < 0) s->kbd_top = 0;
}

static void choose_kbd(WND *w, int i)
{
    Welcome *s = w->user;
    if (i < 0) i = 0;
    if (i >= KbdCount()) i = KbdCount() - 1;
    s->kbd = i;
    kbd_show(w);
    if (i != KbdCurrent()) KbdSet(i);
}

static void test_log(Welcome *s)
{
    char buf[TEST_MAX * 8 + 1];
    int n = 0;
    for (int i = 0; i < s->tlen; i++)
        n += (int)ksnprintf(buf + n, sizeof(buf) - (size_t)n, s->test[i] < 0x80 && s->test[i] >= ' ' ? "%c" : "<U+%04X>",
                            s->test[i]);
    buf[n] = '\0';
    kprintf("[WELCOME] Typed \"%s\" with %s\n", buf, KbdKlid(KbdCurrent()));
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
    for (int i = 0; s->flen && i < TzCount(); i++)
        if (contains(TzAt(i)->display, s->find) || contains(TzAt(i)->key, s->find)) {
            s->tz = i;
            break;
        }
    tz_show(w);
}

static void tz_save(WND *w)
{
    Welcome *s = w->user;
    if (s->tz == TzCurrent()) return;
    TzSet(s->tz);
    DesktopClockChanged();
}

static void finish(WND *w)
{
    Welcome *s = w->user;
    char nm[NAME_MAX + 1];
    if (!name_ok(s, nm)) return;
    um_registry_set_sz(UM_SETUP_KEY, "UserName", nm);
    um_account_rename(um_session_rid(), nm);           /* (the account signed in: the first, um_accounts.c) */
    um_registry_set_sz(OWNER_KEY, "RegisteredOwner", nm);
    um_registry_set_sz(OWNER_KEY_WOW, "RegisteredOwner", nm);
    um_registry_set_dword(UM_SETUP_KEY, "FirstBootDone", 1);
    DisplayMode cur = DisplayHeadMode(0);
    kprintf("[WELCOME] Finished: user \"%s\", time zone %s, keyboard %s, display %dx%d\n", nm,
            TzAt(TzCurrent())->key, KbdKlid(KbdCurrent()), cur.w, cur.h);
    WmDestroyWindow(w);
    WmInvalidateBackground();                   /* the Start menu's name */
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
        s->kbd = KbdCurrent();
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
    kprintf("[WELCOME] Page %d\n", s->page + 1);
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
            if (UiHit(WelcomeModeChip(i), x, y)) { choose_mode(w, i); return; }
    if (s->page == PG_TIMEZONE) {
        GdiRect l = WelcomeTimezoneList(cl);
        if (msg == WM_MOUSE_WHEEL) {
            s->tz_top -= 3 * WmWheelDelta();
            if (s->tz_top > TzCount() - tz_rows(cl)) s->tz_top = TzCount() - tz_rows(cl);
            if (s->tz_top < 0) s->tz_top = 0;
            return;
        }
        if (msg == WM_MOUSE_DOWN && UiHit(l, x, y)) {
            int i = s->tz_top + (y - l.y) / ROW_H;
            if (i < TzCount()) s->tz = i;
            return;
        }
    }
    if (s->page == PG_KEYBOARD) {
        GdiRect l = WelcomeKeyboardList(cl);
        if (msg == WM_MOUSE_WHEEL) {
            s->kbd_top -= 3 * WmWheelDelta();
            if (s->kbd_top > KbdCount() - kbd_rows(cl)) s->kbd_top = KbdCount() - kbd_rows(cl);
            if (s->kbd_top < 0) s->kbd_top = 0;
            return;
        }
        if (msg == WM_MOUSE_DOWN && UiHit(l, x, y)) {
            int i = s->kbd_top + (y - l.y) / ROW_H;
            if (i < KbdCount()) choose_kbd(w, i);
            return;
        }
    }
    if (msg != WM_MOUSE_UP) return;
    if (UiHit(WelcomeNextRect(cl), x, y)) next(w);
    else if ((s->page != PG_WELCOME || !s->first) && UiHit(WelcomeBackRect(cl), x, y)) back(w);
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
            if (k->scancode == KEY_END)  i = TzCount() - 1;
            s->tz = i < 0 ? 0 : i >= TzCount() ? TzCount() - 1 : i;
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
            if (k->scancode == KEY_END)  i = KbdCount() - 1;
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
        int cols = WelcomeModeColumns(), i = s->mode < 0 ? 0 : s->mode;
        if (k->scancode == KEY_LEFT)  i--;
        if (k->scancode == KEY_RIGHT) i++;
        if (k->scancode == KEY_UP)    i -= cols;
        if (k->scancode == KEY_DOWN)  i += cols;
        if (i >= 0 && i < nmodes()) choose_mode(w, i);
    }
}

static void welcome_close(WND *w)
{
    kfree(w->user);
    w->user = NULL;
    if (g_welcome == w) g_welcome = NULL;
}

static void welcome_open(bool first, bool tz_only, bool kbd_only)
{
    if (g_welcome) { WmSetActive(g_welcome); return; }
    Welcome *s = kzalloc(sizeof(Welcome));
    if (!s) return;
    s->first = first;
    s->tz_only = tz_only;
    s->kbd_only = kbd_only;
    s->mode = -1;
    s->tz = TzCurrent();
    s->kbd = KbdCurrent();
    if (tz_only) s->page = PG_TIMEZONE;
    if (kbd_only) s->page = PG_KEYBOARD;
    if (!first) {                               /* opened again: start from the name given */
        char nm[NAME_MAX + 1];
        if (um_registry_get_sz(UM_SETUP_KEY, "UserName", nm, sizeof(nm)))
            for (int i = 0; nm[i] && s->len < NAME_MAX; i++) s->name[s->len++] = nm[i];
    }
    WND *w = AppCreateWindow(APP_WELCOME, tz_only ? "Time zone" : kbd_only ? "Keyboard" : "Welcome to NovaOS", W, H, UI_BG);
    if (!w) { kfree(s); return; }
    w->user     = s;
    w->on_paint = welcome_paint;
    w->on_mouse = welcome_mouse;
    w->on_key   = welcome_key;
    w->on_close = welcome_close;
    g_welcome = w;
    center(w);
    tz_show(w);
    kbd_show(w);
    WmSetActive(w);
    kprintf("[WELCOME] Open (%s)\n", first ? "first boot" : tz_only ? "time zone" : kbd_only ? "keyboard" : "started by hand");
}

bool WelcomeIsWindow(const WND *w)
{
    if (!w || w != g_welcome || w->app != APP_WELCOME || w->on_paint != welcome_paint ||
        !w->user || SetupIsLive() || RecoverySafeMode())
        return false;
    const Welcome *state = w->user;
    return WelcomeSnapshotEligible((unsigned)state->page, state->first, state->tz_only, state->kbd_only);
}

bool WelcomeDescribePaint(const WND *w, uint64_t generation, unsigned scale,
                           void *dst, size_t capacity, size_t *written)
{
    if (!WelcomeIsWindow(w)) return false;
    const Welcome *state = w->user;
    GdiRect client = WmClientRect(w);
    if (state->page == PG_TIMEZONE) {
        int rows = welcome_timezone_rows(state, client);
        if (rows < 0 || rows > (int)NOVA_WM_WELCOME_TZ_ROWS ||
            state->flen < 0 || state->flen > FIND_MAX)
            return false;
        NovaWmWelcomeTimezone timezone = { .count = (UINT32)rows };
        int selected = state->tz - state->tz_top + 1;
        if (selected > 0 && selected <= rows) timezone.selected = (UINT32)selected;
        welcome_timezone_headline(state, timezone.headline, sizeof(timezone.headline));
        memcpy(timezone.find, state->find, (size_t)state->flen);
        for (int i = 0; i < rows; ++i) {
            const char *name = native_timezone_row(w->user, (unsigned)i);
            size_t bytes = strlen(name);
            if (bytes >= sizeof(timezone.rows[i])) return false;
            memcpy(timezone.rows[i], name, bytes);
        }
        return WelcomeMakeTimezoneSnapshot(client, state->tz_only, &timezone, generation, scale,
                                           export_welcome_icon, dst, capacity, written);
    }
    if (state->page == PG_KEYBOARD) {
        unsigned rows = welcome_keyboard_rows(state, client);
        if (rows > NOVA_WM_WELCOME_KBD_ROWS || state->tlen < 0 || state->tlen > TEST_MAX)
            return false;
        NovaWmWelcomeKeyboard keyboard = {
            .count = rows, .selected = visible_selection(state->kbd, state->kbd_top, rows),
            .test_count = (UINT32)state->tlen,
        };
        welcome_keyboard_test(state, keyboard.test);
        for (unsigned i = 0; i < rows; ++i) {
            const char *name = native_keyboard_row(state, i);
            size_t bytes = strlen(name);
            if (bytes >= sizeof(keyboard.rows[i])) return false;
            memcpy(keyboard.rows[i], name, bytes);
        }
        return WelcomeMakePageSnapshot(client, NOVA_WM_WELCOME_KEYBOARD, state->kbd_only,
                                       &keyboard, generation, scale, export_welcome_icon, dst, capacity, written);
    }
    if (state->page == PG_DISPLAY) {
        NovaWmWelcomeDisplay display = {0};
        welcome_display(state, &display);
        return WelcomeMakePageSnapshot(client, NOVA_WM_WELCOME_DISPLAY, false, &display,
                                       generation, scale, export_welcome_icon, dst, capacity, written);
    }
    if (state->page == PG_DONE) {
        NovaWmWelcomeFinish finish = {0};
        welcome_finish(state, &finish);
        return WelcomeMakePageSnapshot(client, NOVA_WM_WELCOME_FINISH, false, &finish,
                                       generation, scale, export_welcome_icon, dst, capacity, written);
    }
    return WelcomeMakePaintSnapshot(client, (unsigned)state->page, state->name, (unsigned)state->len,
                                    generation, scale, export_welcome_icon, dst, capacity, written);
}

void WelcomeOpen(void)      { welcome_open(false, false, false); }
void WelcomeFirstBoot(void) { welcome_open(true, false, false); }
void WelcomeTimeZone(void)  { welcome_open(false, true, false); }
void WelcomeKeyboard(void)  { welcome_open(false, false, true); }
