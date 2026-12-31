/*
 * novasettings.exe — Settings: live system, display, sound,
 *   personalization, Bluetooth (novasettings/bluetooth.c), apps (apps.c),
 *   storage, network, Wi-Fi, firewall (firewall.c), accounts, time &
 *   language, printers, NovaOS Update (update.c) and about pages (System
 *   has Recovery: Reset this PC and Advanced startup)
 *
 *   novasettings [PAGE [/add]]     a page by its name or one of its
 *                                  ms-settings: names (/add: Accounts' form)
 *   novasettings /check            the check below; exits with 1 if it fails
 *
 * What the pages show and change goes through novasettings/sys.h, which
 * calls Windows' functions, and novasettings/pictures.h.  A second start
 * gives its page to the window that is open.  An administrator's Settings
 * is started with the administrator's own token by the shell, so that it
 * changes the machine without asking; a standard user's says who may.
 *
 * Every page is an entry of g_pages (its glyph and hooks; its name,
 * ms-settings: names and search words are in userland/include/novasettings.h,
 * which Start's search reads too); one frame draws them all: the sidebar (a
 * search box, then the pages; glyphs only in a narrow window), the page's
 * title, and its content, which scrolls (a scroll bar, the wheel, Page
 * Up/Down) whenever it is taller than the window.  go() is the one way to
 * another page: it closes the page's forms, wipes what was typed and logs
 * "[SETTINGS] Page: NAME".  /check draws every page at three window sizes
 * and checks that each one draws something and scrolls within its range.
 */

#include <novaui.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <novasettings.h>
#include "novasettings/sys.h"
#include "novasettings/pages.h"
#include "novasettings/pictures.h"
#include "welcome/system.h"

#define SETTINGS_TITLE "Settings"
#define BAD_TEXT GDI_C(0xE0, 0x60, 0x60)

#define SIDE_W     200
#define SIDE_SLIM  56                /* the sidebar with glyphs only (a window narrower than SLIM_BELOW) */
#define SLIM_BELOW 680
#define ITEM_H     36
#define HEAD_H     72                /* the page's title: its content starts this far down */
#define FIND_Y     58                /* the search box, in the sidebar */
#define FIND_H     32

/* Personalization's clickable parts, recorded as they are drawn (client
 * coordinates) */
typedef enum { PH_TAB, PH_THEME, PH_PICTURE, PH_ADD_PICTURE, PH_ICONSET, PH_ADD_ICONSET,
               /* (and Accounts': i is the account, field or choice) */
               AH_ADD, AH_PASSWORD, AH_PICTURE, AH_TYPE, AH_REMOVE, AH_FIELD, AH_CHIP, AH_OK, AH_CANCEL,
               AH_PIC, AH_PIC_NONE } PHitKind;
typedef struct {
    GdiRect  r;
    PHitKind kind;
    int      i;                      /* the tab or theme */
    PicPath  path;                   /* the picture, folder or set */
} PHit;
#define PHITS_MAX 48

typedef struct {
    int page; UINT32 sig;            /* the page; what it shows, as last drawn (Network, Wi-Fi, Display) */
    int mon;                         /* Display page: the monitor chosen */
    bool drag, moved;                /* a monitor being dragged in the arrangement */
    int drag_dx, drag_dy;            /* the press inside it (diagram px) */
    int drag_x, drag_y;              /* its top left now (diagram px) */
    char locale[32];                 /* Time & language: the user locale shown */
    int tz;                          /* ... and the time zone */
    int kbd;                         /* ... and the keyboard layout */
    UINT32 sound_sig;                /* Sound: the devices shown (repainted when they change) */
    bool net_edit, net_manual;       /* Network: editing the IP settings; Manual chosen */
    int net_focus;                   /* ... the field typed into */
    char net_text[5][16];            /* ... address, mask, gateway, two DNS servers */
    char net_err[96];                /* ... why Save was refused */
    int ptab;                        /* Personalization: Background (0) or Icons (1) */
    int nhits;                       /* ... what a click there does (set_paint records it) */
    PHit hits[PHITS_MAX];
    int acc_form;                    /* Accounts: the form open (ACC_*), or 0 */
    UINT32 acc_rid;                  /* ... the account it is about */
    int acc_focus;                   /* ... the field typed into */
    bool acc_admin;                  /* ... the account type chosen */
    char acc_text[3][SYS_PASSWORD_MAX + 1];   /* ... its fields (wiped when it closes) */
    char acc_err[96];                /* ... why it was refused */
    char acc_note[96];               /* ... what the last change did */
    bool rec_ask;                    /* System, Recovery: "Reset this PC" waits for its confirmation */
    char rec_note[96];               /* ... why a button did nothing */
    UINT32 prn_sig;                  /* Printers: the ones shown */
    bool prn_focus;                  /* ... typing an address to add */
    char prn_text[160];              /* ... the address */
    char prn_err[96];                /* ... why it was refused */
    int wifi_job;                    /* Wi-Fi: 0, or the scan (1) or connection (2, 3 disconnect) running */
    bool wifi_scanned;               /* ... a scan has run since the page opened */
    int wifi_n, wifi_sel;            /* ... the networks heard; the one chosen (-1 none) */
    NovaWlanBss wifi_bss[NOVAWLAN_MAX_BSS];
    char wifi_ssid[33];              /* ... the network being joined */
    char wifi_key[64];               /* ... its passphrase, as typed (wiped once used) */
    char wifi_user[64];              /* ... an Enterprise network's user name, as typed */
    int wifi_field;                  /* ... which box typing goes to on an Enterprise network: 0 user, 1 password */
    char wifi_note[160];             /* ... what the last connection did */
    bool wifi_have;                  /* ... there is an adapter */
    NovaWlanIf wifi_info;            /* ... as last seen (SysWlan never waits for a scan) */
    int wifi_personal;               /* ... certificates it can sign in with */
    UiScroll sb;                     /* the page's content: pixels down */
    UiScroll nb;                     /* the sidebar's pages: pixels down (in a short window) */
    UINT32 live;                     /* System, Storage: the second shown (repainted each second) */
    bool find;                       /* the search box has the keyboard */
    char query[32];                  /* ... what is typed in it */
    UINT64 looked;                   /* a page's slower look at what it shows (PageEvery) */
    bool again;                      /* the content got shorter: draw it again in range */
    int check;                       /* /check: the step drawn last (0: not checking) */
    int check_drawn, check_bottom;   /* ... the step set_paint drew, and its content's height */
    int check_pass, check_fail;
} Settings;

/* A labelled row inside a card: "Label ........ value" */
static void row(int x, int y, int w, const char *label, const char *value)
{
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    GdiTextT(x + w - 16 - GdiTextW(value), y + 14, value, UI_TEXT2);
}

static void bar(int x, int y, int w, UINT64 used, UINT64 total)
{
    GdiRoundRect(RECT(x, y, w, 8), 4, UI_HOVER, GDI_TRANSPARENT);
    int fw = total ? (int)((UINT64)w * used / total) : 0;
    if (fw > 0) GdiRoundRect(RECT(x, y, fw < 8 ? 8 : fw, 8), 4, UI_ACCENT, GDI_TRANSPARENT);
}

static int page_system(int x, int y, int w)
{
    char cpu[64], up[32], mem[64];
    NovaSysInfo info;
    U64 total, used;
    SysInfo(&info);
    SysCpuName(cpu, sizeof(cpu));
    SysUptime(up, sizeof(up));
    SysMemory(&total, &used);
    snprintf(mem, sizeof(mem), "%u MB (%u MB in use)", (unsigned)(total >> 20), (unsigned)(used >> 20));

    GdiRoundRect(RECT(x, y, w, 96), 8, UI_CARD, GDI_TRANSPARENT);
    GdiRoundGradV(RECT(x + 20, y + 20, 88, 56), 6, GDI_C(0x3A, 0x8A, 0xF0), GDI_C(0x2A, 0xC8, 0xC8));
    GdiTextLarge(x + 128, y + 20, "NOVA-PC", UI_TEXT);
    char ver[64];
    snprintf(ver, sizeof(ver), "NovaOS %s  -  desktop", info.version);
    GdiTextT(x + 128, y + 54, ver, UI_TEXT2);
    y += 112;
    row(x, y, w, "Processor", cpu);           y += 50;
    row(x, y, w, "Installed memory", mem);    y += 50;
    row(x, y, w, "System type", "64-bit operating system, x64 processor"); y += 50;
    row(x, y, w, "Uptime", up);
    return y + 44;
}

/* System's Recovery, REC_DY below the page's top (set_mouse finds its
 * buttons with the same numbers): Reset this PC (keeping your files,
 * fs/reset.h) and Advanced startup (the boot loader's menu, fs/recovery.h),
 * as in Windows' Settings > System > Recovery */
#define REC_DY 324
#define REC_BTN_W 120

static GdiRect r_rec_reset(int x, int y, int w)   { return RECT(x + w - 8 - REC_BTN_W, y + REC_DY + 28 + 6, REC_BTN_W, 32); }
static GdiRect r_rec_cancel(int x, int y, int w)  { return RECT(x + w - 16 - 2 * REC_BTN_W, y + REC_DY + 28 + 6, REC_BTN_W, 32); }
static GdiRect r_rec_restart(int x, int y, int w) { return RECT(x + w - 8 - REC_BTN_W, y + REC_DY + 28 + 50 + 6, REC_BTN_W, 32); }

static void rec_row(int x, int y, int w, const char *label, const char *about, int buttons)
{
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 14, label, UI_TEXT);
    int ax = x + 16 + GdiTextW(label) + 16;
    if (ax + GdiTextW(about) < x + w - 16 - buttons * (REC_BTN_W + 8)) GdiTextT(ax, y + 14, about, UI_TEXT2);
}

static int page_recovery(Settings *st, int x, int y, int w)
{
    int ry = y + REC_DY;
    GdiTextT(x, ry, "Recovery", UI_TEXT);
    ry += 28;
    if (st->rec_ask) {
        rec_row(x, ry, w, "Reset this PC?", "Apps and settings are removed; your files and accounts stay.", 2);
        UiButton(r_rec_cancel(x, y, w), "Cancel", false);
        UiButton(r_rec_reset(x, y, w), "Reset", true);
    } else {
        rec_row(x, ry, w, "Reset this PC", "Remove apps and settings, keep your files", 1);
        UiButton(r_rec_reset(x, y, w), "Reset PC", false);
    }
    ry += 50;
    rec_row(x, ry, w, "Advanced startup", "Restart into safe mode, startup repair or the previous version", 1);
    UiButton(r_rec_restart(x, y, w), "Restart now", false);
    if (st->rec_note[0]) { GdiTextT(x, ry + 54, st->rec_note, UI_TEXT2); return ry + 54 + GDI_FONT_H; }
    return ry + 44;
}

static void recovery_click(Settings *st, int x, int y, int px, int py, int pw)
{
    if (UiHit(r_rec_restart(px, py, pw), x, y)) {
        st->rec_ask = false;
        if (!SysRestartMenu())
            snprintf(st->rec_note, sizeof(st->rec_note), "Advanced startup needs NovaOS installed on a disk.");
    } else if (UiHit(r_rec_reset(px, py, pw), x, y)) {
        if (!st->rec_ask) { st->rec_ask = true; st->rec_note[0] = '\0'; return; }
        st->rec_ask = false;
        if (SysReset()) SysRestart();
        else snprintf(st->rec_note, sizeof(st->rec_note), "%s", SysIsAdmin() ? "Drive C: is not kept on a disk: there is nothing to reset."
                                                                            : "Only an administrator can reset this PC.");
    } else if (st->rec_ask && UiHit(r_rec_cancel(px, py, pw), x, y)) {
        st->rec_ask = false;
    }
}

/* Display page: with more than one monitor, an arrangement of them on top
 * (drag one to move it; click one to choose it), then the chosen one's
 * resolution buttons (chips), modes_dy() below the page's top; set_mouse
 * finds them with the same numbers */
#define CHIP_W   116
#define CHIP_H   32
#define CHIP_GAP 8
#define ARR_H    150
#define ARR_DY   26
#define SNAP     48                  /* logical px: edges this close line up */

static bool multi(void) { return SysMonitors() > 1; }
static SysMonitor mon_at(int i) { SysMonitor m; SysMonitorAt(i, &m); return m; }
static GdiRect mon_rect(int i) { SysMonitor m = mon_at(i); return RECT(m.x, m.y, m.w, m.h); }

/* The modes of monitor @mon (read again after a second) */
typedef struct { int n, w[64], h[64]; } Modes;
static const Modes *head_modes(int mon)
{
    static Modes m;
    static int of = -1;
    static UINT64 when;
    if (of != mon || !when || UiTicks() - when > 100) {
        of = mon;
        when = UiTicks() | 1;
        m.n = SysHeadModes(mon);
        for (int i = 0; i < m.n; i++) SysHeadMode(mon, i, &m.w[i], &m.h[i]);
    }
    return &m;
}

static int modes_dy(void) { return multi() ? ARR_DY + ARR_H + 16 + 26 + 50 + 26 : 26 + 50 + 50 + 26; }

static int chip_cols(int w);
/* The "DPI-aware apps" chips (96 and 192 DPI), on a monitor at scale 2:
 * their top, below the resolution chips (page coordinates) */
static int dpi_chips_dy(int mon, int w)
{
    int cols = chip_cols(w), n = head_modes(mon)->n;
    return modes_dy() + ((n + cols - 1) / cols) * (CHIP_H + CHIP_GAP) + 18 + 26;
}

static int chip_cols(int w)
{
    int n = (w + CHIP_GAP) / (CHIP_W + CHIP_GAP);
    return n < 1 ? 1 : n;
}

static int chosen(Settings *st) { return st->mon >= 0 && st->mon < SysMonitors() ? st->mon : 0; }

/* The arrangement: the virtual desktop scaled into the card at @top (page
 * coordinates x, w), with room around for a monitor to be dragged */
typedef struct { int ox, oy, num, den; GdiRect v; } Arr;

static Arr arr_of(int x, int top, int w)
{
    Arr a;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;                      /* the rectangle around every monitor */
    for (int i = 0; i < SysMonitors(); i++) {
        GdiRect m = mon_rect(i);
        if (m.x < x0) x0 = m.x;
        if (m.y < y0) y0 = m.y;
        if (m.x + m.w > x1) x1 = m.x + m.w;
        if (m.y + m.h > y1) y1 = m.y + m.h;
    }
    a.v = RECT(x0, y0, x1 - x0, y1 - y0);
    GdiRect v = a.v;
    int bw = v.w + 2 * 1280 / 2, bh = v.h + 400;             /* the desktop and a margin */
    a.num = 1; a.den = 1;
    int aw = w - 32, ah = ARR_H - 24;
    if ((INT64)bw * ah > (INT64)bh * aw) { a.num = aw; a.den = bw; } else { a.num = ah; a.den = bh; }
    a.ox = x + 16 + (aw - v.w * a.num / a.den) / 2 - v.x * a.num / a.den;
    a.oy = top + 12 + (ah - v.h * a.num / a.den) / 2 - v.y * a.num / a.den;
    return a;
}

static GdiRect arr_rect(const Arr *a, GdiRect m)
{
    return RECT(a->ox + m.x * a->num / a->den, a->oy + m.y * a->num / a->den,
                m.w * a->num / a->den, m.h * a->num / a->den);
}

static int page_display(Settings *st, int x, int y, int w)
{
    char res[160], scale[64], s1[32];
    int mon = chosen(st);
    struct { int w, h; } cur;
    NovaSysInfo info;
    SysInfo(&info);
    SysHeadMode(mon, -1, &cur.w, &cur.h);
    SysMonitor at = mon_at(mon);
    int top = y;
    if (multi()) {
        GdiTextBold(x, y, "Arrange displays", UI_TEXT);
        GdiRoundRect(RECT(x, y + ARR_DY, w, ARR_H), 8, UI_CARD, GDI_TRANSPARENT);
        Arr a = arr_of(x, y + ARR_DY, w);
        for (int i = 0; i < SysMonitors(); i++) {
            GdiRect r = arr_rect(&a, mon_rect(i));
            if (st->drag && i == mon) { r.x = st->drag_x; r.y = st->drag_y - st->sb.pos; }
            GdiRoundRect(RECT(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 4, i == mon ? UI_ACCENT : UI_HOVER,
                         i == mon ? GDI_WHITE : UI_LINE);
            snprintf(s1, sizeof(s1), "%d", i + 1);
            GdiTextLarge(r.x + (r.w - GdiTextLargeW(s1)) / 2, r.y + r.h / 2 - 15, s1, i == mon ? GDI_WHITE : UI_TEXT);
        }
        y += ARR_DY + ARR_H + 16;
        snprintf(s1, sizeof(s1), "Display %d%s", mon + 1, mon == 0 ? " (main display)" : "");
        GdiTextBold(x, y, s1, UI_TEXT);              y += 26;
        snprintf(res, sizeof(res), "%d x %d, %d%%, at (%d, %d) - %s", cur.w, cur.h, at.scale * 100,
                  at.x, at.y, mon < NOVASYS_HEADS ? info.head[mon] : "");
        row(x, y, w, "Resolution", res);
    } else {
        snprintf(res, sizeof(res), "%d x %d", cur.w, cur.h);
        snprintf(scale, sizeof(scale), "%d%% (desktop %d x %d)", at.scale * 100, at.w, at.h);
        GdiTextBold(x, y, "Scale & layout", UI_TEXT);   y += 26;
        row(x, y, w, "Display resolution", res);         y += 50;
        row(x, y, w, "Scale", scale);
    }

    GdiTextBold(x, top + modes_dy() - 26, "Resolution", UI_TEXT);
    y = top + modes_dy();
    int cols = chip_cols(w), n = head_modes(mon)->n;
    for (int i = 0; i < n; i++) {
        struct { int w, h; } m = { head_modes(mon)->w[i], head_modes(mon)->h[i] };
        int cx = x + (i % cols) * (CHIP_W + CHIP_GAP), cy = y + (i / cols) * (CHIP_H + CHIP_GAP);
        bool on = m.w == cur.w && m.h == cur.h;
        GdiRoundRect(RECT(cx, cy, CHIP_W, CHIP_H), 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        snprintf(s1, sizeof(s1), "%d x %d", m.w, m.h);
        GdiTextCenter(cx, cy + 8, CHIP_W, s1, on ? GDI_WHITE : UI_TEXT);
    }
    y += ((n + cols - 1) / cols) * (CHIP_H + CHIP_GAP) + 18;

    if (at.scale >= 2) {                 /* what DPI-aware programs see (user32's dpi.c) */
        GdiTextBold(x, y, "DPI for DPI-aware apps", UI_TEXT);
        y = top + dpi_chips_dy(mon, w);
        for (int i = 0; i < 2; i++) {
            int cx = x + i * (CHIP_W + CHIP_GAP);
            bool on = at.dpi == (i ? 192 : 96);
            GdiRoundRect(RECT(cx, y, CHIP_W, CHIP_H), 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
            GdiTextCenter(cx, y + 8, CHIP_W, i ? "192 (200%)" : "96 (100%)", on ? GDI_WHITE : UI_TEXT);
        }
        y += CHIP_H + CHIP_GAP + 18;
    }

    GdiTextBold(x, y, "Display adapter", UI_TEXT);   y += 26;
    row(x, y, w, "Driver", info.display_driver);     y += 50;
    if (info.display_adapter[0]) { row(x, y, w, "Adapter", info.display_adapter); y += 50; }
    row(x, y, w, "Presentation", info.can_flip ? "Back buffer, page flipping" : "Back buffer, copied to the screen");
    return y + 44;
}

/* Where a monitor dropped with its top left at (x, y) goes: touching
 * another monitor along the nearest edge, overlapping none, and lined up
 * with an edge of it when that is close */
static void snap_place(int mon, int *px, int *py)
{
    GdiRect me = mon_rect(mon);
    int bx = *px, by = *py;
    INT64 best = -1;
    for (int j = 0; j < SysMonitors(); j++) {
        if (j == mon) continue;
        GdiRect o = mon_rect(j);
        for (int side = 0; side < 4; side++) {
            int x = *px, y = *py;
            if (side < 2) {                          /* left or right of it */
                x = side == 0 ? o.x - me.w : o.x + o.w;
                if (y < o.y - me.h + 1) y = o.y - me.h + 1;
                if (y > o.y + o.h - 1) y = o.y + o.h - 1;
                if (y - o.y < SNAP && y - o.y > -SNAP) y = o.y;
                else if (y + me.h - (o.y + o.h) < SNAP && y + me.h - (o.y + o.h) > -SNAP) y = o.y + o.h - me.h;
            } else {                                 /* above or below it */
                y = side == 2 ? o.y - me.h : o.y + o.h;
                if (x < o.x - me.w + 1) x = o.x - me.w + 1;
                if (x > o.x + o.w - 1) x = o.x + o.w - 1;
                if (x - o.x < SNAP && x - o.x > -SNAP) x = o.x;
                else if (x + me.w - (o.x + o.w) < SNAP && x + me.w - (o.x + o.w) > -SNAP) x = o.x + o.w - me.w;
            }
            bool clash = false;
            for (int k = 0; k < SysMonitors() && !clash; k++) {
                GdiRect q = mon_rect(k);
                if (k != mon && x < q.x + q.w && q.x < x + me.w && y < q.y + q.h && q.y < y + me.h) clash = true;
            }
            if (clash) continue;
            INT64 d = (INT64)(x - *px) * (x - *px) + (INT64)(y - *py) * (y - *py);
            if (best < 0 || d < best) { best = d; bx = x; by = y; }
        }
    }
    *px = bx; *py = by;
}

/* Sound: the outputs, then the inputs, one row each (the default one's
 * circle filled); clicking a row makes that device the default, as
 * Windows' "Choose where to play sound" does.  Programs that chose a
 * device keep it.  Each row has the device's own volume slider at its
 * right (clicking the slider sets that device's level, as each device's
 * slider in Windows' Sound settings does).  The choice and the levels are
 * kept across restarts (kernel/drivers/audio.c).  Rows are SOUND_ROW apart;
 * sound_rows() places them for set_paint and set_mouse alike. */
#define SOUND_ROW    50
#define SOUND_HEAD   26
#define SOUND_GAP    16
#define SOUND_SLIDER 160                 /* the slider's track, ending 72 px from the row's right */

static int slider_x(int x, int w) { return x + w - 72 - SOUND_SLIDER; }

typedef struct { SysSound out[SYS_SOUND_MAX], in[SYS_SOUND_MAX]; int nout, nin; } SoundDevs;

static void sound_devs(SoundDevs *d)
{
    d->nout = SysSounds(false, d->out);
    d->nin = SysSounds(true, d->in);
}

/* The top of the input heading, below the outputs (page coordinates) */
static int sound_in_dy(const SoundDevs *d)
{
    return SOUND_HEAD + (d->nout ? d->nout : 1) * SOUND_ROW + SOUND_GAP;
}

static UINT32 sound_sig(const SoundDevs *d)
{
    UINT32 sig = (UINT32)(d->nout * 31 + d->nin);
    for (int i = 0; i < d->nout; i++)
        sig = sig * 131 + d->out[i].id * 2 + d->out[i].is_default + d->out[i].volume * 7 + d->out[i].mute;
    for (int i = 0; i < d->nin; i++)
        sig = sig * 137 + d->in[i].id * 2 + d->in[i].is_default + d->in[i].volume * 7 + d->in[i].mute;
    return sig;
}

static void sound_row(int x, int y, int w, const SysSound *a)
{
    GdiRoundRect(RECT(x, y, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiRoundRect(RECT(x + 16, y + 14, 16, 16), 8, a->is_default ? UI_ACCENT : UI_LINE, GDI_TRANSPARENT);
    GdiRoundRect(RECT(x + 18, y + 16, 12, 12), 6, UI_CARD, GDI_TRANSPARENT);
    if (a->is_default) GdiRoundRect(RECT(x + 20, y + 18, 8, 8), 4, UI_ACCENT, GDI_TRANSPARENT);
    GdiTextT(x + 44, y + 14, a->name, UI_TEXT);
    int sx = slider_x(x, w), fill = (int)((UINT64)SOUND_SLIDER * a->volume / 65536);
    int lx = sx - 20 - GdiTextW("Default");                   /* (left out where a long name reaches it) */
    if (a->is_default && lx >= x + 44 + GdiTextW(a->name) + 16) GdiTextT(lx, y + 14, "Default", UI_TEXT2);
    GdiRoundRect(RECT(sx, y + 20, SOUND_SLIDER, 4), 2, UI_LINE, GDI_TRANSPARENT);
    if (fill > 0) GdiRoundRect(RECT(sx, y + 20, fill, 4), 2, a->mute ? UI_TEXT2 : UI_ACCENT, GDI_TRANSPARENT);
    GdiRoundRect(RECT(sx + fill - 7, y + 15, 14, 14), 7, a->mute ? UI_TEXT2 : UI_ACCENT, GDI_TRANSPARENT);
    char pct[16];
    if (a->mute) strcpy(pct, "Muted");
    else snprintf(pct, sizeof(pct), "%u%%", (unsigned)((a->volume * 100ull + 32768) / 65536));
    GdiTextT(x + w - 16 - GdiTextW(pct), y + 14, pct, UI_TEXT2);
}

/* A click at @dx on a row of device @a: on its slider, set its volume
 * there; elsewhere, make it the default */
static void sound_row_click(bool capture, const SysSound *a, int dx, int w)
{
    int sx = slider_x(0, w);
    if (dx >= sx - 8 && dx <= sx + SOUND_SLIDER + 8) {
        int v = dx - sx;
        v = v < 0 ? 0 : v > SOUND_SLIDER ? SOUND_SLIDER : v;
        UINT32 vol = (UINT32)((UINT64)v * 65536 / SOUND_SLIDER);
        SysSoundVolume(capture, a->id, vol);
        UiLog("[SETTINGS] %s volume %u%%\n", a->name, (unsigned)((vol * 100ull + 32768) / 65536));
        return;
    }
    SysSoundDefault(capture, a->id);
}

static int page_sound(Settings *st, int x, int y, int w)
{
    SoundDevs d;
    sound_devs(&d);
    st->sound_sig = sound_sig(&d);
    GdiTextBold(x, y, "Output: choose where to play sound", UI_TEXT);
    for (int i = 0; i < d.nout; i++) sound_row(x, y + SOUND_HEAD + i * SOUND_ROW, w, &d.out[i]);
    if (!d.nout) row(x, y + SOUND_HEAD, w, "No output devices found", "");
    int iy = y + sound_in_dy(&d);
    GdiTextBold(x, iy, "Input: choose a device for speaking or recording", UI_TEXT);
    for (int i = 0; i < d.nin; i++) sound_row(x, iy + SOUND_HEAD + i * SOUND_ROW, w, &d.in[i]);
    if (!d.nin) row(x, iy + SOUND_HEAD, w, "No input devices found", "");
    return iy + SOUND_HEAD + (d.nin ? d.nin : 1) * SOUND_ROW;
}

/* A click on the Sound page at page coordinates (@dx, @dy) below its top */
static void sound_click(int dx, int dy, int w)
{
    SoundDevs d;
    sound_devs(&d);
    if (dx < 0 || dx >= w) return;
    int r = (dy - SOUND_HEAD) / SOUND_ROW;
    if (dy >= SOUND_HEAD && (dy - SOUND_HEAD) % SOUND_ROW < 44 && r < d.nout) {
        sound_row_click(false, &d.out[r], dx, w);
        return;
    }
    int iy = dy - sound_in_dy(&d) - SOUND_HEAD;
    r = iy / SOUND_ROW;
    if (iy >= 0 && iy % SOUND_ROW < 44 && r < d.nin) sound_row_click(true, &d.in[r], dx, w);
}

static int page_storage(int x, int y, int w)
{
    U64 total, used;
    NovaSysDisk d;
    SysMemory(&total, &used);
    SysDisk(&d);
    char a[128], b[64];

    GdiRoundRect(RECT(x, y, w, 92), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, "Memory (RAM)", UI_TEXT);
    snprintf(a, sizeof(a), "%u MB used of %u MB", (unsigned)(used >> 20), (unsigned)(total >> 20));
    GdiTextT(x + 16, y + 38, a, UI_TEXT2);
    bar(x + 16, y + 66, w - 32, used, total);
    y += 108;

    GdiRoundRect(RECT(x, y, w, 92), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, "Local Disk (C:)", UI_TEXT);
    const char *files = d.files == 1 ? "" : "s";
    AppFormatSize(d.direct ? d.total - d.free : d.bytes, b, sizeof(b));
    if (d.direct) {                                          /* (C: is the volume itself: docs/design/disk-c.md) */
        char t[24];
        AppFormatSize(d.total, t, sizeof(t));
        snprintf(a, sizeof(a), "%s used of %s on %s", b, t, d.where);
    } else if (d.saved)
        snprintf(a, sizeof(a), "%s in %u file%s; saved to disk %s", b, d.files, files, d.where);
    else
        snprintf(a, sizeof(a), "%s in %u file%s; no disk found, reset on reboot", b, d.files, files);
    GdiTextT(x + 16, y + 38, a, UI_TEXT2);
    if (d.has_space) bar(x + 16, y + 66, w - 32, d.total - d.free, d.total);   /* the disk's use */
    else bar(x + 16, y + 66, w - 32, d.bytes, d.bytes + 1024 * 1024);
    return y + 92;
}

/* Network: the Edit button on the Ethernet card, and the IP settings form
 * (layout shared by set_paint + set_mouse) */
#define NET_FIELDS  5
#define NET_CHIP_W  168
#define NET_BOX_W   200

/* An IPv4 address in network byte order, as NovaAdapter has them */
static void ip_text(UINT32 ip, char *out, int cap)
{
    const UINT8 *b = (const UINT8 *)&ip;
    snprintf(out, (size_t)cap, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static bool ip_parse(const char *s, UINT32 *ip)
{
    UINT8 b[4];
    for (int i = 0; i < 4; i++) {
        unsigned v = 0;
        int n = 0;
        while (*s >= '0' && *s <= '9' && n < 3) { v = v * 10 + (unsigned)(*s++ - '0'); n++; }
        if (!n || v > 255 || *s != (i < 3 ? '.' : '\0')) return false;
        if (i < 3) s++;
        b[i] = (UINT8)v;
    }
    memcpy(ip, b, 4);
    return true;
}

enum { NET_CONFIGURED = 1, NET_LINK = 2, NET_PRESENT = 4 };    /* NovaAdapter.flags */
static bool net_dhcp6(const NovaAdapter *a)                     /* a DHCPv6 lease is held */
{
    for (int i = 0; i < 16; i++) if (a->dhcp6_server[i]) return true;
    return false;
}

static const char *const g_net_labels[NET_FIELDS] = {
    "IP address", "Subnet mask", "Gateway", "Preferred DNS", "Alternate DNS"
};
static GdiRect r_net_edit(int x, int y, int w) { return RECT(x + w - 16 - 96, y + 20, 96, 32); }
static GdiRect r_net_chip(int x, int y, int i) { return RECT(x + i * (NET_CHIP_W + CHIP_GAP), y + 88 + 26, NET_CHIP_W, CHIP_H); }
/* field @f's row (manual: all five; automatic: the two DNS servers only) */
static bool net_shown(const Settings *st, int f) { return st->net_manual || f >= 3; }
static int net_row_y(const Settings *st, int y, int f)
{
    int r = 0;
    for (int i = 0; i < f; i++) r += net_shown(st, i);
    return y + 88 + 26 + CHIP_H + 16 + r * 50;
}
static GdiRect r_net_box(const Settings *st, int x, int y, int w, int f)
{
    return RECT(x + w - 16 - NET_BOX_W, net_row_y(st, y, f) + 6, NET_BOX_W, 32);
}
static int net_end_y(const Settings *st, int y) { return net_row_y(st, y, NET_FIELDS); }
static GdiRect r_net_save(const Settings *st, int x, int y)   { return RECT(x, net_end_y(st, y) + 28, 100, 32); }
static GdiRect r_net_cancel(const Settings *st, int x, int y) { return RECT(x + 112, net_end_y(st, y) + 28, 100, 32); }

static int net_form(Settings *st, int x, int y, int w)
{
    GdiTextBold(x, y + 88, "IP assignment", UI_TEXT);
    for (int i = 0; i < 2; i++) {
        GdiRect r = r_net_chip(x, y, i);
        bool on = st->net_manual == (i == 1);
        GdiRoundRect(r, 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(r.x, r.y + 8, r.w, i ? "Manual" : "Automatic (DHCP)", on ? GDI_WHITE : UI_TEXT);
    }
    for (int f = 0; f < NET_FIELDS; f++) {
        if (!net_shown(st, f)) continue;
        int ry = net_row_y(st, y, f);
        GdiRoundRect(RECT(x, ry, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, ry + 14, g_net_labels[f], UI_TEXT);
        GdiRect b = r_net_box(st, x, y, w, f);
        GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(b, 6, f == st->net_focus ? UI_ACCENT : GDI_WHITE, f == st->net_focus ? 200 : 30);
        GdiTextT(b.x + 10, b.y + (b.h - GDI_FONT_H) / 2, st->net_text[f], UI_TEXT);
        if (f == st->net_focus)                                            /* the caret */
            GdiFillRect(RECT(b.x + 10 + GdiTextW(st->net_text[f]) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    }
    int ey = net_end_y(st, y);
    GdiTextT(x, ey, st->net_manual ? "Leave the DNS servers blank for none." :
                                     "Leave the DNS servers blank to get them from DHCP.", UI_TEXT2);
    UiButton(r_net_save(st, x, y), "Save", true);
    UiButton(r_net_cancel(st, x, y), "Cancel", false);
    if (st->net_err[0]) GdiTextT(x + 228, ey + 36, st->net_err, GDI_C(0xE0, 0x60, 0x60));
    return ey + 28 + 32;
}

static void net_begin_edit(Settings *st)
{
    NovaAdapter ns;
    NovaNetConfig c;
    SysAdapter(&ns);
    SysNetConfig(&c);
    bool up = ns.flags & NET_CONFIGURED;
    memset(st->net_text, 0, sizeof(st->net_text));
    st->net_manual = c.manual_ip != 0;
    UINT32 ip = c.manual_ip ? c.ip : up ? ns.ip : 0;      /* (start from what is in use) */
    UINT32 v[NET_FIELDS] = { ip, c.manual_ip ? c.mask : up ? ns.mask : 0,
                             c.manual_ip ? c.gw : up ? ns.gw : 0,
                             c.manual_dns ? c.dns[0] : 0, c.manual_dns ? c.dns[1] : 0 };
    for (int f = 0; f < NET_FIELDS; f++)
        if (v[f]) ip_text(v[f], st->net_text[f], sizeof(st->net_text[f]));
    st->net_focus = st->net_manual ? 0 : 3;
    st->net_err[0] = '\0';
    st->net_edit = true;
}

static void net_save(Settings *st)
{
    NovaNetConfig c;
    memset(&c, 0, sizeof(c));
    UINT32 v[NET_FIELDS] = { 0 };
    for (int f = 0; f < NET_FIELDS; f++) {
        if (!net_shown(st, f) || !st->net_text[f][0]) continue;
        if (!ip_parse(st->net_text[f], &v[f])) {
            snprintf(st->net_err, sizeof(st->net_err), "The %s is not a valid IPv4 address.", g_net_labels[f]);
            st->net_focus = f;
            return;
        }
    }
    c.manual_ip = st->net_manual;
    c.ip = v[0]; c.mask = v[1]; c.gw = v[2];
    c.dns[0] = v[3]; c.dns[1] = v[4];
    c.manual_dns = v[3] || v[4] || c.manual_ip;
    int r = SysSetNetConfig(&c);
    if (!r) { st->net_edit = false; return; }
    snprintf(st->net_err, sizeof(st->net_err), "%s", r > 0 ? c.err : "Only an administrator can change the IP settings.");
}

static bool net_mouse(Settings *st, int x, int y, int w, int mx, int my)
{
    if (!st->net_edit) {
        NovaAdapter ns;
        SysAdapter(&ns);
        if ((ns.flags & NET_PRESENT) && UiHit(r_net_edit(x, y, w), mx, my)) { net_begin_edit(st); return true; }
        return false;
    }
    for (int i = 0; i < 2; i++)
        if (UiHit(r_net_chip(x, y, i), mx, my)) {
            st->net_manual = i == 1;
            if (!net_shown(st, st->net_focus)) st->net_focus = 3;
            return true;
        }
    for (int f = 0; f < NET_FIELDS; f++)
        if (net_shown(st, f) && UiHit(r_net_box(st, x, y, w, f), mx, my)) { st->net_focus = f; return true; }
    if (UiHit(r_net_save(st, x, y), mx, my)) { net_save(st); return true; }
    if (UiHit(r_net_cancel(st, x, y), mx, my)) { st->net_edit = false; return true; }
    return false;
}

static void net_key(Settings *st, const KeyEvent *k)
{
    if (k->scancode == KEY_ESC) { st->net_edit = false; return; }
    if (k->scancode == KEY_ENTER && !k->extended) { net_save(st); return; }
    if (k->scancode == KEY_TAB || (k->extended && (k->scancode == KEY_UP || k->scancode == KEY_DOWN))) {
        int d = (k->scancode == KEY_UP || (k->scancode == KEY_TAB && k->shift)) ? -1 : 1, f = st->net_focus;
        do f = (f + d + NET_FIELDS) % NET_FIELDS; while (!net_shown(st, f));
        st->net_focus = f;
        return;
    }
    char *t = st->net_text[st->net_focus];
    size_t n = strlen(t);
    if (k->ch == '\b') { if (n) t[n - 1] = '\0'; }
    else if (!k->ctrl && !k->alt && ((k->ch >= '0' && k->ch <= '9') || k->ch == '.') && n < sizeof(st->net_text[0]) - 1) {
        t[n] = k->ch;
        t[n + 1] = '\0';
    }
}

static int page_network(Settings *st, int x, int y, int w)
{
    NovaAdapter ns;
    NovaNetConfig cfg;
    SysAdapter(&ns);
    SysNetConfig(&cfg);
    bool present = ns.flags & NET_PRESENT, link = ns.flags & NET_LINK, up = ns.flags & NET_CONFIGURED, dhcp6 = net_dhcp6(&ns);
    char mac[24], ip[20], mask[20], gw[20], dns[160];
    int top = y;

    GdiRoundRect(RECT(x, y, w, 72), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, "Ethernet", UI_TEXT);
    const char *state = !present ? "No network adapter found" :
                        !link ? "Disconnected (no link)" :
                        !up && dhcp6 ? "Connected (IPv6, DHCPv6)" :
                        !up ? "Connecting (waiting for DHCP)..." : "Connected";
    GdiColor dot = up || dhcp6 ? GDI_C(0x2E, 0xB8, 0x5C) :
                   link ? GDI_C(0xE8, 0xA8, 0x20) : GDI_C(0xD0, 0x40, 0x40);
    GdiRoundRect(RECT(x + 16, y + 44, 10, 10), 5, dot, GDI_TRANSPARENT);
    GdiTextT(x + 34, y + 40, state, UI_TEXT2);
    if (present && !st->net_edit) UiButton(r_net_edit(x, y, w), "Edit", false);
    if (present && st->net_edit) return net_form(st, x, top, w);
    y += 88;
    if (!present) {
        GdiTextT(x, y, "Plug in a network cable, or add a network adapter (Device Manager lists the ones found).",
                 UI_TEXT2);
        return y + GDI_FONT_H;
    }

    snprintf(mac, sizeof(mac), "%02X-%02X-%02X-%02X-%02X-%02X", ns.mac[0], ns.mac[1],
              ns.mac[2], ns.mac[3], ns.mac[4], ns.mac[5]);
    row(x, y, w, "Adapter", ns.adapter);          y += 50;
    row(x, y, w, "Physical address (MAC)", mac);  y += 50;
    for (int i = 0; i < ns.ip6_count; i++) {                  /* the DHCPv6 lease (RFC 8415) */
        if (!ns.ip6_dhcp[i]) continue;
        char text[64];
        SysIp6Text(ns.ip6[i], text, sizeof(text));
        row(x, y, w, "IPv6 address (DHCPv6)", text); y += 50;
    }
    if (dhcp6) {
        char lease[64];
        if (ns.dhcp6_valid == 0xFFFFFFFFu) strcpy(lease, "Does not expire");
        else {
            UINT32 left = ns.dhcp6_valid > ns.dhcp6_age ? ns.dhcp6_valid - ns.dhcp6_age : 0;
            snprintf(lease, sizeof(lease), "Expires in %u min %u s (renewed before then)", (unsigned)(left / 60), (unsigned)(left % 60));
        }
        row(x, y, w, "DHCPv6 lease", lease); y += 50;
    }
    if (ns.dns_suffix[0]) { row(x, y, w, "DNS suffix search list", ns.dns_suffix); y += 50; }
    if (!up) return y - 6;
    ip_text(ns.ip, ip, sizeof(ip));
    ip_text(ns.mask, mask, sizeof(mask));
    ip_text(ns.gw, gw, sizeof(gw));
    dns[0] = '\0';
    for (int i = 0; i < ns.dns_count && i < 3; i++) {
        char one[64];
        UINT32 v4;
        memcpy(&v4, ns.dns[i], 4);
        if (ns.dns_v6[i]) SysIp6Text(ns.dns[i], one, sizeof(one));
        else ip_text(v4, one, sizeof(one));
        size_t n = strlen(dns);
        snprintf(dns + n, sizeof(dns) - n, "%s%s", n ? ", " : "", one);
    }
    if (!dns[0]) strcpy(dns, "None");
    row(x, y, w, cfg.manual_ip ? "IPv4 address (manual)" : "IPv4 address (DHCP)", ip);  y += 50;
    row(x, y, w, "Subnet mask", mask);            y += 50;
    row(x, y, w, "Default gateway", ns.gw ? gw : "None"); y += 50;
    row(x, y, w, cfg.manual_dns ? "DNS servers (manual)" : "DNS servers", dns); y += 50;
    char roots[48];
    int added = SysCertificates("ROOT");
    if (added) snprintf(roots, sizeof(roots), "Mozilla CA list and %d imported", added);
    else       strcpy(roots, "Mozilla CA list");
    row(x, y, w, "Trusted root certificates (HTTPS)", roots);
    return y + 44;
}

/* Wi-Fi: the adapter's state, the networks its last scan heard (a scan
 * runs when the page opens and on Refresh), and joining one: choose it
 * (a click, or Up and Down), type its passphrase if it is secured (on a
 * WPA2-Enterprise network a user name and password, or nothing to sign in
 * with the certificate in the personal store), then Connect (or Enter).  Scans and connections run in the background
 * (novasettings/radio.c), through the calls netsh wlan makes.
 * Layout shared by set_paint + set_mouse. */
#define WIFI_ROW_H   56
#define WIFI_SHOWN   6
#define WIFI_FORM_H  52              /* (below the chosen row: the passphrase and Connect) */
#define WIFI_FIELD_H 40              /* (an Enterprise network's user name box, above its password) */
static GdiRect r_wifi_refresh(int x, int y, int w)    { return RECT(x + w - 16 - 96, y + 20, 96, 32); }
static GdiRect r_wifi_disconnect(int x, int y, int w) { return RECT(x + w - 16 - 96 - 12 - 120, y + 20, 120, 32); }
static bool wifi_secured(const NovaWlanBss *b) { return b->security != NOVAWLAN_OPEN; }
/* WPA2- or WPA3-Enterprise (802.1X): a user name
 * and password (PEAP), or neither when a certificate is in the personal
 * store (EAP-TLS) */
static bool wifi_enterprise(const NovaWlanBss *b)
{
    return b->security == NOVAWLAN_ENTERPRISE || b->security == NOVAWLAN_WPA3_ENTERPRISE;
}
static bool wifi_sel_enterprise(const Settings *st)
{
    return st->wifi_sel >= 0 && st->wifi_sel < st->wifi_n && wifi_enterprise(&st->wifi_bss[st->wifi_sel]);
}
static int wifi_form_h(const Settings *st) { return WIFI_FORM_H + (wifi_sel_enterprise(st) ? WIFI_FIELD_H : 0); }
static int wifi_row_y(const Settings *st, int y, int i)
{
    return y + 88 + i * WIFI_ROW_H + (st->wifi_sel >= 0 && i > st->wifi_sel ? wifi_form_h(st) : 0);
}
static GdiRect r_wifi_user(const Settings *st, int x, int y, int w)
{
    return RECT(x + 16, wifi_row_y(st, y, st->wifi_sel) + WIFI_ROW_H - 4, w - 32 - 112, 32);
}
static GdiRect r_wifi_key(const Settings *st, int x, int y, int w)
{
    return RECT(x + 16, wifi_row_y(st, y, st->wifi_sel) + WIFI_ROW_H - 4 + (wifi_sel_enterprise(st) ? WIFI_FIELD_H : 0),
                w - 32 - 112, 32);
}
static GdiRect r_wifi_connect(const Settings *st, int x, int y, int w)
{
    GdiRect k = r_wifi_key(st, x, y, w);
    return RECT(x + w - 16 - 100, k.y, 100, 32);
}

static void wifi_scan(Settings *st)
{
    if (st->wifi_job || !st->wifi_have) return;
    if (SysWlanScan()) st->wifi_job = 1;
}

static void wifi_connect(Settings *st)
{
    if (st->wifi_job || st->wifi_sel < 0 || st->wifi_sel >= st->wifi_n) return;
    const NovaWlanBss *b = &st->wifi_bss[st->wifi_sel];
    bool ent = wifi_enterprise(b);
    if (ent && st->wifi_key[0] && !st->wifi_user[0]) {          /* (PEAP: both) */
        snprintf(st->wifi_note, sizeof(st->wifi_note), "Type your user name for \"%s\".", b->ssid);
        st->wifi_field = 0;
        return;
    }
    if (ent && !st->wifi_key[0] && !st->wifi_personal) {       /* (EAP-TLS needs a certificate) */
        snprintf(st->wifi_note, sizeof(st->wifi_note), "Type your user name and password for \"%s\", or import "
                  "your certificate (certutil -importpfx).", b->ssid);
        return;
    }
    if (wifi_secured(b) && !ent && !st->wifi_key[0]) {
        snprintf(st->wifi_note, sizeof(st->wifi_note), "Type the network security key for \"%s\".", b->ssid);
        return;
    }
    strcpy(st->wifi_ssid, b->ssid);
    /* (Enterprise: a user name with a password signs in with PEAP; a user
     * name alone, or nothing, with that user's or the newest certificate) */
    NovaWlanConnect c;
    memset(&c, 0, sizeof(c));
    strcpy(c.ssid, st->wifi_ssid);
    if (wifi_secured(b)) strcpy(c.key, st->wifi_key);
    if (ent) strcpy(c.user, st->wifi_user);
    c.eap = !ent ? NOVAWLAN_EAP_NONE : c.key[0] ? NOVAWLAN_EAP_PEAP : NOVAWLAN_EAP_TLS;
    bool started = SysWlanConnect(&c);
    memset(&c, 0, sizeof(c));
    if (!started) {
        strcpy(st->wifi_note, "The wireless adapter is busy; try again.");
        return;
    }
    memset(st->wifi_key, 0, sizeof(st->wifi_key));
    st->wifi_note[0] = '\0';
    st->wifi_job = 2;
}

static void wifi_disconnect(Settings *st)
{
    if (st->wifi_job) return;
    if (SysWlanDisconnect()) { st->wifi_job = 3; st->wifi_note[0] = '\0'; }
}

/* A background scan or connection finished: true if the page changed */
static bool wifi_poll(Settings *st)
{
    if (st->wifi_job == 1) {
        int n;
        if (!SysWlanDone(&n)) return false;
        char chosen[33] = "";
        if (st->wifi_sel >= 0 && st->wifi_sel < st->wifi_n) strcpy(chosen, st->wifi_bss[st->wifi_sel].ssid);
        st->wifi_n = n < 0 ? 0 : n < NOVAWLAN_MAX_BSS ? n : NOVAWLAN_MAX_BSS;
        memcpy(st->wifi_bss, SysWlanFound(), (size_t)st->wifi_n * sizeof(st->wifi_bss[0]));
        st->wifi_sel = -1;
        for (int i = 0; i < st->wifi_n; i++) if (chosen[0] && !strcmp(st->wifi_bss[i].ssid, chosen)) st->wifi_sel = i;
        if (n < 0) strcpy(st->wifi_note, "The scan failed.");
        UiLog("[SETTINGS] Wi-Fi: %d network(s) found\n", st->wifi_n);
        st->wifi_job = 0;
        st->wifi_scanned = true;
        return true;
    }
    if (st->wifi_job == 2 || st->wifi_job == 3) {
        int r;
        if (!SysWlanDone(&r)) return false;
        const char *s = st->wifi_ssid;
        switch (r) {
        case NOVAWLAN_OK:
            if (st->wifi_job == 2) UiLog("[SETTINGS] Wi-Fi: connected to %s\n", s);
            else UiLog("[SETTINGS] Wi-Fi: disconnected\n");
            st->wifi_note[0] = '\0';
            st->wifi_sel = -1;
            break;
        case NOVAWLAN_NO_NETWORK:  snprintf(st->wifi_note, sizeof(st->wifi_note), "\"%s\" is not in range now.", s); break;
        case NOVAWLAN_BAD_KEY:     snprintf(st->wifi_note, sizeof(st->wifi_note),
                                         "The network security key isn't correct: \"%s\" did not accept it.", s); break;
        case NOVAWLAN_KEY_FORMAT:  strcpy(st->wifi_note, "A WPA2 passphrase is 8 to 63 characters, or 64 hexadecimal "
                                                     "digits; a WPA3 password 8 to 63 characters."); break;
        case NOVAWLAN_NEEDS_KEY:   snprintf(st->wifi_note, sizeof(st->wifi_note), "Type the network security key for \"%s\".", s);
                               break;
        case NOVAWLAN_UNSUPPORTED: snprintf(st->wifi_note, sizeof(st->wifi_note), "\"%s\" uses security NovaOS does not "
                                         "support yet (WEP, WPA or WPA3-Enterprise 192-bit).", s); break;
        case NOVAWLAN_NEEDS_USER:  snprintf(st->wifi_note, sizeof(st->wifi_note), "\"%s\" is an Enterprise network: type your "
                                         "user name and password, or import your certificate (certutil -importpfx).", s);
                               break;
        case NOVAWLAN_NO_CERT:     snprintf(st->wifi_note, sizeof(st->wifi_note), "There is no certificate for that user "
                                         "in the personal store: type the password too, or import the certificate."); break;
        case NOVAWLAN_UNTRUSTED:   snprintf(st->wifi_note, sizeof(st->wifi_note), "The sign-in server of \"%s\" has a "
                                         "certificate from a root that is not trusted.", s); break;
        case NOVAWLAN_CERT_REFUSED: snprintf(st->wifi_note, sizeof(st->wifi_note), "The sign-in server of \"%s\" did not "
                                          "accept your certificate.", s); break;
        default:               snprintf(st->wifi_note, sizeof(st->wifi_note), "Can't connect to \"%s\".", s);
        }
        if (r != NOVAWLAN_OK) UiLog("[SETTINGS] Wi-Fi: %s\n", st->wifi_note);
        st->wifi_job = 0;
        return true;
    }
    return false;
}

/* Four signal bars, @q (0-100) of them lit */
static void wifi_bars(int x, int y, UINT32 q)
{
    for (int i = 0; i < 4; i++) {
        int h = 5 + i * 4;
        bool on = q > (UINT32)(i * 25);
        GdiFillRect(RECT(x + i * 6, y + 18 - h, 4, h), on ? UI_TEXT : UI_LINE);
    }
}

static int page_wifi(Settings *st, int x, int y, int w)
{
    st->wifi_personal = SysCertificates("MY");
    bool have = st->wifi_have = SysWlan(&st->wifi_info);
    const NovaWlanIf info = st->wifi_info;
    GdiRoundRect(RECT(x, y, w, 72), 8, UI_CARD, GDI_TRANSPARENT);
    GdiTextBold(x + 16, y + 14, have && info.description[0] ? info.description : "Wi-Fi", UI_TEXT);
    char state[128];
    if (!have) strcpy(state, "No Wi-Fi adapter found");
    else if (st->wifi_job == 2) snprintf(state, sizeof(state), "Connecting to %s...", st->wifi_ssid);
    else if (st->wifi_job == 3) strcpy(state, "Disconnecting...");
    else if (info.connected) snprintf(state, sizeof(state), "Connected to %s (%s)", info.bss.ssid, info.bss.auth);
    else if (st->wifi_job == 1) strcpy(state, "Looking for networks...");
    else strcpy(state, "Not connected");
    GdiColor dot = !have ? GDI_C(0xD0, 0x40, 0x40) : info.connected ? GDI_C(0x2E, 0xB8, 0x5C) : GDI_C(0xE8, 0xA8, 0x20);
    GdiRoundRect(RECT(x + 16, y + 44, 10, 10), 5, dot, GDI_TRANSPARENT);
    GdiTextT(x + 34, y + 40, state, UI_TEXT2);
    if (!have) {
        GdiTextT(x, y + 88, "Wi-Fi needs a wireless adapter with a Windows driver (Device Manager lists the "
                            "devices found).", UI_TEXT2);
        return y + 88 + GDI_FONT_H;
    }
    UiButton(r_wifi_refresh(x, y, w), "Refresh", false);
    if (info.connected) UiButton(r_wifi_disconnect(x, y, w), "Disconnect", false);
    int n = st->wifi_n < WIFI_SHOWN ? st->wifi_n : WIFI_SHOWN;
    if (!n) {
        GdiTextT(x, y + 96, st->wifi_scanned ? "No networks in range." : "Looking for networks...", UI_TEXT2);
        if (!st->wifi_note[0]) return y + 96 + GDI_FONT_H;
    }
    for (int i = 0; i < n; i++) {
        const NovaWlanBss *b = &st->wifi_bss[i];
        int ry = wifi_row_y(st, y, i);
        bool sel = i == st->wifi_sel, here = info.connected && !strcmp(info.bss.ssid, b->ssid);
        GdiRoundRect(RECT(x, ry, w, WIFI_ROW_H - 8 + (sel ? wifi_form_h(st) : 0)), 8, sel ? UI_HOVER : UI_CARD, GDI_TRANSPARENT);
        wifi_bars(x + 16, ry + 12, b->quality);
        GdiTextBold(x + 52, ry + 6, b->ssid[0] ? b->ssid : "(hidden network)", UI_TEXT);
        char line[128];
        snprintf(line, sizeof(line), "%s%s  -  Signal %u%%  -  %s GHz, channel %u", here ? "Connected  -  " : "",
                  wifi_secured(b) ? b->auth : "Open", b->quality,
                  b->band == 1 ? "2.4" : b->band == 2 ? "5" : "6", b->channel);
        GdiTextT(x + 52, ry + 26, line, UI_TEXT2);
        if (!sel || here) continue;
        bool ent = wifi_enterprise(b);
        if (ent) {                                  /* (the user name box, above the password) */
            GdiRect u = r_wifi_user(st, x, y, w);
            GdiRoundRect(u, 6, UI_BG, GDI_TRANSPARENT);
            GdiRoundBorderAlpha(u, 6, UI_ACCENT, st->wifi_field == 0 ? 200 : 80);
            if (st->wifi_user[0]) GdiTextT(u.x + 10, u.y + (u.h - GDI_FONT_H) / 2, st->wifi_user, UI_TEXT);
            else GdiTextT(u.x + 10, u.y + (u.h - GDI_FONT_H) / 2, "User name", UI_TEXT2);
            if (st->wifi_field == 0)
                GdiFillRect(RECT(u.x + 10 + GdiTextW(st->wifi_user) + 1, u.y + 7, 2, u.h - 14), UI_ACCENT);
        }
        if (wifi_secured(b)) {
            GdiRect k = r_wifi_key(st, x, y, w);
            bool focus = !ent || st->wifi_field == 1;
            GdiRoundRect(k, 6, UI_BG, GDI_TRANSPARENT);
            GdiRoundBorderAlpha(k, 6, UI_ACCENT, focus ? 200 : 80);
            char dots[64];
            size_t kl = strlen(st->wifi_key);
            for (size_t c = 0; c < kl; c++) dots[c] = '*';
            dots[kl] = '\0';
            if (kl) GdiTextT(k.x + 10, k.y + (k.h - GDI_FONT_H) / 2, dots, UI_TEXT);
            else GdiTextT(k.x + 10, k.y + (k.h - GDI_FONT_H) / 2,
                          !ent ? "Network security key" : st->wifi_personal ? "Password (none: sign in with your certificate)"
                                                                         : "Password", UI_TEXT2);
            if (focus) GdiFillRect(RECT(k.x + 10 + GdiTextW(dots) + 1, k.y + 7, 2, k.h - 14), UI_ACCENT);
        }
        UiButton(r_wifi_connect(st, x, y, w), "Connect", true);
    }
    int ny = n ? wifi_row_y(st, y, n) + 4 : y + 96 + 24;
    if (st->wifi_n > WIFI_SHOWN) {
        char more[64];
        snprintf(more, sizeof(more), "and %d more", st->wifi_n - WIFI_SHOWN);
        GdiTextT(x + 16, ny, more, UI_TEXT2);
        ny += 24;
    }
    if (st->wifi_note[0]) { GdiTextT(x, ny, st->wifi_note, GDI_C(0xE0, 0x60, 0x60)); ny += 24; }
    return ny;
}

static void wifi_choose(Settings *st, int i)
{
    if (i != st->wifi_sel) {
        memset(st->wifi_key, 0, sizeof(st->wifi_key));
        memset(st->wifi_user, 0, sizeof(st->wifi_user));
        st->wifi_field = 0;
    }
    st->wifi_sel = i;
    st->wifi_note[0] = '\0';
}

static void wifi_mouse(Settings *st, int x, int y, int w, int mx, int my)
{
    if (!st->wifi_have) return;
    if (UiHit(r_wifi_refresh(x, y, w), mx, my)) { wifi_scan(st); return; }
    bool connected = st->wifi_info.connected;
    if (connected && UiHit(r_wifi_disconnect(x, y, w), mx, my)) { wifi_disconnect(st); return; }
    if (st->wifi_sel >= 0 && UiHit(r_wifi_connect(st, x, y, w), mx, my)) { wifi_connect(st); return; }
    if (st->wifi_sel >= 0 && UiHit(r_wifi_key(st, x, y, w), mx, my)) { st->wifi_field = 1; return; }
    if (wifi_sel_enterprise(st) && UiHit(r_wifi_user(st, x, y, w), mx, my)) { st->wifi_field = 0; return; }
    int n = st->wifi_n < WIFI_SHOWN ? st->wifi_n : WIFI_SHOWN;
    for (int i = 0; i < n; i++)
        if (UiHit(RECT(x, wifi_row_y(st, y, i), w, WIFI_ROW_H - 8), mx, my)) { wifi_choose(st, i == st->wifi_sel ? -1 : i); return; }
}

/* Up and Down choose a network, typing goes to its passphrase (on an
 * Enterprise network to the user name, then after Tab to the password),
 * Enter connects, F5 scans again, Esc lets go (then Up and Down move between
 * pages again); false: not the page's key */
static bool wifi_key(Settings *st, const KeyEvent *k)
{
    int n = st->wifi_n < WIFI_SHOWN ? st->wifi_n : WIFI_SHOWN;
    if (k->extended && k->scancode == KEY_DOWN && n) { wifi_choose(st, st->wifi_sel + 1 < n ? st->wifi_sel + 1 : n - 1); return true; }
    if (k->extended && k->scancode == KEY_UP && st->wifi_sel >= 0) { wifi_choose(st, st->wifi_sel > 0 ? st->wifi_sel - 1 : 0); return true; }
    if (k->scancode == 0x3F && !k->extended) { wifi_scan(st); return true; }   /* (F5) */
    if (st->wifi_sel < 0) return false;
    if (k->scancode == KEY_ESC) { wifi_choose(st, -1); return true; }
    if (k->scancode == KEY_ENTER && !k->extended) { wifi_connect(st); return true; }
    bool ent = wifi_sel_enterprise(st);
    if (ent && k->scancode == KEY_TAB) { st->wifi_field = !st->wifi_field; return true; }
    char *f = ent && st->wifi_field == 0 ? st->wifi_user : st->wifi_key;
    size_t cap = ent && st->wifi_field == 0 ? sizeof(st->wifi_user) : sizeof(st->wifi_key);
    size_t kl = strlen(f);
    if (k->ch == '\b') { if (kl) f[kl - 1] = '\0'; return true; }
    if (!k->ctrl && !k->alt && k->ch >= ' ' && k->ch < 0x7F && kl < cap - 1) {
        f[kl] = k->ch;
        f[kl + 1] = '\0';
        return true;
    }
    return false;
}

static void current_locale(char *out, int cap);

/* Each page's on_tick part: true when what it shows changed (a repaint) */
static bool tick_time_language(Settings *st)                  /* intl.exe has written the choice */
{
    char cur[32];
    if (!PageEvery(&st->looked, 50)) return false;
    current_locale(cur, sizeof(cur));
    int tz = SysZoneCurrent(), kbd = SysKeyboardCurrent();
    if (!strcmp(cur, st->locale) && tz == st->tz && kbd == st->kbd) return false;
    strcpy(st->locale, cur);
    st->tz = tz;
    st->kbd = kbd;
    return true;
}

static bool tick_pictures(Settings *st) { (void)st; return PicturesTick(); }   /* pictures added */

static UINT32 prn_sig(void);
static bool tick_printers(Settings *st)                      /* added, named, removed... */
{
    return PageEvery(&st->looked, 50) && prn_sig() != st->prn_sig;
}

static bool tick_sound(Settings *st)                          /* a device plugged in or out */
{
    SoundDevs d;
    sound_devs(&d);
    return sound_sig(&d) != st->sound_sig;
}

static bool tick_wifi(Settings *st)                           /* the first scan; the adapter's state */
{
    if (!PageEvery(&st->looked, 50)) return false;
    st->wifi_have = SysWlan(&st->wifi_info);
    if (!st->wifi_scanned && !st->wifi_job && st->wifi_have) { wifi_scan(st); return st->wifi_job != 0; }
    const NovaWlanIf *info = &st->wifi_info;
    UINT32 sig = !st->wifi_have ? 0 : 1u ^ (info->connected ? 2u : 0) ^ (info->bss.quality << 2) ^ ((UINT32)(UINT8)info->bss.ssid[0] << 9);
    if (sig == st->sig) return false;
    st->sig = sig;
    return true;
}

static bool tick_network(Settings *st)                        /* the connection's state */
{
    NovaAdapter ns;
    if (!PageEvery(&st->looked, 50)) return false;
    SysAdapter(&ns);
    ns.dhcp6_valid = (ns.dhcp6_valid - ns.dhcp6_age) / 60;     /* (its minutes, not its seconds) */
    ns.dhcp6_age = 0;
    memset(ns.ip6_valid, 0, sizeof(ns.ip6_valid));
    memset(ns.ip6_pref, 0, sizeof(ns.ip6_pref));
    UINT32 sig = PageHash(0, &ns, sizeof(ns));
    if (sig == st->sig) return false;
    st->sig = sig;
    return true;
}

static bool tick_display(Settings *st)                        /* a monitor plugged in or out, a mode changed */
{
    int mon = chosen(st);
    SysMonitor m = mon_at(mon);
    int mw, mh;
    SysHeadMode(mon, -1, &mw, &mh);
    UINT32 sig = (UINT32)SysMonitors() ^ (UINT32)mw << 4 ^ (UINT32)mh << 17 ^ (UINT32)m.scale << 28 ^ (UINT32)m.dpi << 20 ^
                 (UINT32)(m.x * 31 + m.y) << 8;
    if (sig == st->sig) return false;
    st->sig = sig;
    return true;
}

/* System (its uptime and memory) each second; Storage every five */
static bool tick_live(Settings *st, UINT32 every)
{
    UINT32 now = (UINT32)(UiTicks() / 100 / every);
    if (now == st->live) return false;
    st->live = now;
    return true;
}
static bool tick_system(Settings *st)  { return tick_live(st, 1); }
static bool tick_storage(Settings *st) { return tick_live(st, 5); }

/* Personalization, in two tabs:
 *   Background: one card per wallpaper theme, the pictures in
 *     C:\Windows\Web\Wallpaper (choosing one draws it in the Aurora theme),
 *     and PNG pictures in the user's folders to add to them;
 *   Icons: the built-in icons and the icon sets in C:\Windows\Web\Icons,
 *     and folders of icons in the user's folders to add as sets.
 * The page scrolls with the wheel below its tabs; clicks go by st->hits. */
#define THEME_CARD_H 96
#define PIC_COLS     4             /* (at least; more on a wide window) */
#define ADD_ROW_H    44
#define SET_CARD_H   76
static const AppId g_preview_apps[] = { APP_EXPLORER, APP_TERMINAL, APP_SETTINGS, APP_FIREFOX, APP_PHOTOS, APP_NOTEPAD };

static void hit(Settings *st, GdiRect r, GdiRect c, PHitKind kind, int i, const char *path)
{
    if (st->nhits >= PHITS_MAX || !GdiInClip(r)) return;     /* (parts scrolled out of view are not clickable) */
    PHit *h = &st->hits[st->nhits++];
    h->r = RECT(r.x - c.x, r.y - c.y, r.w, r.h);
    h->kind = kind;
    h->i = i;
    snprintf(h->path, sizeof(h->path), "%s", path ? path : "");
}

/* A card's frame: the active one outlined in the accent colour */
static void card(GdiRect r, bool active)
{
    GdiRoundRect(r, 8, UI_CARD, active ? UI_ACCENT : GDI_TRANSPARENT);
    if (active) GdiRoundRect(RECT(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 7, GDI_TRANSPARENT, UI_ACCENT);
}

/* "name ...... in Downloads  [Add]" */
static void add_row(Settings *st, GdiRect c, int x, int y, int w, const char *path, PHitKind kind)
{
    GdiRoundRect(RECT(x, y, w, ADD_ROW_H - 6), 6, UI_CARD, GDI_TRANSPARENT);
    const char *name = UiFileName(path);
    PicPath where;
    snprintf(where, sizeof(where), "%.*s", (int)(name - path) - 1, path);
    GdiTextT(x + 16, y + 11, name, UI_TEXT);
    GdiRect b = RECT(x + w - 8 - 80, y + 4, 80, ADD_ROW_H - 14);
    int ww = GdiTextW(where);
    if (x + 16 + GdiTextW(name) + 24 < b.x - 16 - ww) GdiTextT(b.x - 16 - ww, y + 11, where, UI_TEXT2);
    UiButton(b, "Add", true);
    hit(st, b, c, kind, 0, path);
}

/* The theme, the wallpaper's picture and the icon set the desktop shows
 * (novashell.exe and the apps look for them in the registry) */
#define PERSONALIZE "Software\\NovaOS\\Personalization"
static void set_theme(int i)              { SysRegSetText(true, PERSONALIZE, "Theme", ThemeName(i)); }
static void set_icon_set(const char *dir) { SysRegSetText(true, PERSONALIZE, "IconSet", dir); }
static void set_picture(const char *path)                  /* (pictures are the Aurora theme's) */
{
    SysRegSetText(true, "Control Panel\\Desktop", "Wallpaper", path);
    set_theme(THEME_AURORA);
}
static int theme_now(void)
{
    char t[32];
    if (SysRegText(true, PERSONALIZE, "Theme", t, sizeof(t)))
        for (int i = 0; i < ThemeCount(); i++) if (!strcmp(ThemeName(i), t)) return i;
    return THEME_AURORA;
}
static void picture_now(PicPath p)
{
    if (!SysRegText(true, "Control Panel\\Desktop", "Wallpaper", p, UI_PATH_MAX) || !p[0])
        strcpy(p, "C:\\Windows\\Web\\Wallpaper\\Aurora-Sunrise.png");
}

/* A small picture of the desktop in theme @i */
static void theme_preview(int i, GdiRect r, const char *picture)
{
    if (i != THEME_AURORA || !UiDrawPicture(picture, r)) ThemeDraw(i, r);
    if (i == THEME_AURORA) GdiAlphaFill(r, THEME_PICTURE_TINT, THEME_PICTURE_SHADE);
    int dw = r.w / 2, dh = r.h / 10 > 4 ? r.h / 10 : 4;       /* a tiny dock */
    GdiRoundAlpha(RECT(r.x + (r.w - dw) / 2, r.y + r.h - dh - 4, dw, dh), dh / 2, GDI_C(0x1C, 0x1C, 0x20), 200);
}

static int background_tab(Settings *st, GdiRect c, int x, int y, int w)
{
    int top = y;
    GdiTextBold(x, y, "Theme", UI_TEXT);
    y += 26;
    int n = ThemeCount(), now = theme_now(), cw = (w - (n - 1) * 12) / n;
    PicPath cur;
    picture_now(cur);
    for (int i = 0; i < n; i++) {
        GdiRect r = RECT(x + i * (cw + 12), y, cw, THEME_CARD_H + 30);
        card(r, i == now);
        theme_preview(i, RECT(r.x + 6, r.y + 6, cw - 12, THEME_CARD_H - 12), cur);
        GdiTextT(r.x + 10, r.y + THEME_CARD_H + 2, ThemeName(i), UI_TEXT);
        hit(st, r, c, PH_THEME, i, NULL);
    }
    y += THEME_CARD_H + 30 + 22;

    GdiTextBold(x, y, "Picture", UI_TEXT);
    GdiTextT(x + 80, y, "The Aurora theme with your picture  -  C:\\Windows\\Web\\Wallpaper", UI_TEXT2);
    y += 26;
    const PicList *pics = Wallpapers();
    int np = pics->n;
    int cols = w / 180 > PIC_COLS ? w / 180 : PIC_COLS;
    int pw = (w - (cols - 1) * 12) / cols, ph = pw * 9 / 16;
    for (int i = 0; i < np; i++) {
        GdiRect r = RECT(x + (i % cols) * (pw + 12), y + (i / cols) * (ph + 42), pw, ph + 30);
        const char *path = pics->path[i];
        bool active = now == THEME_AURORA && !strcmp(path, cur);
        card(r, active);
        GdiRect t = RECT(r.x + 5, r.y + 5, pw - 10, ph - 6);
        if (!UiDrawPicture(path, t)) {
            GdiRoundRect(t, 4, UI_HOVER, GDI_TRANSPARENT);
            GdiTextCenter(t.x, t.y + t.h / 2 - 8, t.w, "...", UI_TEXT2);
        }
        char label[48];
        snprintf(label, sizeof(label), "%s", UiFileName(path));
        char *dot = strrchr(label, '.');
        if (dot) *dot = '\0';
        GdiTextT(r.x + 10, r.y + ph + 4, label, active ? UI_ACCENT : UI_TEXT);
        hit(st, r, c, PH_PICTURE, 0, path);
    }
    if (!np) {
        GdiTextT(x, y, "No pictures in C:\\Windows\\Web\\Wallpaper.", UI_TEXT2);
        y += 26;
    }
    y += ((np + cols - 1) / cols) * (ph + 42) + 10;

    GdiTextBold(x, y, "Add a picture", UI_TEXT);
    y += 26;
    const PicList *cand = WallpaperCandidates();
    int nc = cand->n;
    for (int i = 0; i < nc; i++, y += ADD_ROW_H) add_row(st, c, x, y, w, cand->path[i], PH_ADD_PICTURE);
    if (!nc) {
        GdiTextT(x, y, "Save a PNG picture in Downloads, Pictures, Documents or Desktop to add it here.", UI_TEXT2);
        y += 26;
    }
    return y - top;
}

static int icons_tab(Settings *st, GdiRect c, int x, int y, int w)
{
    int top = y;
    GdiTextBold(x, y, "Icon set", UI_TEXT);
    GdiTextT(x + 80, y, "Apps, folders and files  -  C:\\Windows\\Web\\Icons", UI_TEXT2);
    y += 26;
    const PicList *sets = IconSets();
    int ns = sets->n;
    char now[96];
    SysRegText(true, PERSONALIZE, "IconSet", now, sizeof(now));
    int napps = (int)(sizeof(g_preview_apps) / sizeof(g_preview_apps[0]));
    for (int i = -1; i < ns; i++, y += SET_CARD_H + 10) {
        const char *d = i < 0 ? NULL : sets->path[i], *name = d ? UiFileName(d) : "Built-in";
        bool active = d ? !strcmp(now, name) : !now[0];
        GdiRect r = RECT(x, y, w, SET_CARD_H);
        card(r, active);
        GdiTextBold(r.x + 16, r.y + 12, name, UI_TEXT);
        if (active) GdiTextT(r.x + 16, r.y + 36, "Active", UI_ACCENT);
        for (int k = 0; k < napps; k++)
            DrawSetIcon(d, g_preview_apps[k], r.x + 160 + k * 56, r.y + 14, 48);
        hit(st, r, c, PH_ICONSET, 0, d);
    }
    y += 12;
    GdiTextBold(x, y, "Add an icon set", UI_TEXT);
    y += 26;
    const PicList *cand = IconSetCandidates();
    int nc = cand->n;
    for (int i = 0; i < nc; i++, y += ADD_ROW_H) add_row(st, c, x, y, w, cand->path[i], PH_ADD_ICONSET);
    if (!nc) {
        GdiTextT(x, y, "Save a folder of icons (terminal.ico, folder.ico, this-pc.ico, ...) in Downloads,", UI_TEXT2);
        GdiTextT(x, y + 20, "Documents, Desktop or Pictures to add it here.  docs/design/brand lists the names.", UI_TEXT2);
        y += 46;
    }
    return y - top;
}

static int page_personalize(Settings *st, GdiRect c, int x, int y, int w)
{
    st->nhits = 0;
    static const char *const tabs[] = { "Background", "Icons" };
    for (int i = 0; i < 2; i++) {
        GdiRect r = RECT(x + i * 128, y, 120, CHIP_H);
        GdiRoundRect(r, 6, i == st->ptab ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(r.x, r.y + 8, r.w, tabs[i], i == st->ptab ? GDI_WHITE : UI_TEXT);
        hit(st, r, c, PH_TAB, i, NULL);
    }
    y += CHIP_H + 16;
    return y + (st->ptab ? icons_tab(st, c, x, y, w) : background_tab(st, c, x, y, w));
}

static void personalize_click(Settings *st, int x, int y)
{
    for (int i = 0; i < st->nhits; i++) {
        PHit *h = &st->hits[i];
        if (!UiHit(h->r, x, y)) continue;
        PicPath path;
        switch (h->kind) {
        case PH_TAB:         if (st->ptab != h->i) { st->ptab = h->i; UiScrollTo(&st->sb, 0); } break;
        case PH_THEME:       set_theme(h->i); break;
        case PH_PICTURE:     set_picture(h->path); break;
        case PH_ADD_PICTURE: if (WallpaperInstall(h->path, path, sizeof(path))) set_picture(path); break;
        case PH_ICONSET:     set_icon_set(h->path[0] ? UiFileName(h->path) : ""); break;
        case PH_ADD_ICONSET: if (IconSetInstall(h->path, path, sizeof(path))) set_icon_set(UiFileName(path)); break;
        default: break;                                  /* (Accounts' kinds) */
        }
        return;
    }
}

/* Time & language: the user's regional format (the user locale).  A
 * choice runs intl.exe, which writes HKCU\Control Panel\International
 * (LocaleName and the values beside it) from kernel32's locale data;
 * programs started afterwards format dates, times, numbers and money that
 * way.  "intl NAME" in the Terminal sets any of the Windows locales.
 * The time zone row's Change opens the first-boot setup's time zone page
 * (welcome.exe); tzutil /s NAME in the Terminal sets it too.  The keyboard
 * row's Change opens its keyboard layout page. */
#define WELCOME "C:\\Windows\\System32\\welcome.exe"
#define LOC_CHIP_W 184
#define TZ_ROW_DY  (26 + 50 + 34)
#define KBD_ROW_DY (TZ_ROW_DY + 52)
#define LOCALES_DY (KBD_ROW_DY + 54 + 26)
#define TZ_BTN_W   96
static GdiRect r_tz_change(int x, int y, int w) { return RECT(x + w - 8 - TZ_BTN_W, y + TZ_ROW_DY + 6, TZ_BTN_W, 32); }
static GdiRect r_kbd_change(int x, int y, int w) { return RECT(x + w - 8 - TZ_BTN_W, y + KBD_ROW_DY + 6, TZ_BTN_W, 32); }
static const struct { const char *name, *label; } g_formats[] = {
    { "en-US", "English (United States)" }, { "en-GB", "English (United Kingdom)" },
    { "de-DE", "German (Germany)" },        { "fr-FR", "French (France)" },
    { "es-ES", "Spanish (Spain)" },         { "it-IT", "Italian (Italy)" },
    { "nl-NL", "Dutch (Netherlands)" },     { "pt-BR", "Portuguese (Brazil)" },
    { "pl-PL", "Polish (Poland)" },         { "sv-SE", "Swedish (Sweden)" },
    { "ru-RU", "Russian (Russia)" },        { "tr-TR", "Turkish (Turkey)" },
    { "ja-JP", "Japanese (Japan)" },        { "zh-CN", "Chinese (China)" },
    { "ko-KR", "Korean (Korea)" },
};
#define N_FORMATS ((int)(sizeof(g_formats) / sizeof(g_formats[0])))

static void current_locale(char *out, int cap)
{
    if (!SysRegText(true, "Control Panel\\International", "LocaleName", out, cap) || !out[0]) strcpy(out, "en-US");
}

static int loc_cols(int w)
{
    int n = (w + CHIP_GAP) / (LOC_CHIP_W + CHIP_GAP);
    return n < 1 ? 1 : n;
}

static int page_time_language(int x, int y, int w)
{
    char cur[32], value[64];
    current_locale(cur, sizeof(cur));
    const char *label = cur;
    for (int i = 0; i < N_FORMATS; i++) if (!strcmp(g_formats[i].name, cur)) label = g_formats[i].label;
    if (label != cur) snprintf(value, sizeof(value), "%s  (%s)", label, cur);
    else snprintf(value, sizeof(value), "%s", cur);
    int top = y;
    GdiTextBold(x, y, "Region", UI_TEXT);              y += 26;
    row(x, y, w, "Regional format", value);            y += 50;
    GdiTextT(x, y, "Dates, times, numbers and currency in programs started from now on", UI_TEXT2);
    GdiRoundRect(RECT(x, top + TZ_ROW_DY, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, top + TZ_ROW_DY + 14, "Time zone", UI_TEXT);
    const char *zone = SysZoneName(SysZoneCurrent());
    GdiRect b = r_tz_change(x, top, w);
    GdiTextT(b.x - 16 - GdiTextW(zone), top + TZ_ROW_DY + 14, zone, UI_TEXT2);
    UiButton(b, "Change", false);
    GdiRoundRect(RECT(x, top + KBD_ROW_DY, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, top + KBD_ROW_DY + 14, "Keyboard", UI_TEXT);
    const char *layout = SysKeyboardName(SysKeyboardCurrent());
    b = r_kbd_change(x, top, w);
    GdiTextT(b.x - 16 - GdiTextW(layout), top + KBD_ROW_DY + 14, layout, UI_TEXT2);
    UiButton(b, "Change", false);

    GdiTextBold(x, top + LOCALES_DY - 26, "Choose a format", UI_TEXT);
    y = top + LOCALES_DY;
    int cols = loc_cols(w);
    for (int i = 0; i < N_FORMATS; i++) {
        int cx = x + (i % cols) * (LOC_CHIP_W + CHIP_GAP), cy = y + (i / cols) * (CHIP_H + CHIP_GAP);
        bool on = !strcmp(g_formats[i].name, cur);
        GdiRoundRect(RECT(cx, cy, LOC_CHIP_W, CHIP_H), 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(cx, cy + 8, LOC_CHIP_W, g_formats[i].label, on ? GDI_WHITE : UI_TEXT);
    }
    y += ((N_FORMATS + cols - 1) / cols) * (CHIP_H + CHIP_GAP) + 10;
    GdiTextT(x, y, "Other locales: intl NAME in the Terminal (intl /list shows them)", UI_TEXT2);
    return y + GDI_FONT_H;
}

static void set_locale(const char *name)
{
    if (!SysRun("C:\\Windows\\System32\\intl.exe", name)) UiLog("[SETTINGS] Cannot start intl.exe\n");
}

/* -----------------------------------------------------------------------
 * Accounts: Windows 11's Accounts page.  "Your info" (the account signed
 * in: its picture, type, password), then "Other users": each with
 * "Change account type" and "Remove", and "Add account" (Windows' "Create
 * a user for this PC": name, password twice, Standard user or
 * Administrator).  Only an administrator changes other accounts.  The forms take the keyboard: Tab between
 * the fields, Enter to go on, Esc to cancel.  Clicks go by st->hits.
 * ----------------------------------------------------------------------- */
enum { ACC_NONE, ACC_ADD, ACC_PASSWORD, ACC_PICTURE, ACC_TYPE, ACC_REMOVE };
#define ACC_ROW_H 60

static bool acc_me(SysAccount *a) { return SysAccountGet(SysAccountMe(), a); }

static const char *acc_type(const SysAccount *a) { return a->admin ? "Administrator" : "Standard user"; }

/* The account's picture (a PNG's thumbnail) or its initial in a circle */
static void acc_avatar(const SysAccount *a, int x, int y, int size)
{
    PicPath pic;
    if (SysAccountPicture(a->rid, pic, sizeof(pic)) && UiDrawPicture(pic, RECT(x, y, size, size))) return;
    GdiFillCircle(x + size / 2, y + size / 2, size / 2, UI_ACCENT_BG);
    char ini[2] = { a->name[0] >= 'a' && a->name[0] <= 'z' ? (char)(a->name[0] - 32) : a->name[0], 0 };
    if (size >= 48) GdiTextLarge(x + (size - GdiTextLargeW(ini)) / 2, y + (size - GDI_LARGE_H) / 2, ini, GDI_WHITE);
    else GdiTextCenter(x, y + (size - GDI_FONT_H) / 2, size, ini, GDI_WHITE);
}

static void acc_wipe(Settings *st)
{
    volatile char *p = &st->acc_text[0][0];
    for (size_t i = 0; i < sizeof(st->acc_text); i++) p[i] = 0;
}

static void acc_open(Settings *st, int form, UINT32 rid)
{
    acc_wipe(st);
    st->acc_form = form;
    st->acc_rid = rid;
    st->acc_focus = 0;
    st->acc_err[0] = 0;
    st->acc_note[0] = 0;
    SysAccount a;
    st->acc_admin = form == ACC_TYPE && SysAccountGet(rid, &a) && a.admin;
    if (form == ACC_PASSWORD && SysAccountGet(rid, &a) && !a.password) st->acc_focus = 1;   /* (no current one to type) */
}

static void acc_close(Settings *st, const char *note)
{
    acc_wipe(st);
    st->acc_form = ACC_NONE;
    st->acc_err[0] = 0;
    snprintf(st->acc_note, sizeof(st->acc_note), "%s", note ? note : "");
}

/* The form's text fields: their labels, and whether one is shown */
static const char *acc_label(const Settings *st, int f)
{
    if (st->acc_form == ACC_ADD) return f == 0 ? "User name" : f == 1 ? "Password" : "Confirm password";
    return f == 0 ? "Current password" : f == 1 ? "New password" : "Confirm new password";
}
static bool acc_field_shown(const Settings *st, int f)
{
    SysAccount a;
    if (st->acc_form == ACC_ADD) return true;
    if (st->acc_form != ACC_PASSWORD) return false;
    return f || (SysAccountGet(st->acc_rid, &a) && a.password);
}
static GdiRect acc_box(int x, int y, int w, int f) { return RECT(x + w - 16 - 260, y + 40 + f * 50 + 6, 260, 32); }

static void acc_status(UINT32 st, char *out, int cap, const char *name)
{
    const char *why = st == 0xC0000062u ? "That user name isn't allowed (1-20 characters, none of \" / \\ [ ] : ; | = , + * ? < > @)." :
                      st == 0xC0000063u ? "There is already an account with that name." :
                      st == 0xC0000069u ? "This is the last administrator: another account has to be one first." :
                      st == 0xC0000022u ? "That account is signed in: sign it out first." :
                      st == 0xC000006Au ? "The current password is incorrect." :
                      st == 0xC0000061u ? "Only an administrator can do that." :
                      st == 0xC000006Cu ? "The password is too long." : NULL;
    if (why) snprintf(out, (size_t)cap, "%s", why);
    else snprintf(out, (size_t)cap, "Couldn't change %s (status 0x%08X).", name, st);
}

static void acc_submit(Settings *st)
{
    char (*t)[SYS_PASSWORD_MAX + 1] = st->acc_text;
    SysAccount a;
    unsigned r;
    if (st->acc_form == ACC_ADD) {
        if (strcmp(t[1], t[2])) { strcpy(st->acc_err, "The passwords don't match."); st->acc_focus = 2; return; }
        r = SysAccountAdd(t[0], t[1], st->acc_admin);
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), t[0]); if (r != 0xC000006Cu) st->acc_focus = 0; return; }
        UiLog("[SETTINGS] Added account %s (%s)\n", t[0], st->acc_admin ? "administrator" : "standard user");
        char note[96];
        snprintf(note, sizeof(note), "%s can sign in now: Start, your account, %s.", t[0], t[0]);
        acc_close(st, note);
        return;
    }
    if (st->acc_form == ACC_PASSWORD) {
        if (!SysAccountGet(st->acc_rid, &a)) { acc_close(st, NULL); return; }
        if (strcmp(t[1], t[2])) { strcpy(st->acc_err, "The passwords don't match."); st->acc_focus = 2; return; }
        r = SysAccountPassword(a.rid, a.password ? t[0] : "", t[1]);
        if (r == 0xC000006Au) { st->acc_focus = 0; memset(t[0], 0, sizeof(t[0])); }
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), a.name); return; }
        UiLog("[SETTINGS] %s's password %s\n", a.name, t[1][0] ? "changed" : "removed");
        acc_close(st, t[1][0] ? "Your password was changed." : "Your password was removed.");
        return;
    }
    if (st->acc_form == ACC_TYPE) {
        if (!SysAccountGet(st->acc_rid, &a)) { acc_close(st, NULL); return; }
        r = SysAccountSetAdmin(&a, st->acc_admin);
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), a.name); return; }
        char note[96];
        snprintf(note, sizeof(note), "%s is now %s.", a.name, st->acc_admin ? "an administrator" : "a standard user");
        acc_close(st, note);
        return;
    }
    if (st->acc_form == ACC_REMOVE) {
        if (!SysAccountGet(st->acc_rid, &a)) { acc_close(st, NULL); return; }
        r = SysAccountRemove(a.rid);                            /* ("Delete account and data") */
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), a.name); return; }
        UiLog("[SETTINGS] Removed account %s\n", a.name);
        char note[96];
        snprintf(note, sizeof(note), "%s's account and files were removed.", a.name);
        acc_close(st, note);
    }
}

static void acc_buttons(Settings *st, GdiRect c, int x, int y, const char *ok)
{
    GdiRect b = RECT(x, y, GdiTextW(ok) + 40 > 100 ? GdiTextW(ok) + 40 : 100, 32);
    UiButton(b, ok, true);
    hit(st, b, c, AH_OK, 0, NULL);
    GdiRect k = RECT(b.x + b.w + 12, y, 100, 32);
    UiButton(k, "Cancel", false);
    hit(st, k, c, AH_CANCEL, 0, NULL);
    if (st->acc_err[0]) GdiTextT(x, y + 44, st->acc_err, GDI_C(0xE0, 0x60, 0x60));
}

static void acc_chips(Settings *st, GdiRect c, int x, int y)
{
    static const char *const kinds[2] = { "Standard user", "Administrator" };
    for (int i = 0; i < 2; i++) {
        GdiRect r = RECT(x + i * (NET_CHIP_W + CHIP_GAP), y, NET_CHIP_W, CHIP_H);
        bool on = st->acc_admin == (i == 1);
        GdiRoundRect(r, 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(r.x, r.y + 8, r.w, kinds[i], on ? GDI_WHITE : UI_TEXT);
        hit(st, r, c, AH_CHIP, i, NULL);
    }
}

static int acc_form(Settings *st, GdiRect c, int x, int y, int w)
{
    SysAccount a;
    bool known = SysAccountGet(st->acc_rid, &a);
    if (st->acc_form == ACC_ADD || st->acc_form == ACC_PASSWORD) {
        GdiTextBold(x, y, st->acc_form == ACC_ADD ? "Create a user for this PC" : "Change your password", UI_TEXT);
        for (int f = 0; f < 3; f++) {
            if (!acc_field_shown(st, f)) continue;
            int ry = y + 40 + f * 50;
            GdiRoundRect(RECT(x, ry, w, 44), 6, UI_CARD, GDI_TRANSPARENT);
            GdiTextT(x + 16, ry + 14, acc_label(st, f), UI_TEXT);
            GdiRect b = acc_box(x, y, w, f);
            GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
            GdiRoundBorderAlpha(b, 6, f == st->acc_focus ? UI_ACCENT : GDI_WHITE, f == st->acc_focus ? 200 : 30);
            int n = (int)strlen(st->acc_text[f]), tx = b.x + 10;
            if (f == 0 && st->acc_form == ACC_ADD) { GdiTextT(tx, b.y + (b.h - GDI_FONT_H) / 2, st->acc_text[f], UI_TEXT); tx += GdiTextW(st->acc_text[f]); }
            else { for (int i = 0; i < n && i < 28; i++) GdiFillCircle(b.x + 14 + i * 8, b.y + b.h / 2, 3, UI_TEXT); tx = b.x + 10 + (n < 28 ? n : 28) * 8; }
            if (f == st->acc_focus) GdiFillRect(RECT(tx + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
            hit(st, b, c, AH_FIELD, f, NULL);
        }
        int ey = y + 40 + 3 * 50 + 8;
        if (st->acc_form == ACC_ADD) {
            GdiTextBold(x, ey, "Account type", UI_TEXT);
            acc_chips(st, c, x, ey + 26);
            ey += 26 + CHIP_H + 16;
            GdiTextT(x, ey, "Leave the password blank to sign in without one.", UI_TEXT2);
        } else GdiTextT(x, ey, "Leave the new password blank to sign in without one.", UI_TEXT2);
        acc_buttons(st, c, x, ey + 30, st->acc_form == ACC_ADD ? "Create" : "Save");
        return ey + 30 + 32 + (st->acc_err[0] ? 12 + GDI_FONT_H : 0);
    }
    if (!known) {                                             /* (removed meanwhile) */
        st->acc_form = ACC_NONE;
        GdiTextT(x, y, "That account is no longer on this PC.", UI_TEXT2);
        return y + GDI_FONT_H;
    }
    if (st->acc_form == ACC_TYPE) {
        char t[64];
        snprintf(t, sizeof(t), "Change account type: %s", a.full[0] ? a.full : a.name);
        GdiTextBold(x, y, t, UI_TEXT);
        acc_chips(st, c, x, y + 32);
        GdiTextT(x, y + 32 + CHIP_H + 16, "An administrator can change settings, install programs and manage other accounts.", UI_TEXT2);
        acc_buttons(st, c, x, y + 32 + CHIP_H + 48, "OK");
        return y + 32 + CHIP_H + 48 + 32 + (st->acc_err[0] ? 12 + GDI_FONT_H : 0);
    }
    if (st->acc_form == ACC_REMOVE) {
        char t[64], l[160];
        snprintf(t, sizeof(t), "Delete account and data? (%s)", a.name);
        GdiTextBold(x, y, t, UI_TEXT);
        snprintf(l, sizeof(l), "Deleting %s's account removes their files from this PC: %s.", a.name, a.profile[0] ? a.profile : "C:\\Users\\...");
        GdiTextT(x, y + 32, l, UI_TEXT2);
        GdiTextT(x, y + 56, "Back up anything you want to keep before you delete it.", UI_TEXT2);
        acc_buttons(st, c, x, y + 92, "Delete account and data");
        return y + 92 + 32 + (st->acc_err[0] ? 12 + GDI_FONT_H : 0);
    }
    /* ACC_PICTURE: the pictures in C:\Windows\Web\Wallpaper, or none */
    GdiTextBold(x, y, "Choose your picture", UI_TEXT);
    GdiTextT(x, y + 22, "PNG pictures in C:\\Windows\\Web\\Wallpaper (add more in Personalization)", UI_TEXT2);
    y += 52;
    int sz = 88, cols = (w + 12) / (sz + 12);
    if (cols < 1) cols = 1;
    GdiRect none = RECT(x, y, sz, sz);
    GdiRoundRect(none, 8, UI_CARD, GDI_TRANSPARENT);
    SysAccount plain = a;
    PicPath pic;
    if (!SysAccountPicture(a.rid, pic, sizeof(pic))) pic[0] = 0;
    GdiFillCircle(x + sz / 2, y + sz / 2 - 6, 26, UI_ACCENT_BG);
    char ini[2] = { plain.name[0] >= 'a' && plain.name[0] <= 'z' ? (char)(plain.name[0] - 32) : plain.name[0], 0 };
    GdiTextCenter(x, y + sz / 2 - 14, sz, ini, GDI_WHITE);
    GdiTextCenter(x, y + sz - 20, sz, "None", UI_TEXT2);
    if (!pic[0]) GdiRoundBorderAlpha(none, 8, UI_ACCENT, 255);
    hit(st, none, c, AH_PIC_NONE, 0, NULL);
    const PicList *pics = Wallpapers();
    int np = pics->n < 24 ? pics->n : 24;
    for (int i = 0; i < np; i++) {
        int k = i + 1;
        GdiRect r = RECT(x + (k % cols) * (sz + 12), y + (k / cols) * (sz + 12), sz, sz);
        const char *path = pics->path[i];
        if (!UiDrawPicture(path, r)) GdiRoundRect(r, 8, UI_HOVER, GDI_TRANSPARENT);
        if (pic[0] && !strcmp(path, pic)) GdiRoundBorderAlpha(r, 8, UI_ACCENT, 255);
        hit(st, r, c, AH_PIC, 0, path);
    }
    int ey = y + ((np + 1 + cols - 1) / cols) * (sz + 12) + 8;
    GdiRect k = RECT(x, ey, 100, 32);
    UiButton(k, "Cancel", false);
    hit(st, k, c, AH_CANCEL, 0, NULL);
    return ey + 32;
}

static int page_accounts(Settings *st, GdiRect c, int x, int y, int w)
{
    st->nhits = 0;
    if (st->acc_form) return acc_form(st, c, x, y, w);
    SysAccount me;
    if (!acc_me(&me)) {
        GdiTextT(x, y, "The account signed in could not be read; sign out and in again.", UI_TEXT2);
        return y + GDI_FONT_H;
    }
    bool admin = SysIsAdmin();

    /* Your info */
    GdiRoundRect(RECT(x, y, w, 104), 8, UI_CARD, GDI_TRANSPARENT);
    acc_avatar(&me, x + 20, y + 20, 64);
    GdiTextLarge(x + 104, y + 20, me.full[0] ? me.full : me.name, UI_TEXT);
    char sub[96];
    snprintf(sub, sizeof(sub), "Local account  -  %s  -  %s", acc_type(&me), me.password ? "Password set" : "No password");
    GdiTextT(x + 104, y + 58, sub, UI_TEXT2);
    GdiRect bp = RECT(x + w - 16 - 150, y + 16, 150, 32), bi = RECT(x + w - 16 - 150, y + 56, 150, 32);
    UiButton(bp, me.password ? "Change password" : "Add a password", false);
    hit(st, bp, c, AH_PASSWORD, (int)me.rid, NULL);
    UiButton(bi, "Change picture", false);
    hit(st, bi, c, AH_PICTURE, (int)me.rid, NULL);
    y += 104 + 14;
    if (st->acc_note[0]) { GdiTextT(x, y, st->acc_note, UI_ACCENT); y += 24; }

    /* Other users */
    GdiTextBold(x, y, "Other users", UI_TEXT);
    y += 26;
    GdiRoundRect(RECT(x, y, w, 52), 6, UI_CARD, GDI_TRANSPARENT);
    GdiTextT(x + 16, y + 17, "Add other user", UI_TEXT);
    if (admin) {
        GdiRect b = RECT(x + w - 16 - 130, y + 10, 130, 32);
        UiButton(b, "Add account", true);
        hit(st, b, c, AH_ADD, 0, NULL);
    } else GdiTextT(x + w - 16 - GdiTextW("An administrator adds accounts"), y + 17, "An administrator adds accounts", UI_TEXT3);
    y += 58;
    static SysAccount all[SYS_ACCOUNTS_MAX];
    int n = SysAccounts(all), shown = 0;
    for (int i = 0; i < n; i++) {
        const SysAccount *a = &all[i];
        if (a->rid == me.rid) continue;
        shown++;
        GdiRoundRect(RECT(x, y, w, ACC_ROW_H - 6), 6, UI_CARD, GDI_TRANSPARENT);
        acc_avatar(a, x + 14, y + 9, 36);
        GdiTextT(x + 62, y + 8, a->full[0] ? a->full : a->name, UI_TEXT);
        snprintf(sub, sizeof(sub), "%s%s%s", acc_type(a), a->disabled ? "  -  Disabled" : "",
                  SysAccountSignedIn(a->rid) ? "  -  Signed in" : "");
        GdiTextT(x + 62, y + 28, sub, UI_TEXT2);
        if (admin) {
            GdiRect rm = RECT(x + w - 16 - 90, y + 11, 90, 32), ty = RECT(rm.x - 12 - 190, y + 11, 190, 32);
            UiButton(ty, "Change account type", false);
            hit(st, ty, c, AH_TYPE, (int)a->rid, NULL);
            UiButton(rm, "Remove", false);
            hit(st, rm, c, AH_REMOVE, (int)a->rid, NULL);
        }
        y += ACC_ROW_H;
    }
    if (!shown) { GdiTextT(x, y + 4, "No other accounts on this PC yet.", UI_TEXT2); y += 4 + GDI_FONT_H; }
    return y;
}

static void accounts_click(Settings *st, int x, int y)
{
    for (int i = st->nhits - 1; i >= 0; i--) {
        PHit *h = &st->hits[i];
        if (!UiHit(h->r, x, y)) continue;
        switch (h->kind) {
        case AH_ADD:      acc_open(st, ACC_ADD, 0); break;
        case AH_PASSWORD: acc_open(st, ACC_PASSWORD, (UINT32)h->i); break;
        case AH_PICTURE:  acc_open(st, ACC_PICTURE, (UINT32)h->i); break;
        case AH_TYPE:     acc_open(st, ACC_TYPE, (UINT32)h->i); break;
        case AH_REMOVE:   acc_open(st, ACC_REMOVE, (UINT32)h->i); break;
        case AH_FIELD:    st->acc_focus = h->i; break;
        case AH_CHIP:     st->acc_admin = h->i == 1; break;
        case AH_OK:       acc_submit(st); break;
        case AH_CANCEL:   acc_close(st, NULL); break;
        case AH_PIC_NONE: case AH_PIC: {
            bool none = h->kind == AH_PIC_NONE;
            if (SysAccountSetPicture(st->acc_rid, none ? "" : h->path)) { acc_close(st, "Your picture could not be changed."); break; }
            if (!none) UiLog("[SETTINGS] Account picture %s\n", h->path);
            acc_close(st, none ? "Your picture was removed." : "Your picture was changed.");
            break; }
        default: break;
        }
        return;
    }
}

static void accounts_key(Settings *st, const KeyEvent *k)
{
    if (k->scancode == KEY_ESC) { acc_close(st, NULL); return; }
    if (k->scancode == KEY_ENTER && !k->extended) { acc_submit(st); return; }
    if (st->acc_form != ACC_ADD && st->acc_form != ACC_PASSWORD) return;
    if (k->scancode == KEY_TAB || (k->extended && (k->scancode == KEY_UP || k->scancode == KEY_DOWN))) {
        int d = (k->scancode == KEY_UP || (k->scancode == KEY_TAB && k->shift)) ? -1 : 1, f = st->acc_focus;
        do f = (f + d + 3) % 3; while (!acc_field_shown(st, f));
        st->acc_focus = f;
        return;
    }
    char *t = st->acc_text[st->acc_focus];
    size_t n = strlen(t), cap = st->acc_form == ACC_ADD && st->acc_focus == 0 ? SYS_NAME_MAX : SYS_PASSWORD_MAX;
    if (k->ch == '\b') { if (n) t[n - 1] = '\0'; }
    else if (!k->ctrl && !k->alt && (UINT8)k->ch >= 0x20 && (UINT8)k->ch < 0x7F && n < cap) { t[n] = k->ch; t[n + 1] = '\0'; }
    st->acc_err[0] = 0;
}

/* Printers: the printers (the keys under HKLM\SYSTEM\CurrentControlSet\
 * Control\Print\Printers, which winspool.drv and the Print Spooler keep),
 * the default (HKCU ...\Windows NT\CurrentVersion\Windows "Device"), and
 * a network printer added by its address: its key, on an IPP port with
 * the Microsoft IPP Class Driver and "Pending Setup", after which the
 * spooler asks the printer for its make and model, names it after them and
 * records where it is (userland/programs/spoolsv.c).  Layout shared by
 * set_paint + set_mouse. */
#define PRN_KEY    "SYSTEM\\CurrentControlSet\\Control\\Print\\Printers"
#define PRN_DEVICE "Software\\Microsoft\\Windows NT\\CurrentVersion\\Windows"
#define PRN_MAX    32
#define PRN_SHOWN  5                 /* (the rows that fit above the Add form) */
#define PRN_ROW_H  60
typedef struct { char name[128], port[160], location[96]; UINT32 status; bool pending; } Prn;
static Prn g_prn[PRN_MAX];

static int prn_list(Prn *p, int cap)
{
    int n = 0;
    memset(p, 0, (size_t)cap * sizeof(*p));
    for (int i = 0; n < cap; i++) {
        Prn *q = &p[n];
        if (!SysRegKey(false, PRN_KEY, i, q->name, sizeof(q->name))) break;
        char path[300];
        snprintf(path, sizeof(path), PRN_KEY "\\%s", q->name);
        SysRegText(false, path, "Port", q->port, sizeof(q->port));
        SysRegText(false, path, "Location", q->location, sizeof(q->location));
        unsigned v = 0;
        if (SysRegNumber(false, path, "Status", &v)) q->status = v;
        q->pending = SysRegNumber(false, path, "Pending Setup", &v) && v;
        n++;
    }
    return n;
}

/* The default printer's name (as winspool.drv picks it: "Device", else the first printer) */
static void prn_default(const Prn *p, int n, char *out, int cap)
{
    char dev[300];
    out[0] = '\0';
    if (SysRegText(true, PRN_DEVICE, "Device", dev, sizeof(dev))) {
        char *comma = strchr(dev, ',');
        if (comma) *comma = '\0';
        for (int i = 0; i < n; i++) if (!strcmp(p[i].name, dev)) { strncpy(out, dev, (size_t)cap - 1); out[cap - 1] = '\0'; return; }
    }
    if (n) { strncpy(out, p[0].name, (size_t)cap - 1); out[cap - 1] = '\0'; }
}

static UINT32 prn_sig(void)
{
    char def[128];
    int n = prn_list(g_prn, PRN_MAX);
    prn_default(g_prn, n, def, sizeof(def));
    return PageHash(PageHash(0, g_prn, sizeof(g_prn)), def, strlen(def));
}

static GdiRect r_prn_remove(int x, int y, int w, int i)  { return RECT(x + w - 16 - 96, y + i * PRN_ROW_H + 12, 96, 32); }
static GdiRect r_prn_default(int x, int y, int w, int i) { return RECT(x + w - 16 - 96 - 12 - 136, y + i * PRN_ROW_H + 12, 136, 32); }
static int prn_add_y(int y, int n) { return y + (n < 1 ? 1 : n > PRN_SHOWN ? PRN_SHOWN + 1 : n) * PRN_ROW_H + 8; }
static GdiRect r_prn_box(int x, int ay, int w) { return RECT(x, ay + 70, w - 112, 32); }
static GdiRect r_prn_add(int x, int ay, int w) { return RECT(x + w - 100, ay + 70, 100, 32); }

static int page_printers(Settings *st, int x, int y, int w)
{
    Prn *p = g_prn;
    st->prn_sig = prn_sig();
    int n = 0;
    while (n < PRN_MAX && p[n].name[0]) n++;
    char def[128];
    prn_default(p, n, def, sizeof(def));
    for (int i = 0; i < n && i < PRN_SHOWN; i++) {
        int ry = y + i * PRN_ROW_H;
        bool is_def = !strcmp(p[i].name, def);
        GdiRoundRect(RECT(x, ry, w, PRN_ROW_H - 8), 8, UI_CARD, GDI_TRANSPARENT);
        AppDrawGlyph(GL_PRINTER, x + 16, ry + 14, 24, UI_TEXT2);
        GdiTextBold(x + 52, ry + 8, p[i].name, UI_TEXT);
        char line[300];
        const char *state = p[i].pending ? "Setting up..." : (p[i].status & 0x80) ? "Offline" :
                            (p[i].status & 0x1) ? "Paused" : "Ready";
        /* "Default - Ready - where it is" (or its port when it says nowhere) */
        const char *where = p[i].location[0] ? p[i].location : strcmp(p[i].port, "PORTPROMPT:") ? p[i].port : "";
        snprintf(line, sizeof(line), "%s%s%s%s", is_def ? "Default  -  " : "", state, where[0] ? "  -  " : "", where);
        GdiTextT(x + 52, ry + 30, line, UI_TEXT2);
        if (!is_def) UiButton(r_prn_default(x, y, w, i), "Set as default", false);
        UiButton(r_prn_remove(x, y, w, i), "Remove", false);
    }
    if (!n) GdiTextT(x, y + 8, "No printers.", UI_TEXT2);
    if (n > PRN_SHOWN) {
        char more[64];
        snprintf(more, sizeof(more), "and %d more", n - PRN_SHOWN);
        GdiTextT(x + 16, y + PRN_SHOWN * PRN_ROW_H + 12, more, UI_TEXT2);
    }
    int ay = prn_add_y(y, n);
    GdiTextBold(x, ay, "Add a network printer", UI_TEXT);
    GdiTextT(x, ay + 24, "Its IP address or host name, or an ipp://, ipps:// or http:// address.", UI_TEXT2);
    GdiTextT(x, ay + 44, "Printers that support IPP Everywhere (Mopria) print without a driver.", UI_TEXT2);
    GdiRect b = r_prn_box(x, ay, w);
    GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
    GdiRoundBorderAlpha(b, 6, st->prn_focus ? UI_ACCENT : GDI_WHITE, st->prn_focus ? 200 : 30);
    if (st->prn_text[0] || st->prn_focus) GdiTextT(b.x + 10, b.y + (b.h - GDI_FONT_H) / 2, st->prn_text, UI_TEXT);
    else GdiTextT(b.x + 10, b.y + (b.h - GDI_FONT_H) / 2, "192.168.1.20", UI_TEXT2);
    if (st->prn_focus) GdiFillRect(RECT(b.x + 10 + GdiTextW(st->prn_text) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    UiButton(r_prn_add(x, ay, w), "Add", true);
    if (st->prn_err[0]) { GdiTextT(x, ay + 112, st->prn_err, GDI_C(0xE0, 0x60, 0x60)); return ay + 112 + GDI_FONT_H; }
    return ay + 102;
}

/* Add the printer whose address was typed */
static void prn_add(Settings *st)
{
    char *t = st->prn_text;
    while (*t == ' ') t++;
    size_t tl = strlen(t);
    while (tl && t[tl - 1] == ' ') t[--tl] = '\0';
    st->prn_err[0] = '\0';
    if (!*t) { strcpy(st->prn_err, "Type the printer's address."); return; }
    char url[200];
    const char *sep = strstr(t, "://");
    if (sep) {
        if (strncmp(t, "ipp://", 6) && strncmp(t, "ipps://", 7) && strncmp(t, "http://", 7) && strncmp(t, "https://", 8)) {
            strcpy(st->prn_err, "The address must start with ipp://, ipps://, http:// or https://.");
            return;
        }
        snprintf(url, sizeof(url), "%s", t);
    } else {
        snprintf(url, sizeof(url), strchr(t, '/') ? "ipp://%s" : "ipp://%s/ipp/print", t);
    }
    const char *host = strstr(url, "://") + 3;
    char h[96];
    int hn = 0;
    while (host[hn] && host[hn] != '/' && host[hn] != ':' && hn < 95) { h[hn] = host[hn]; hn++; }
    h[hn] = '\0';
    if (!hn) { strcpy(st->prn_err, "The address has no host name."); return; }
    for (const char *c = url; *c; c++)
        if (*c == '\\' || *c == ',' || *c == ' ' || *c < 0x20 || *c > 0x7E) {
            strcpy(st->prn_err, "The address cannot have spaces, commas or backslashes.");
            return;
        }
    Prn *p = g_prn;
    int n = prn_list(p, PRN_MAX);
    for (int i = 0; i < n; i++)
        if (!strcmp(p[i].port, url)) { strcpy(st->prn_err, "That printer is already added."); return; }
    char name[128], path[300];
    for (int k = 1; k < 10; k++) {
        if (k == 1) snprintf(name, sizeof(name), "Printer at %s", h);
        else snprintf(name, sizeof(name), "Printer at %s (%d)", h, k);
        snprintf(path, sizeof(path), PRN_KEY "\\%s", name);
        if (!SysRegHas(false, path)) break;
    }
    if (!SysRegSetText(false, path, "Name", name)) { strcpy(st->prn_err, "Only an administrator can add printers."); return; }
    SysRegSetText(false, path, "Port", url);
    SysRegSetText(false, path, "Printer Driver", "Microsoft IPP Class Driver");
    SysRegSetText(false, path, "Print Processor", "winprint");
    SysRegSetText(false, path, "Datatype", "RAW");
    SysRegSetText(false, path, "Description", "");
    SysRegSetText(false, path, "Location", "");
    SysRegSetNumber(false, path, "Attributes", 0x10);         /* PRINTER_ATTRIBUTE_NETWORK */
    SysRegSetNumber(false, path, "Priority", 1);
    SysRegSetNumber(false, path, "Pending Setup", 1);         /* (the spooler names it) */
    UiLog("[SETTINGS] Added printer \"%s\" on %s\n", name, url);
    st->prn_text[0] = '\0';
    st->prn_focus = false;
}

static void prn_mouse(Settings *st, int x, int y, int w, int mx, int my)
{
    Prn *p = g_prn;
    int n = prn_list(p, PRN_MAX);
    char def[128];
    prn_default(p, n, def, sizeof(def));
    int ay = prn_add_y(y, n);
    st->prn_err[0] = '\0';
    st->prn_focus = UiHit(r_prn_box(x, ay, w), mx, my);
    if (UiHit(r_prn_add(x, ay, w), mx, my)) { prn_add(st); return; }
    for (int i = 0; i < n && i < PRN_SHOWN; i++) {
        char path[300];
        snprintf(path, sizeof(path), PRN_KEY "\\%s", p[i].name);
        bool is_def = !strcmp(p[i].name, def);
        if (!is_def && UiHit(r_prn_default(x, y, w, i), mx, my)) {
            char dev[300];
            snprintf(dev, sizeof(dev), "%s,winspool,%s", p[i].name, p[i].port);
            SysRegSetText(true, PRN_DEVICE, "Device", dev);
            return;
        }
        if (UiHit(r_prn_remove(x, y, w, i), mx, my)) {
            if (!SysRegDeleteKey(false, path)) { strcpy(st->prn_err, "Only an administrator can remove printers."); return; }
            if (is_def) SysRegDelete(true, PRN_DEVICE, "Device");
            UiLog("[SETTINGS] Removed printer \"%s\"\n", p[i].name);
            return;
        }
    }
}

static void prn_key(Settings *st, const KeyEvent *k)
{
    if (k->scancode == KEY_ESC) { st->prn_focus = false; return; }
    if (k->scancode == KEY_ENTER && !k->extended) { prn_add(st); return; }
    size_t n = strlen(st->prn_text);
    if (k->ch == '\b') { if (n) st->prn_text[n - 1] = '\0'; }
    else if (!k->ctrl && !k->alt && k->ch > ' ' && k->ch < 0x7F && n < sizeof(st->prn_text) - 1) {
        st->prn_text[n] = k->ch;
        st->prn_text[n + 1] = '\0';
    }
}

static int page_about(int x, int y, int w)
{
    GdiTextLarge(x, y, "NovaOS", UI_TEXT);             y += 40;
    char ver[96];
    NovaSysInfo info;
    SysInfo(&info);
    snprintf(ver, sizeof(ver), "Version %s  -  a Windows-compatible OS research project", info.version);
    GdiTextT(x, y, ver, UI_TEXT2); y += 34;
    row(x, y, w, "Kernel", "Nova, NT-style syscalls (Win10 1903 ABI)"); y += 50;
    row(x, y, w, "Desktop", "Kernel GDI + window manager");            y += 50;
    row(x, y, w, "UI font", "Inter 4.1 (SIL OFL 1.1)");                 y += 50;
    row(x, y, w, "Monospace font", "Cascadia Mono (SIL OFL 1.1)");
    return y + 44;
}

/* -----------------------------------------------------------------------
 * The pages, and the frame that shows them
 * ----------------------------------------------------------------------- */

/* Mouse hooks get client coordinates (x, y) and the page's origin (px, py:
 * its content's top left, client-relative) and width; for a page with
 * .hits, y is where the pointer is, for the others where it is in the
 * unscrolled page, which the page's layout functions compute against */
typedef struct {
    Glyph glyph;
    int  (*paint)(Settings *st, GdiRect c, int x, int y, int w);   /* the content's bottom */
    void (*mouse)(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw);
    bool (*key)(Settings *st, const KeyEvent *k);                  /* (pressed keys) true: taken */
    bool (*tick)(Settings *st);
    bool hits;                       /* the page's clicks go by st->hits (recorded as drawn) */
} SetPage;

static int paint_system(Settings *st, GdiRect c, int x, int y, int w)
{
    (void)c;
    page_system(x, y, w);
    return page_recovery(st, x, y, w);
}
static int paint_display(Settings *st, GdiRect c, int x, int y, int w)  { (void)c; return page_display(st, x, y, w); }
static int paint_sound(Settings *st, GdiRect c, int x, int y, int w)    { (void)c; return page_sound(st, x, y, w); }
static int paint_storage(Settings *st, GdiRect c, int x, int y, int w)  { (void)c; (void)st; return page_storage(x, y, w); }
static int paint_network(Settings *st, GdiRect c, int x, int y, int w)  { (void)c; return page_network(st, x, y, w); }
static int paint_wifi(Settings *st, GdiRect c, int x, int y, int w)     { (void)c; return page_wifi(st, x, y, w); }
static int paint_time(Settings *st, GdiRect c, int x, int y, int w)     { (void)c; (void)st; return page_time_language(x, y, w); }
static int paint_firewall(Settings *st, GdiRect c, int x, int y, int w) { (void)c; (void)st; return FirewallPagePaint(x, y, w); }
static int paint_bluetooth(Settings *st, GdiRect c, int x, int y, int w) { (void)c; (void)st; return BluetoothPagePaint(x, y, w); }
static int paint_printers(Settings *st, GdiRect c, int x, int y, int w) { (void)c; return page_printers(st, x, y, w); }
static int paint_about(Settings *st, GdiRect c, int x, int y, int w)    { (void)c; (void)st; return page_about(x, y, w); }
static int paint_apps(Settings *st, GdiRect c, int x, int y, int w)     { (void)c; (void)st; return AppsPagePaint(x, y, w); }
static int paint_update(Settings *st, GdiRect c, int x, int y, int w)   { (void)c; (void)st; return UpdatePagePaint(x, y, w); }

static void mouse_system(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)c;
    if (msg == WM_MOUSE_DOWN) recovery_click(st, x, y, px, py, pw);
}

static void mouse_display(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    if (multi()) {
        /* the arrangement (layout matches page_display) */
        Arr a = arr_of(px, py + ARR_DY, pw);
        if (msg == WM_MOUSE_DOWN) {
            for (int i = SysMonitors() - 1; i >= 0; i--) {
                GdiRect r = arr_rect(&a, mon_rect(i));
                if (x < r.x || y < r.y || x >= r.x + r.w || y >= r.y + r.h) continue;
                st->mon = i;
                st->drag = i > 0;                   /* the main display stays at (0, 0) */
                st->moved = false;
                st->drag_dx = x - r.x; st->drag_dy = y - r.y;
                st->drag_x = r.x + c.x; st->drag_y = r.y + c.y;
                return;
            }
        } else if (msg == WM_MOUSE_MOVE && st->drag) {
            st->drag_x = x - st->drag_dx + c.x;
            st->drag_y = y - st->drag_dy + c.y;
            st->moved = true;
            return;
        } else if (msg == WM_MOUSE_UP && st->drag) {
            st->drag = false;
            if (!st->moved) return;                 /* a click: just chose it */
            int mx = (x - st->drag_dx - a.ox) * a.den / a.num, my = (y - st->drag_dy - a.oy) * a.den / a.num;
            snap_place(st->mon, &mx, &my);
            GdiRect m = mon_rect(st->mon);
            if (mx != m.x || my != m.y) SysSetHeadPlace(st->mon, mx, my);
            return;
        }
    }
    if (msg != WM_MOUSE_DOWN) return;
    /* resolution chips, then the DPI chips (layout matches page_display) */
    int cols = chip_cols(pw);
    int mon0 = chosen(st), dy = py + dpi_chips_dy(mon0, pw);
    if (mon_at(mon0).scale >= 2 && y >= dy && y < dy + CHIP_H && x >= px &&
        (x - px) % (CHIP_W + CHIP_GAP) < CHIP_W && (x - px) / (CHIP_W + CHIP_GAP) < 2) {
        SysSetHeadDpi(mon0, (x - px) / (CHIP_W + CHIP_GAP) ? 192 : 96);
        return;
    }
    int my = py + modes_dy();
    if (x < px || y < my) return;
    int col = (x - px) / (CHIP_W + CHIP_GAP), r = (y - my) / (CHIP_H + CHIP_GAP);
    if (col >= cols || (x - px) % (CHIP_W + CHIP_GAP) >= CHIP_W || (y - my) % (CHIP_H + CHIP_GAP) >= CHIP_H) return;
    int mon = chosen(st), i = r * cols + col;
    const Modes *m = head_modes(mon);
    if (i < m->n) SysSetHeadMode(mon, m->w[i], m->h[i]);
}

static void mouse_sound(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)st; (void)c;
    if (msg == WM_MOUSE_DOWN) sound_click(x - px, y - py, pw);   /* device rows (layout matches page_sound) */
}

static void mouse_personalize(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)c; (void)px; (void)py; (void)pw;
    if (msg == WM_MOUSE_DOWN) personalize_click(st, x, y);
}

static void mouse_network(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)c;
    if (msg == WM_MOUSE_DOWN) net_mouse(st, px, py, pw, x, y);
}

static void mouse_wifi(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)c;
    if (msg == WM_MOUSE_DOWN) wifi_mouse(st, px, py, pw, x, y);
}

static void mouse_accounts(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)c; (void)px; (void)py; (void)pw;
    if (msg == WM_MOUSE_DOWN) accounts_click(st, x, y);
}

static void mouse_time(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)st; (void)c;
    if (msg != WM_MOUSE_DOWN) return;
    /* the time zone's and keyboard's Change, format chips (layout matches page_time_language) */
    if (UiHit(r_tz_change(px, py, pw), x, y)) { SysRun(WELCOME, "/timezone"); return; }
    if (UiHit(r_kbd_change(px, py, pw), x, y)) { SysRun(WELCOME, "/keyboard"); return; }
    int cols = loc_cols(pw), ly = py + LOCALES_DY;
    if (x < px || y < ly) return;
    int col = (x - px) / (LOC_CHIP_W + CHIP_GAP), r = (y - ly) / (CHIP_H + CHIP_GAP), i = r * cols + col;
    if (col >= cols || (x - px) % (LOC_CHIP_W + CHIP_GAP) >= LOC_CHIP_W ||
        (y - ly) % (CHIP_H + CHIP_GAP) >= CHIP_H || i >= N_FORMATS) return;
    set_locale(g_formats[i].name);
}

static void mouse_printers(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)c;
    if (msg == WM_MOUSE_DOWN) prn_mouse(st, px, py, pw, x, y);
}

static void mouse_firewall(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)st; (void)c;
    if (msg == WM_MOUSE_DOWN) FirewallPageMouse(px, py, pw, x, y);
}

static bool tick_firewall(Settings *st) { (void)st; return FirewallPageTick(); }   /* a profile, rule or network changed */
static void mouse_update(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)st; (void)c;
    if (msg == WM_MOUSE_DOWN) UpdatePageMouse(px, py, pw, x, y);
}
static bool tick_update(Settings *st) { (void)st; return UpdatePageTick(); }   /* a check or download moved on */
static void mouse_apps(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)st; (void)c;
    if (msg == WM_MOUSE_DOWN) AppsPageMouse(px, py, pw, x, y);
}
static bool key_apps(Settings *st, const KeyEvent *k) { (void)st; return AppsPageKey(k); }
static bool tick_apps(Settings *st) { (void)st; return AppsPageTick(); }   /* an uninstall finished, packages changed */

static void mouse_bluetooth(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)st; (void)c;
    if (msg == WM_MOUSE_DOWN) BluetoothPageMouse(px, py, pw, x, y);
}
static bool key_bluetooth(Settings *st, const KeyEvent *k) { (void)st; return BluetoothPageKey(k); }
static bool tick_bluetooth(Settings *st) { (void)st; return BluetoothPageTick(); }   /* a search, pairing or connection */

static bool key_network(Settings *st, const KeyEvent *k)  { if (!st->net_edit) return false; net_key(st, k); return true; }
static bool key_accounts(Settings *st, const KeyEvent *k) { if (!st->acc_form) return false; accounts_key(st, k); return true; }
static bool key_printers(Settings *st, const KeyEvent *k) { if (!st->prn_focus) return false; prn_key(st, k); return true; }

/* (their names, ms-settings: names and search words: g_settings_pages) */
static const SetPage g_pages[SETTINGS_PAGES] = {
    [SETTINGS_SYSTEM] = { GL_PC, paint_system, mouse_system, NULL, tick_system, false },
    [SETTINGS_BLUETOOTH] = { GL_BLUETOOTH, paint_bluetooth, mouse_bluetooth, key_bluetooth, tick_bluetooth, false },
    [SETTINGS_DISPLAY] = { GL_WINDOWS, paint_display, mouse_display, NULL, tick_display, false },
    [SETTINGS_SOUND] = { GL_SPEAKER, paint_sound, mouse_sound, NULL, tick_sound, false },
    [SETTINGS_PERSONALIZE] = { GL_PICTURES, page_personalize, mouse_personalize, NULL, tick_pictures, true },
    [SETTINGS_APPS] = { GL_CODE, paint_apps, mouse_apps, key_apps, tick_apps, false },
    [SETTINGS_STORAGE] = { GL_FOLDER, paint_storage, NULL, NULL, tick_storage, false },
    [SETTINGS_NETWORK] = { GL_NETWORK, paint_network, mouse_network, key_network, tick_network, false },
    [SETTINGS_WIFI] = { GL_NETWORK, paint_wifi, mouse_wifi, wifi_key, tick_wifi, false },
    [SETTINGS_FIREWALL] = { GL_SHIELD, paint_firewall, mouse_firewall, NULL, tick_firewall, false },
    [SETTINGS_ACCOUNTS] = { GL_PERSON, page_accounts, mouse_accounts, key_accounts, tick_pictures, true },
    [SETTINGS_TIME_LANGUAGE] = { GL_GEAR, paint_time, mouse_time, NULL, tick_time_language, false },
    [SETTINGS_PRINTERS] = { GL_PRINTER, paint_printers, mouse_printers, key_printers, tick_printers, false },
    [SETTINGS_UPDATE] = { GL_DOWNLOADS, paint_update, mouse_update, NULL, tick_update, false },
    [SETTINGS_ABOUT] = { GL_NOVA, paint_about, NULL, NULL, NULL, false },
};
#define N_PAGES SETTINGS_PAGES

/* Case-insensitive: @needle (its first @n characters) in @hay */
static bool ci_has(const char *hay, const char *needle, size_t n)
{
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && (hay[i] | 0x20) == (needle[i] | 0x20)) i++;
        if (i == n) return true;
    }
    return !n;
}

/* Every word of @q is in the page's name or search words */
static bool page_matches(int page, const char *q)
{
    while (*q) {
        while (*q == ' ') q++;
        size_t n = 0;
        while (q[n] && q[n] != ' ') n++;
        if (n && !ci_has(g_settings_pages[page].name, q, n) && !ci_has(g_settings_pages[page].keys, q, n)) return false;
        q += n;
    }
    return true;
}

/* The pages the sidebar lists (those the search matches); how many */
static int nav_list(const Settings *st, int *vis)
{
    int n = 0;
    for (int i = 0; i < N_PAGES; i++) if (page_matches(i, st->query)) vis[n++] = i;
    return n;
}

/* The frame's parts, client-relative: the sidebar's width, the page's
 * origin and width, and the view its content scrolls in */
typedef struct { int side, px, py, pw; GdiRect view; bool slim; } Frame;

static Frame frame_of(GdiRect c)
{
    Frame f;
    f.slim = c.w < SLIM_BELOW;
    f.side = f.slim ? SIDE_SLIM : SIDE_W;
    f.px = f.side + 28;
    f.py = HEAD_H;
    f.pw = c.w - f.side - 56;
    if (f.pw < 160) f.pw = 160;                               /* (narrower: cut at the right, not squeezed) */
    f.view = RECT(f.side, HEAD_H - 8, c.w - f.side, c.h > HEAD_H - 8 ? c.h - (HEAD_H - 8) : 0);
    return f;
}

static int nav_top(const Frame *f) { return f->slim ? 12 : FIND_Y + FIND_H + 14; }

/* Go to @page: what the page had open (forms, typed text, a pending
 * Reset) is closed, the content scrolls to its top */
static void go(Settings *st, int page, bool log)
{
    if (page < 0 || page >= N_PAGES) return;
    if (page != st->page) {
        st->net_edit = false; st->net_err[0] = '\0';
        st->prn_focus = false; st->prn_err[0] = '\0';
        st->rec_ask = false; st->rec_note[0] = '\0';
        st->drag = false;
        st->wifi_scanned = false;                             /* (Wi-Fi scans again when it opens) */
        BluetoothPageReset();                                 /* (... and Bluetooth searches) */
        wifi_choose(st, -1);
        if (st->acc_form) acc_close(st, NULL);
        st->acc_note[0] = '\0';
        st->page = page;
        st->sig = 0;
        st->looked = 0;
        PicturesOpened();
        UiScrollSet(&st->sb, 0, st->sb.page);
        UiScrollTo(&st->sb, 0);
    }
    if (log) UiLog("[SETTINGS] Page: %s\n", g_settings_pages[page].name);
    if (log && page == SETTINGS_UPDATE) UpdatePageOpened();       /* (the first look checks) */
}

static void sidebar(Settings *st, GdiRect c, const Frame *f)
{
    GdiFillRect(RECT(c.x, c.y, f->side, c.h), UI_PANEL);
    GdiFillRect(RECT(c.x + f->side - 1, c.y, 1, c.h), UI_LINE);
    if (!f->slim) {
        GdiTextLarge(c.x + 20, c.y + 16, SETTINGS_TITLE, UI_TEXT);
        GdiRect b = RECT(c.x + 12, c.y + FIND_Y, f->side - 24, FIND_H);  /* the search box */
        GdiRoundRect(b, 6, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(b, 6, st->find ? UI_ACCENT : GDI_WHITE, st->find ? 200 : 30);
        AppDrawGlyph(GL_SEARCH, b.x + b.w - 26, b.y + 8, 16, UI_TEXT2);
        int ty = b.y + (b.h - GDI_FONT_H) / 2;
        if (st->query[0] || st->find) GdiTextT(b.x + 10, ty, st->query, UI_TEXT);
        else GdiTextT(b.x + 10, ty, "Find a setting", UI_TEXT3);
        if (st->find) GdiFillRect(RECT(b.x + 10 + GdiTextW(st->query) + 1, b.y + 7, 2, b.h - 14), UI_ACCENT);
    }
    int vis[N_PAGES], n = nav_list(st, vis), top = nav_top(f);
    UiScrollSet(&st->nb, n * ITEM_H + 8, c.h - top);
    GdiRect old = GdiClipRect(), list = RECT(c.x, c.y + top, f->side - 1, c.h - top);
    if (GdiInClip(list)) {
        GdiSetClip(list);
        for (int i = 0; i < n; i++) {
            int p = vis[i], y = c.y + top + i * ITEM_H - st->nb.pos;
            bool on = p == st->page;
            if (on) {
                GdiRoundRect(RECT(c.x + 8, y, f->side - 16, ITEM_H - 4), 4, UI_HOVER, GDI_TRANSPARENT);
                GdiRoundRect(RECT(c.x + 8, y + 9, 3, 14), 1, UI_ACCENT, GDI_TRANSPARENT);
            }
            AppDrawGlyph(g_pages[p].glyph, f->slim ? c.x + (f->side - 16) / 2 : c.x + 22, y + 8, 16, on ? UI_TEXT : UI_TEXT2);
            if (!f->slim) GdiTextT(c.x + 48, y + 8, g_settings_pages[p].name, on ? UI_TEXT : UI_TEXT2);
        }
        if (!n) GdiTextT(c.x + 20, c.y + top + 8, "No results", UI_TEXT3);
        GdiSetClip(old);
    }
    UiScrollDraw(&st->nb, RECT(f->side - 1 - UI_SB_W, top, UI_SB_W, c.h - top), c);
}

static void set_paint(WND *w)
{
    Settings *st = w->user;
    GdiRect c = WmClientRect(w);
    Frame f = frame_of(c);
    if (st->page < 0 || st->page >= N_PAGES) st->page = SETTINGS_SYSTEM;
    const SetPage *pg = &g_pages[st->page];

    sidebar(st, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, g_settings_pages[st->page].name, UI_TEXT);

    /* the content, clipped to its view and scrolled (the scroll range is
     * the height it had when last drawn) */
    GdiRect old = GdiClipRect(), view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    UiScrollSet(&st->sb, st->sb.max, f.view.h);
    int pos = st->sb.pos, top = c.y + f.py - pos, bottom = top;
    if (GdiInClip(view)) {
        GdiSetClip(view);
        bottom = pg->paint(st, c, c.x + f.px, top, f.pw);
        GdiSetClip(old);
    }
    int height = (f.py - f.view.y) + bottom - top + 24;       /* (from the view's top; a margin below) */
    UiScrollSet(&st->sb, height > 0 ? height : 0, f.view.h);
    if (st->sb.pos != pos) st->again = true;                 /* (it got shorter: drawn again in range) */
    UiScrollDraw(&st->sb, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h), c);
    if (st->check) { st->check_drawn = st->check; st->check_bottom = bottom - top; }
}

static void set_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Settings *st = w->user;
    if (st->check) return;
    GdiRect c = WmClientRect(w);
    Frame f = frame_of(c);
    if (UiScrollMouse(&st->sb, msg, x, y) || UiScrollMouse(&st->nb, msg, x, y)) return;
    const SetPage *pg = &g_pages[st->page];
    if (msg == WM_MOUSE_WHEEL) {
        UiScroll *s = x < f.side ? &st->nb : &st->sb;
        UiScrollTo(s, s->pos - WmWheelDelta() * 48);
        return;
    }
    if (x >= f.side || (msg != WM_MOUSE_DOWN && st->drag)) {
        if (msg == WM_MOUSE_DOWN) {
            st->find = false;
            if (y < f.view.y) return;                         /* (the title, and parts scrolled under it) */
        }
        if (pg->mouse) pg->mouse(st, c, msg, x, pg->hits ? y : y + st->sb.pos, f.px, f.py, f.pw);
        return;
    }
    if (msg != WM_MOUSE_DOWN) return;
    if (!f.slim && UiHit(RECT(12, FIND_Y, f.side - 24, FIND_H), x, y)) { st->find = true; return; }
    st->find = false;
    int vis[N_PAGES], n = nav_list(st, vis), top = nav_top(&f);
    int i = (y - top + st->nb.pos) / ITEM_H;
    if (y < top || i < 0 || i >= n) return;
    st->query[0] = '\0';
    go(st, vis[i], true);
}

/* The search box has the keyboard: typing filters the pages, Up and Down
 * go through the ones found, Enter opens the first one (or the one shown),
 * Esc clears it */
static void find_key(Settings *st, const KeyEvent *k)
{
    int vis[N_PAGES], n = nav_list(st, vis), at = -1;
    for (int i = 0; i < n; i++) if (vis[i] == st->page) at = i;
    size_t len = strlen(st->query);
    if (k->scancode == KEY_ESC || k->scancode == KEY_TAB) { st->query[0] = '\0'; st->find = false; return; }
    if (k->scancode == KEY_ENTER && !k->extended) {
        if (n) go(st, vis[at >= 0 ? at : 0], true);
        st->query[0] = '\0';
        st->find = false;
        return;
    }
    if (k->extended && (k->scancode == KEY_UP || k->scancode == KEY_DOWN)) {
        if (!n) return;
        int to = k->scancode == KEY_UP ? (at > 0 ? at - 1 : 0) : (at + 1 < n ? at + 1 : n - 1);
        go(st, vis[to], true);
        return;
    }
    if (k->ch == '\b') { if (len) st->query[len - 1] = '\0'; }
    else if (!k->ctrl && !k->alt && k->ch >= ' ' && k->ch < 0x7F && len < sizeof(st->query) - 1) {
        st->query[len] = k->ch;
        st->query[len + 1] = '\0';
    } else return;
    UiScrollTo(&st->nb, 0);
}

static void set_key(WND *w, const KeyEvent *k)
{
    Settings *st = w->user;
    if (!k->pressed || st->check) return;
    if (st->find) { find_key(st, k); return; }
    Frame f = frame_of(WmClientRect(w));
    if (k->ctrl && !k->alt && !k->extended && k->scancode == 0x21 && !f.slim) { st->find = true; return; }   /* Ctrl+F */
    const SetPage *pg = &g_pages[st->page];
    if (pg->key && pg->key(st, k)) return;
    if (!k->extended) return;
    switch (k->scancode) {
    case KEY_UP:   go(st, st->page > 0 ? st->page - 1 : 0, true); break;
    case KEY_DOWN: go(st, st->page < N_PAGES - 1 ? st->page + 1 : N_PAGES - 1, true); break;
    case KEY_PGUP: UiScrollTo(&st->sb, st->sb.pos - st->sb.page + 48); break;
    case KEY_PGDN: UiScrollTo(&st->sb, st->sb.pos + st->sb.page - 48); break;
    case KEY_HOME: UiScrollTo(&st->sb, 0); break;
    case KEY_END:  UiScrollTo(&st->sb, st->sb.max); break;
    }
}

static bool check_step(WND *w, Settings *st);

static bool set_tick(WND *w)
{
    Settings *st = w->user;
    if (!st) return false;
    bool moved = UiScrollTick(&st->sb) || st->again;
    st->again = false;
    moved |= UiScrollTick(&st->nb);
    if (st->check) return check_step(w, st) || moved;
    if (st->wifi_job && wifi_poll(st)) return true;           /* (a Wi-Fi scan or connection finished, on any page) */
    const SetPage *pg = &g_pages[st->page];
    return (pg->tick && pg->tick(st)) || moved;
}

static void set_close(WND *w)
{
    Settings *st = w->user;
    if (!st) return;
    acc_wipe(st);                             /* (passwords typed) */
    memset(st->wifi_key, 0, sizeof(st->wifi_key));
    memset(st->wifi_user, 0, sizeof(st->wifi_user));
    if (!st->check) free(st);                 /* (/check's main reads what came of it) */
    w->user = NULL;
}

/* Show the page @what names ("display", "otherusers /add"), as the
 * command line or another start of Settings gives it */
static void open_page(Settings *st, const char *what)
{
    int page = SettingsPageByUri(what);
    if (page < 0) UiLog("[SETTINGS] No page \"%s\": opened System\n", what);
    go(st, page < 0 ? SETTINGS_SYSTEM : page, true);
    if (page == SETTINGS_ACCOUNTS && strstr(what, "/add") && SysIsAdmin()) acc_open(st, ACC_ADD, 0);   /* (Start's "Add an account") */
}

static void set_open(WND *w, const char *what)
{
    Settings *st = w->user;
    if (st && !st->check && what[0]) open_page(st, what);
}

/* -----------------------------------------------------------------------
 * novasettings /check: every page drawn at three window sizes (the
 * narrowest and shortest a window gets, with the slim sidebar; the
 * default; a wide one), at its top and scrolled to its end, through the
 * real on_paint, in a window of its own.  Each must draw something, and
 * its end must come into view; every page must be found by its
 * ms-settings: name and by searching for its name.  One step per tick; the
 * summary ends with "N passed, M failed".
 * ----------------------------------------------------------------------- */
static const struct { int w, h; } g_check_sizes[] = { { 400, 300 }, { 860, 580 }, { 1200, 720 } };
#define CHECK_SIZES ((int)(sizeof(g_check_sizes) / sizeof(g_check_sizes[0])))
#define CHECK_STEPS (CHECK_SIZES * N_PAGES * 2)

/* To where the program was started from, and the debug log (which the OS test reads) */
static void check_say(const char *line)
{
    printf("%s\n", line);
    UiLog("%s\n", line);
}

static void check_result(Settings *st, bool ok, const char *what, int step)
{
    if (ok) { st->check_pass++; return; }
    st->check_fail++;
    int s = (step - 1) / (N_PAGES * 2), p = (step - 1) / 2 % N_PAGES;
    char line[200];
    snprintf(line, sizeof(line), "settings check: FAILED %s at %d x %d: %s", g_settings_pages[p].name, g_check_sizes[s].w, g_check_sizes[s].h, what);
    check_say(line);
}

/* Set up step @k (1..CHECK_STEPS): its window size, page and scroll */
static void check_setup(WND *w, Settings *st, int k)
{
    int s = (k - 1) / (N_PAGES * 2), p = (k - 1) / 2 % N_PAGES;
    bool end = (k - 1) % 2;
    if ((k - 1) % (N_PAGES * 2) == 0) WmSetClientSize(w, g_check_sizes[s].w, g_check_sizes[s].h);   /* a new size */
    if (end) UiScrollTo(&st->sb, st->sb.max);
    else { go(st, p, false); st->sb.max = 0; UiScrollTo(&st->sb, 0); }
    st->check = k;
}

static bool check_step(WND *w, Settings *st)
{
    int k = st->check;
    if (st->check_drawn != k) return true;                    /* (not drawn yet) */
    GdiRect c = WmClientRect(w);
    Frame f = frame_of(c);
    bool end = (k - 1) % 2;
    if (!end) {
        check_result(st, st->check_bottom > GDI_FONT_H, "nothing drawn", k);
        check_result(st, f.slim == (c.w < SLIM_BELOW), "wrong sidebar", k);
    } else {
        /* scrolled to the end: the content's bottom is in view */
        int seen = st->sb.pos + st->sb.page;
        check_result(st, !UiScrollNeeded(&st->sb) || seen >= st->sb.max, "its end cannot be scrolled into view", k);
    }
    if (k == 1)                                               /* (once: names and searches) */
        for (int i = 0; i < N_PAGES; i++) {
            char uri[64];
            const char *u = g_settings_pages[i].uri;
            snprintf(uri, sizeof(uri), "ms-settings:%.*s", (int)strcspn(u, " "), u);   /* (its first name) */
            check_result(st, SettingsPageByUri(uri) == i, "not found by its ms-settings: name", 1 + i * 2);
            check_result(st, page_matches(i, g_settings_pages[i].name), "not found by searching for its name", 1 + i * 2);
        }
    if (k < CHECK_STEPS) check_setup(w, st, k + 1);
    else WmDestroyWindow(w);
    return true;
}

static WND *set_window(Settings *st)
{
    WND *w = WmOpen(SETTINGS_TITLE, 860, 580, UI_BG);
    if (!w) return NULL;
    st->wifi_sel = -1;
    st->sb.vert = st->nb.vert = true;
    st->sb.line = st->nb.line = 48;
    w->user     = st;
    w->on_paint = set_paint;
    w->on_mouse = set_mouse;
    w->on_key   = set_key;
    w->on_close = set_close;
    w->on_tick  = set_tick;
    w->on_open  = set_open;
    return w;
}

static int check_pages(void)
{
    Settings *st = calloc(1, sizeof(*st));
    WND *w = st ? set_window(st) : NULL;
    if (!w) return 1;
    WmSetTitle(w, "Settings check");                          /* (not the one another start looks for) */
    check_setup(w, st, 1);
    WmShow(w);
    WmRun();
    int done = st->check == CHECK_STEPS && st->check_drawn == CHECK_STEPS;
    if (!done) { check_say("settings check: FAILED: the window was closed"); st->check_fail++; }
    char line[120];
    snprintf(line, sizeof(line), "settings check: %d pages at %d window sizes: %d passed, %d failed", N_PAGES, CHECK_SIZES,
             st->check_pass, st->check_fail);
    check_say(line);
    return st->check_fail != 0;
}

int main(int argc, char **argv)
{
    char what[256] = "";
    if (UiHasArg("check")) return check_pages();
    for (int i = 1; i < argc; i++) {
        size_t n = strlen(what);
        snprintf(what + n, sizeof(what) - n, "%s%s", n ? " " : "", argv[i]);
    }
    char *ask = strstr(what, "/ask");                         /* (the tray's network icon) */
    if (ask) {
        int q = NetworkAsk();
        if (q) return q == 1 ? WmRun() : 0;
        while (ask > what && ask[-1] == ' ') ask--;
        *ask = 0;
    }
    if (WmActivateOpenWith(SETTINGS_TITLE, what)) return 0;
    Settings *st = calloc(1, sizeof(*st));
    WND *w = st ? set_window(st) : NULL;
    if (!w) return 1;
    if (what[0]) open_page(st, what);
    WmShow(w);
    return WmRun();
}
