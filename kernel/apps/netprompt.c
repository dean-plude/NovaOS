/*
 * netprompt.c — the new-network prompt (the firewall is kernel/net/firewall.c)
 *
 * A network the PC joins for the first time is Public, and, as in Windows
 * 11, nothing pops up by itself: the question whether the PC may be
 * discoverable there waits until the person opens the network icon in the
 * tray, which then shows it in a small window at the bottom right (or they
 * pick Public or Private on Settings' Firewall page).  Yes makes the
 * network Private, No (or no answer within a minute) leaves it Public.
 * The window never takes the keyboard focus, not even when the window
 * under it closes.  The NewNetworkWindowOff key
 * (HKLM\SYSTEM\CurrentControlSet\Control\Network) turns the question off.
 */

#include "apps.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../net/wfp.h"
#include "../um/um.h"

static bool can_change(void)
{
    UmAccount me;
    return um_account_get(um_session_rid(), &me) && (me.flags & UM_ACCT_ADMIN);
}

#define PROMPT_W 360
#define PROMPT_H 176
static WND *g_prompt;
static UINT64 g_prompt_until;

static GdiRect r_yes(GdiRect c) { return RECT(c.x + 16, c.y + c.h - 44, (c.w - 40) / 2, 30); }
static GdiRect r_no(GdiRect c)  { return RECT(c.x + 24 + (c.w - 40) / 2, c.y + c.h - 44, (c.w - 40) / 2, 30); }

static void prompt_paint(WND *w)
{
    GdiRect c = WmClientRect(w);
    NovaFwNetwork net;
    FwGetNetwork(&net);
    GdiTextBold(c.x + 16, c.y + 12, net.name[0] ? net.name : "Network", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 38, "Do you want to allow your PC to be", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 56, "discoverable by other PCs and devices", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 74, "on this network?", UI_TEXT);
    GdiTextT(c.x + 16, c.y + 98, "Yes on your home and work networks,", UI_TEXT3);
    GdiTextT(c.x + 16, c.y + 114, "not on public ones.", UI_TEXT3);
    UiButton(r_yes(c), "Yes", true);
    UiButton(r_no(c), "No", false);
}

static void prompt_answer(int category)
{
    if (category >= 0) {
        if (can_change()) FwSetCategory(category);
        else kprintf("[FIREWALL] the network stays Public: only an administrator can change it\n");
    }
    FwPromptAnswered();
    if (g_prompt) { WND *w = g_prompt; g_prompt = NULL; WmDestroyWindow(w); }
}

static void prompt_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    if (msg != WM_MOUSE_DOWN) return;
    GdiRect c = WmClientRect(w);
    c.x = c.y = 0;
    if (UiHit(r_yes(c), x, y)) prompt_answer(1);
    else if (UiHit(r_no(c), x, y)) prompt_answer(0);
}

static bool prompt_tick(WND *w)
{
    (void)w;
    if (sched_ticks() >= g_prompt_until || !FwPromptPending()) prompt_answer(-1);   /* (stays as it is) */
    return false;
}

static void prompt_close(WND *w)
{
    (void)w;
    if (g_prompt) { g_prompt = NULL; FwPromptAnswered(); }
}

void NetworkPromptPoll(void)
{
    FwPoll();
}

bool NetworkPromptOpen(void)
{
    if (g_prompt) return true;
    if (!FwPromptPending()) return false;
    GdiRect work = WmWorkArea();
    int fw_ = PROMPT_W + 2, fh = PROMPT_H + WM_TITLEBAR_H + 1;
    GdiRect frame = RECT(work.x + work.w - fw_ - 12, work.y + work.h - fh - 12, fw_, fh);
    g_prompt = WmCreateWindowEx("Networks", frame, WS_TOOLWINDOW, UI_BG, UI_ACCENT, prompt_paint, NULL, false);
    if (!g_prompt) return false;
    g_prompt->no_activate = true;
    g_prompt->on_mouse = prompt_mouse;
    g_prompt->on_tick = prompt_tick;
    g_prompt->on_close = prompt_close;
    g_prompt_until = sched_ticks() + 60 * 100;
    NovaFwNetwork net;
    FwGetNetwork(&net);
    kprintf("[FIREWALL] asking whether this PC may be discoverable on \"%s\"\n", net.name);
    return true;
}
