/*
 * newnet.c — a new network's question, by the tray
 *
 * A network the PC joins for the first time is Public (mpssvc.exe), and,
 * as in Windows 11, nothing pops up by itself: the question whether the PC
 * may be discoverable there waits until the person opens the network icon
 * in the tray, which then shows it in a small window at the bottom right
 * (or they pick Public or Private on the Firewall page).  Yes makes the
 * network Private, No (or no answer within a minute) leaves it Public.
 * The window does not take the keyboard when it opens.  The
 * NewNetworkWindowOff key (HKLM\SYSTEM\CurrentControlSet\Control\Network)
 * turns the question off.
 */
#include <stdio.h>
#include <string.h>
#include "pages.h"
#include "sys.h"

#define ASK_TITLE "Networks"
#define ASK_W 360
#define ASK_H 176

static UINT64 g_until;

static GdiRect r_yes(GdiRect c) { return RECT(16, c.h - 44, (c.w - 40) / 2, 30); }
static GdiRect r_no(GdiRect c)  { return RECT(24 + (c.w - 40) / 2, c.h - 44, (c.w - 40) / 2, 30); }

static bool waits(NovaFwNetwork *n)
{
    memset(n, 0, sizeof(*n));
    return !SysFirewall(NOVAFWC_NETWORK_GET, n, NULL) && n->connected && n->prompt;
}

static void ask_paint(WND *w)
{
    GdiRect c = WmClientRect(w);
    NovaFwNetwork net;
    waits(&net);
    GdiTextBold(16, 12, net.name[0] ? net.name : "Network", UI_TEXT);
    GdiTextT(16, 38, "Do you want to allow your PC to be", UI_TEXT);
    GdiTextT(16, 56, "discoverable by other PCs and devices", UI_TEXT);
    GdiTextT(16, 74, "on this network?", UI_TEXT);
    GdiTextT(16, 98, "Yes on your home and work networks,", UI_TEXT3);
    GdiTextT(16, 114, "not on public ones.", UI_TEXT3);
    UiButton(r_yes(c), "Yes", true);
    UiButton(r_no(c), "No", false);
}

static void ask_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    GdiRect c = WmClientRect(w);
    NovaFwNetwork net;
    bool yes = UiHit(r_yes(c), x, y);
    if (msg != WM_MOUSE_DOWN || (!yes && !UiHit(r_no(c), x, y))) return;
    if (yes && waits(&net)) {
        net.category = 1;
        if (SysFirewall(NOVAFWC_NETWORK_SET, &net, NULL))
            UiLog("[FIREWALL] the network stays Public: only an administrator can change it\n");
    }
    WmDestroyWindow(w);
}

static bool ask_tick(WND *w)
{
    static UINT64 looked;
    NovaFwNetwork net;
    if (UiTicks() >= g_until || (PageEvery(&looked, 100) && !waits(&net))) WmDestroyWindow(w);   /* (stays as it is) */
    return false;
}

static void ask_close(WND *w)
{
    (void)w;
    SysFirewall(NOVAFWC_NETWORK_ASKED, NULL, NULL);
}

int NetworkAsk(void)
{
    NovaFwNetwork net;
    if (!waits(&net)) return 0;
    if (WmActivateOpen(ASK_TITLE)) return 2;
    WND *w = WmOpen(ASK_TITLE, ASK_W, ASK_H, UI_BG);
    if (!w) return 0;
    w->on_paint = ask_paint;
    w->on_mouse = ask_mouse;
    w->on_tick  = ask_tick;
    w->on_close = ask_close;
    g_until = UiTicks() + 60 * 100;
    WmShowByTray(w);
    UiLog("[FIREWALL] asking whether this PC may be discoverable on \"%s\"\n", net.name);
    return 1;
}
