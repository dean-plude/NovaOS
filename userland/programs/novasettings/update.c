/*
 * update.c — Settings' NovaOS Update page (Windows Update's place)
 *
 * NovaOS updates itself from its update channel (programs/novaupdate.c): the page
 * says which version this PC has and what the channel offers, and its one
 * button checks, downloads and stages the newer version ("Update"), then
 * restarts into it ("Restart").  Opening the page checks once, as the
 * App Store's Updates page did before the update moved here; the App
 * Store's Updates page now lists the apps that have a newer version.
 * ms-settings:windowsupdate opens it, as on Windows.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pages.h"
#include "sys.h"
#include <novaupdate.h>

#define CARD_H 112
#define LOGO   56
#define UBTN_W 184
#define UBTN_H 32

typedef enum { UB_NONE, UB_CHECK, UB_UPDATE, UB_RESTART } UpdBtn;

static NovaUpdate g_shown;            /* the status as last drawn */

static UpdBtn upd_button(const NovaUpdate *u)
{
    if (u->busy) return UB_NONE;
    if (u->state == UPDATE_AVAILABLE) return UB_UPDATE;
    if (u->state == UPDATE_READY) return UB_RESTART;
    return UB_CHECK;
}

/* What the page says about the update, and whether that is a failure */
static const char *this_version(void)
{
    static NovaSysInfo info;
    SysInfo(&info);
    return info.version;
}

static bool upd_line(const NovaUpdate *u, char *line, int cap)
{
    char a[24], b[24];
    if (u->busy && u->state == UPDATE_DOWNLOADING) {
        AppFormatSize(u->got, a, sizeof(a));
        AppFormatSize(u->size, b, sizeof(b));
        snprintf(line, (size_t)cap, "%s  -  %s of %s", u->step, a, b);
    } else if (u->busy) {
        snprintf(line, (size_t)cap, "Checking for a newer NovaOS...");
    } else switch (u->state) {
    case UPDATE_CURRENT:   snprintf(line, (size_t)cap, "NovaOS %s is up to date.", this_version()); break;
    case UPDATE_AVAILABLE:
        AppFormatSize(u->size, a, sizeof(a));
        snprintf(line, (size_t)cap, "NovaOS %s is available (%s)%s%s", u->version, a, u->notes[0] ? ": " : ".", u->notes);
        break;
    case UPDATE_READY:     snprintf(line, (size_t)cap, "NovaOS %s is ready: restart to finish the update.", u->version); break;
    case UPDATE_FAILED:    snprintf(line, (size_t)cap, "%s", u->error); return true;
    default:               snprintf(line, (size_t)cap, "Check whether a newer NovaOS is out."); break;
    }
    return false;
}

static GdiRect r_button(int px, int py, int pw)
{
    return RECT(px + pw - UBTN_W - 16, py + (CARD_H - UBTN_H) / 2, UBTN_W, UBTN_H);
}

int UpdatePagePaint(int x, int y, int w)
{
    UpdateAsk(UPDATE_ASK_STATUS, &g_shown, 0);
    const NovaUpdate *st = &g_shown;
    GdiRect card = RECT(x, y, w, CARD_H);
    GdiRoundRect(card, 8, UI_CARD, GDI_TRANSPARENT);
    GdiRoundGradV(RECT(x + 16, y + 16, LOGO, LOGO), LOGO * 22 / 100,
                  GDI_C(0x3A, 0x8A, 0xF0), GDI_C(0x2A, 0xC8, 0xC8));
    GdiTextCenter(x + 16, y + 16 + (LOGO - GDI_FONT_H) / 2, LOGO, "N", GDI_WHITE);
    int tx = x + 16 + LOGO + 16;
    char line[256];
    GdiTextBold(tx, y + 14, "NovaOS", UI_TEXT);
    snprintf(line, sizeof(line), "This PC has NovaOS %s", this_version());
    GdiTextT(tx + GdiTextBoldW("NovaOS") + 10, y + 14, line, UI_TEXT3);
    GdiRect br = r_button(x, y, w);
    GdiRect was = GdiClipRect();               /* (the text stops short of the button) */
    GdiRect t = RECT(x, y, br.x - 12 - x, CARD_H);
    int r = t.x + t.w < was.x + was.w ? t.x + t.w : was.x + was.w;
    int bt = t.y + t.h < was.y + was.h ? t.y + t.h : was.y + was.h;
    if (t.x < was.x) t.x = was.x;
    if (t.y < was.y) t.y = was.y;
    t.w = r > t.x ? r - t.x : 0; t.h = bt > t.y ? bt - t.y : 0;
    GdiSetClip(t);
    bool bad = upd_line(st, line, sizeof(line));
    GdiTextT(tx, y + 38, line, bad ? GDI_C(0xFF, 0x8A, 0x80) : UI_TEXT2);
    GdiTextT(tx, y + 64, "An update replaces the system at the next restart; if the new", UI_TEXT3);
    GdiTextT(tx, y + 84, "version does not start, NovaOS goes back to this one.", UI_TEXT3);
    GdiSetClip(was);
    static const char *labels[] = { "", "Check for updates", "Download and install", "Restart now" };
    UpdBtn b = upd_button(st);
    if (b == UB_NONE) GdiTextCenter(br.x, br.y + (br.h - GDI_FONT_H) / 2, br.w,
                                    st->state == UPDATE_DOWNLOADING ? "Updating" : "Checking", UI_TEXT3);
    else UiButton(br, labels[b], b != UB_CHECK);
    int ty = y + CARD_H + 18;
    if (st->notice[0]) {
        GdiTextT(x + 4, ty, st->notice, UI_TEXT2);
        ty += 24;
    }
    snprintf(line, sizeof(line), "Updates come from %s", st->channel);
    GdiTextT(x + 4, ty, line, UI_TEXT3);
    ty += 24;
    GdiTextT(x + 4, ty, "Updates for apps from the App Store are on the App Store's Updates page.", UI_TEXT3);
    return ty + 28;
}

void UpdatePageMouse(int px, int py, int pw, int x, int y)
{
    if (!UiHit(r_button(px, py, pw), x, y)) return;
    UpdateAsk(UPDATE_ASK_STATUS, &g_shown, 0);
    switch (upd_button(&g_shown)) {
    case UB_CHECK:   UpdateAsk(UPDATE_ASK_CHECK, &g_shown, 0); break;
    case UB_UPDATE:  UpdateAsk(UPDATE_ASK_INSTALL, &g_shown, 0); break;
    case UB_RESTART: SysRestart(); break;
    case UB_NONE:    break;
    }
}

/* The first look checks */
static void look(NovaUpdate *u)
{
    UpdateAsk(UPDATE_ASK_STATUS, u, 0);
    if (u->state == UPDATE_IDLE && !u->busy) UpdateAsk(UPDATE_ASK_CHECK, u, 0);
}

/* The status changed in a way the page shows */
bool UpdatePageTick(void)
{
    static UINT64 looked;
    NovaUpdate u;
    if (!PageEvery(&looked, 30)) return false;
    look(&u);
    return u.state != g_shown.state || u.busy != g_shown.busy || (u.got >> 20) != (g_shown.got >> 20) ||
           strcmp(u.step, g_shown.step);
}

void UpdatePageOpened(void)
{
    NovaUpdate u;
    look(&u);
}
