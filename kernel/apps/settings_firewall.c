/*
 * settings_firewall.c — Settings' Firewall page and the new-network prompt
 *
 * The page (Windows' "Firewall & network protection" with Network &
 * internet's "Network profile type"): the network the PC is on and whether
 * it is Public or Private, the firewall on or off for the Domain, Private
 * and Public profiles (the one in force marked active), and the rules,
 * each switched on or off where it is listed.  Changing them needs an
 * administrator, as on Windows.  The firewall is kernel/net/firewall.c.
 *
 * The prompt: a network the PC joins for the first time is Public, and,
 * as in Windows 11, nothing pops up by itself: the question whether the
 * PC may be discoverable there waits until the person opens the network
 * icon in the tray, which then shows it in a small window at the bottom
 * right (or they pick Public or Private on this page).  Yes makes the
 * network Private, No (or no answer within a minute) leaves it Public.
 * The window never takes the keyboard focus, not even when the window
 * under it closes.  The NewNetworkWindowOff key
 * (HKLM\SYSTEM\CurrentControlSet\Control\Network) turns the question off.
 */

#include "apps.h"
#include "settings_snapshot.h"
#include "settings_view.h"
#include "../lib/string.h"
#include "../ke/printf.h"
#include "../ke/scheduler.h"
#include "../mm/vmm.h"
#include "../net/wfp.h"
#include "../um/um.h"

static SettingsFirewallIds g_ids;      /* displayed rule identities, for clicks */
static int  g_nshown;
static char g_note[96];                 /* why the last click did nothing */

static bool can_change(void)
{
    UmAccount me;
    return um_account_get(um_session_rid(), &me) && (me.flags & UM_ACCT_ADMIN);
}

static UINT32 fw(UINT32 op, void *req, INT64 *result)
{
    INT64 r = 0;
    UINT32 hr = FwCtl(true, op, 0, req, &r);
    if (result) *result = r;
    return hr;
}

static void rule_detail(const NovaFwRule *r, char *out, int cap)
{
    const char *proto = r->protocol == 6 ? "TCP" : r->protocol == 17 ? "UDP" : r->protocol == 1 ? "ICMPv4" :
                        r->protocol == 58 ? "ICMPv6" : r->protocol == 256 ? "" : "IP";
    char ports[64] = "";
    const char *pl = r->dir == 1 ? r->lports : r->rports;
    if (pl[0] && strcmp(pl, "*")) ksnprintf(ports, sizeof(ports), " %s", pl);
    char profs[40] = "";
    if ((r->profiles & 7) == 7) strcpy(profs, "All profiles");
    else {
        if (r->profiles & NOVAFW_DOMAIN) strcat(profs, "Domain ");
        if (r->profiles & NOVAFW_PRIVATE) strcat(profs, "Private ");
        if (r->profiles & NOVAFW_PUBLIC) strcat(profs, "Public ");
    }
    const char *app = r->app[0] ? r->app : "";
    const char *base = app;
    for (const char *s = app; *s; s++) if (*s == '\\' || *s == '/') base = s + 1;
    ksnprintf(out, (size_t)cap, "%s  -  %s  -  %s%s%s%s", r->dir == 1 ? "Inbound" : "Outbound",
              r->action ? "Allow" : "Block", proto[0] ? proto : "Any protocol", ports,
              base[0] ? "  -  " : "", base);
    int n = (int)strlen(out);
    if (n < cap - 8) ksnprintf(out + n, (size_t)(cap - n), "  -  %s", profs);
}

void FirewallPageDescribe(NovaWmSettingsFirewallInfo *out, SettingsFirewallIds ids)
{
    memset(out, 0, sizeof(*out));
    memset(ids, 0, sizeof(SettingsFirewallIds));
    NovaFwNetwork net;
    out->connected = FwGetNetwork(&net);
    if (out->connected) {
        out->category = net.category == 2 ? 2 : net.category == 1 ? 1 : 0;
        strncpy(out->network, net.name, sizeof(out->network) - 1);
    }
    out->active_profiles = FwCurrentProfiles() & 7;
    for (unsigned i = 0; i < 3; ++i) {
        NovaFwProfile p = {.profile = 1u << i};
        fw(NOVAFWC_PROFILE_GET, &p, NULL);
        out->profile[i] = (p.enabled ? NOVA_WM_FIREWALL_ENABLED : 0) |
                          (p.block_all ? NOVA_WM_FIREWALL_BLOCK_ALL : 0) |
                          (p.default_in ? NOVA_WM_FIREWALL_DEFAULT_IN : 0);
    }

    INT64 count = 0;
    fw(NOVAFWC_RULE_COUNT, NULL, &count);
    ksnprintf(out->header, sizeof(out->header), "Allowed apps and rules (%d)", (int)count);
    NovaFwRule *r = kmalloc(sizeof(*r));
    for (int i = 0; r && i < NOVA_WM_SETTINGS_FIREWALL_RULES && i < count; ++i) {
        memset(r, 0, sizeof(*r));
        r->index = i;
        if (fw(NOVAFWC_RULE_AT, r, NULL)) break;
        NovaWmSettingsFirewallRule *row = &out->rules[i];
        row->enabled = r->enabled != 0;
        strncpy(row->name, r->name[0] ? r->name : r->id, sizeof(row->name) - 1);
        rule_detail(r, row->detail, sizeof(row->detail));
        strncpy(ids[i], r->id, sizeof(ids[i]) - 1);
        out->count = i + 1;
    }
    kfree(r);
    if (!count) strcpy(out->footer, "No rules: only what this PC starts is let through.");
    else if (count > out->count)
        ksnprintf(out->footer, sizeof(out->footer), "and %d more (netsh advfirewall firewall show rule name=all)",
                  (int)count - (int)out->count);
    strncpy(out->note, g_note, sizeof(out->note) - 1);
}

void FirewallPageCommit(unsigned count, const SettingsFirewallIds ids)
{
    if (count > NOVA_WM_SETTINGS_FIREWALL_RULES) return;
    memcpy(g_ids, ids, sizeof(g_ids));
    g_nshown = (int)count;
}

int FirewallPagePaint(int x, int y, int w)
{
    NovaWmSettingsFirewallInfo info;
    SettingsFirewallIds ids;
    FirewallPageDescribe(&info, ids);
    FirewallPageCommit(info.count, ids);
    return SettingsPaintFirewall(&info, x, y, w);
}

bool FirewallPageMouse(int px, int py, int pw, int x, int y)
{
    g_note[0] = 0;
    bool hit = false;
    NovaFwNetwork net;
    bool connected = FwGetNetwork(&net);
    for (int i = 0; i < 2 && connected && net.category != 2; i++) if (UiHit(SettingsFirewallCategory(px, py, pw, i), x, y)) hit = true;
    for (int i = 0; i < 3; i++) if (UiHit(SettingsFirewallProfileToggle(px, py, pw, i), x, y)) hit = true;
    for (int i = 0; i < g_nshown; i++) if (UiHit(SettingsFirewallRuleToggle(px, py, pw, i), x, y)) hit = true;
    if (UiHit(SettingsFirewallRestore(px, py, pw), x, y)) hit = true;
    if (!hit) return false;
    if (!can_change()) {
        strcpy(g_note, "Only an administrator can change the firewall.");
        return true;
    }
    for (int i = 0; i < 2 && connected && net.category != 2; i++)
        if (UiHit(SettingsFirewallCategory(px, py, pw, i), x, y)) { FwSetCategory(i); FwPromptAnswered(); return true; }
    for (int i = 0; i < 3; i++) {
        if (!UiHit(SettingsFirewallProfileToggle(px, py, pw, i), x, y)) continue;
        NovaFwProfile p = { .profile = 1u << i };
        if (!fw(NOVAFWC_PROFILE_GET, &p, NULL)) {
            p.enabled = !p.enabled;
            fw(NOVAFWC_PROFILE_SET, &p, NULL);
        }
        return true;
    }
    for (int i = 0; i < g_nshown; i++) {
        if (!UiHit(SettingsFirewallRuleToggle(px, py, pw, i), x, y)) continue;
        NovaFwRule *r = kzalloc(sizeof(*r));
        if (!r) return true;
        strcpy(r->id, g_ids[i]);
        if (!fw(NOVAFWC_RULE_GET, r, NULL)) {
            r->enabled = !r->enabled;
            if (fw(NOVAFWC_RULE_SET, r, NULL)) ksnprintf(g_note, sizeof(g_note), "The rule could not be changed: %s", r->desc);
        }
        kfree(r);
        return true;
    }
    fw(NOVAFWC_RESTORE_DEFAULTS, NULL, NULL);
    return true;
}

/* Something to show again: a change in the registry (where the firewall
 * keeps its state) or in the network */
bool FirewallPageTick(void)
{
    static UINT32 sig;
    NovaFwNetwork net;
    bool c = FwGetNetwork(&net);
    UINT32 s = um_registry_generation() ^ (c ? 0x80000000u : 0) ^ ((UINT32)net.category << 28) ^ FwCurrentProfiles() << 24;
    if (s == sig) return false;
    sig = s;
    return true;
}

/* ---------------------------------------------------------------------------
 * The new-network prompt
 * ------------------------------------------------------------------------- */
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
