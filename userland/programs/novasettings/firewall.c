/*
 * firewall.c — Settings' Firewall page
 *
 * Windows' "Firewall & network protection" with Network & internet's
 * "Network profile type": the network the PC is on and whether it is
 * Public or Private, the firewall on or off for the Domain, Private and
 * Public profiles (the one in force marked active), and the rules, each
 * switched on or off where it is listed.  Changing them needs an
 * administrator, as on Windows.  The firewall is kernel/net/firewall.c; a
 * new network's question is kernel/apps/netprompt.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pages.h"
#include "sys.h"

#define PROF_H   48                     /* a profile's row */
#define RULE_H   40                     /* a rule's row */
#define RULES_SHOWN 6
#define NET_CARD_H 92

static char g_ids[RULES_SHOWN][48];     /* the rules shown (their ids), for clicks */
static int  g_nshown;
static char g_note[96];                 /* why the last click did nothing */

static UINT32 fw(UINT32 op, void *req, long long *result) { return SysFirewall(op, req, result); }

/* The network the PC is on; false: none now */
static bool network(NovaFwNetwork *n)
{
    memset(n, 0, sizeof(*n));
    return !fw(NOVAFWC_NETWORK_GET, n, NULL) && n->connected;
}

static UINT32 profiles(void)
{
    long long r = 0;
    fw(NOVAFWC_CURRENT, NULL, &r);
    return (UINT32)r;
}

/* A Windows 11 toggle switch, 40 x 20 */
static void toggle(int x, int y, bool on)
{
    if (on) GdiRoundRect(RECT(x, y, 40, 20), 10, UI_ACCENT, GDI_TRANSPARENT);
    else {
        GdiRoundRect(RECT(x, y, 40, 20), 10, UI_BG, GDI_TRANSPARENT);
        GdiRoundBorderAlpha(RECT(x, y, 40, 20), 10, UI_TEXT2, 255);
    }
    GdiFillCircle(on ? x + 30 : x + 10, y + 10, on ? 6 : 5, on ? GDI_C(0, 0, 0) : UI_TEXT2);
}

/* The page's parts (the painter and the mouse use the same numbers) */
static GdiRect r_category(int px, int py, int pw, int i)        /* 0 Public, 1 Private */
{
    return RECT(px + pw - 16 - (2 - i) * 104, py + 46, 96, 30);
}
static int prof_y(int py, int i) { return py + NET_CARD_H + 32 + i * (PROF_H + 6); }
static GdiRect r_prof_toggle(int px, int py, int pw, int i) { return RECT(px + pw - 16 - 40, prof_y(py, i) + 14, 40, 20); }
static int rules_y(int py) { return prof_y(py, 3) + 34; }
static GdiRect r_rule_toggle(int px, int py, int pw, int i) { return RECT(px + pw - 16 - 40, rules_y(py) + i * (RULE_H + 4) + 10, 40, 20); }
static GdiRect r_restore(int px, int py, int pw) { return RECT(px + pw - 150, rules_y(py) - 34, 150, 28); }

static const char *const g_prof_names[3] = { "Domain network", "Private network", "Public network" };

static void rule_detail(const NovaFwRule *r, char *out, int cap)
{
    const char *proto = r->protocol == 6 ? "TCP" : r->protocol == 17 ? "UDP" : r->protocol == 1 ? "ICMPv4" :
                        r->protocol == 58 ? "ICMPv6" : r->protocol == 256 ? "" : "IP";
    char ports[64] = "";
    const char *pl = r->dir == 1 ? r->lports : r->rports;
    if (pl[0] && strcmp(pl, "*")) snprintf(ports, sizeof(ports), " %s", pl);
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
    snprintf(out, (size_t)cap, "%s  -  %s  -  %s%s%s%s", r->dir == 1 ? "Inbound" : "Outbound",
              r->action ? "Allow" : "Block", proto[0] ? proto : "Any protocol", ports,
              base[0] ? "  -  " : "", base);
    int n = (int)strlen(out);
    if (n < cap - 8) snprintf(out + n, (size_t)(cap - n), "  -  %s", profs);
}

int FirewallPagePaint(int x, int y, int w)
{
    NovaFwNetwork net;
    bool connected = network(&net);
    UINT32 cur = profiles();

    /* the network and its profile type */
    GdiRoundRect(RECT(x, y, w, NET_CARD_H), 8, UI_CARD, GDI_TRANSPARENT);
    AppDrawGlyph(GL_NETWORK, x + 16, y + 16, 20, UI_TEXT);
    GdiTextBold(x + 48, y + 16, connected ? net.name : "Not connected", UI_TEXT);
    char line[128];
    if (connected) snprintf(line, sizeof(line), "%s network",
                             net.category == 2 ? "Domain" : net.category == 1 ? "Private" : "Public");
    else strcpy(line, "Public network rules apply until the PC joins a network");
    GdiTextT(x + 48, y + 40, line, UI_TEXT2);
    if (connected && net.category != 2) {
        GdiTextT(x + 16, y + 66, "Network profile type", UI_TEXT3);
        for (int i = 0; i < 2; i++) {
            GdiRect r = r_category(x, y, w, i);
            bool on = net.category == i;
            GdiRoundRect(r, 6, on ? UI_ACCENT_BG : UI_HOVER, GDI_TRANSPARENT);
            const char *t = i ? "Private" : "Public";
            GdiTextT(r.x + (r.w - GdiTextW(t)) / 2, r.y + (r.h - GDI_FONT_H) / 2, t, on ? UI_TEXT : UI_TEXT2);
        }
    }

    /* the three profiles */
    GdiTextBold(x, y + NET_CARD_H + 8, "Firewall", UI_TEXT);
    for (int i = 0; i < 3; i++) {
        NovaFwProfile p = { .profile = 1u << i };
        fw(NOVAFWC_PROFILE_GET, &p, NULL);
        int ry = prof_y(y, i);
        GdiRoundRect(RECT(x, ry, w, PROF_H), 8, UI_CARD, GDI_TRANSPARENT);
        char name[48];
        snprintf(name, sizeof(name), "%s%s", g_prof_names[i], (cur & (1u << i)) ? "  (active)" : "");
        GdiTextT(x + 16, ry + 6, name, UI_TEXT);
        const char *state = !p.enabled ? "Off: this PC is not protected on these networks" :
                            p.block_all ? "On, blocking all incoming connections" :
                            p.default_in ? "On, incoming connections allowed" :
                            "On, incoming connections blocked unless a rule allows them";
        GdiTextT(x + 16, ry + 26, state, p.enabled ? UI_TEXT2 : GDI_C(0xE8, 0xA8, 0x20));
        toggle(r_prof_toggle(x, y, w, i).x, r_prof_toggle(x, y, w, i).y, p.enabled != 0);
    }

    /* the rules */
    int ry = rules_y(y);
    long long count = 0;
    fw(NOVAFWC_RULE_COUNT, NULL, &count);
    char head[48];
    snprintf(head, sizeof(head), "Allowed apps and rules (%d)", (int)count);
    GdiTextBold(x, ry - 28, head, UI_TEXT);
    UiButton(r_restore(x, y, w), "Restore defaults", false);
    g_nshown = 0;
    NovaFwRule *r = malloc(sizeof(*r));
    for (int i = 0; r && i < RULES_SHOWN && i < count; i++) {
        memset(r, 0, sizeof(*r));
        r->index = i;
        if (fw(NOVAFWC_RULE_AT, r, NULL)) break;
        int yy = ry + i * (RULE_H + 4);
        GdiRoundRect(RECT(x, yy, w, RULE_H), 6, UI_CARD, GDI_TRANSPARENT);
        GdiTextT(x + 16, yy + 2, r->name[0] ? r->name : r->id, r->enabled ? UI_TEXT : UI_TEXT3);
        rule_detail(r, line, sizeof(line));
        GdiTextT(x + 16, yy + 20, line, UI_TEXT3);
        GdiRect t = r_rule_toggle(x, y, w, i);
        toggle(t.x, t.y, r->enabled != 0);
        strcpy(g_ids[i], r->id);
        g_nshown = i + 1;
    }
    free(r);
    int ny = ry + g_nshown * (RULE_H + 4) + 4;
    if (!count) { GdiTextT(x + 16, ny, "No rules: only what this PC starts is let through.", UI_TEXT2); ny += 22; }
    else if (count > g_nshown) {
        char more[96];
        snprintf(more, sizeof(more), "and %d more (netsh advfirewall firewall show rule name=all)", (int)count - g_nshown);
        GdiTextT(x + 16, ny, more, UI_TEXT2);
        ny += 22;
    }
    if (g_note[0]) { GdiTextT(x, ny, g_note, GDI_C(0xE0, 0x60, 0x60)); ny += 22; }
    return ny;
}

void FirewallPageMouse(int px, int py, int pw, int x, int y)
{
    g_note[0] = 0;
    bool hit = false;
    NovaFwNetwork net;
    bool connected = network(&net);
    for (int i = 0; i < 2 && connected && net.category != 2; i++) if (UiHit(r_category(px, py, pw, i), x, y)) hit = true;
    for (int i = 0; i < 3; i++) if (UiHit(r_prof_toggle(px, py, pw, i), x, y)) hit = true;
    for (int i = 0; i < g_nshown; i++) if (UiHit(r_rule_toggle(px, py, pw, i), x, y)) hit = true;
    if (UiHit(r_restore(px, py, pw), x, y)) hit = true;
    if (!hit) return;
    if (!SysIsAdmin()) {
        strcpy(g_note, "Only an administrator can change the firewall.");
        return;
    }
    for (int i = 0; i < 2 && connected && net.category != 2; i++)
        if (UiHit(r_category(px, py, pw, i), x, y)) { net.category = i; fw(NOVAFWC_NETWORK_SET, &net, NULL); return; }
    for (int i = 0; i < 3; i++) {
        if (!UiHit(r_prof_toggle(px, py, pw, i), x, y)) continue;
        NovaFwProfile p = { .profile = 1u << i };
        if (!fw(NOVAFWC_PROFILE_GET, &p, NULL)) {
            p.enabled = !p.enabled;
            fw(NOVAFWC_PROFILE_SET, &p, NULL);
        }
        return;
    }
    for (int i = 0; i < g_nshown; i++) {
        if (!UiHit(r_rule_toggle(px, py, pw, i), x, y)) continue;
        NovaFwRule *r = calloc(1, sizeof(*r));
        if (!r) return;
        strcpy(r->id, g_ids[i]);
        if (!fw(NOVAFWC_RULE_GET, r, NULL)) {
            r->enabled = !r->enabled;
            if (fw(NOVAFWC_RULE_SET, r, NULL)) snprintf(g_note, sizeof(g_note), "The rule could not be changed: %s", r->desc);
        }
        free(r);
        return;
    }
    fw(NOVAFWC_RESTORE_DEFAULTS, NULL, NULL);
}

/* Something to show again: the network, a profile or a rule changed */
bool FirewallPageTick(void)
{
    static UINT64 looked;
    static UINT32 sig;
    if (!PageEvery(&looked, 50)) return false;
    NovaFwNetwork net;
    bool c = network(&net);
    UINT32 cur = profiles();
    UINT32 s = PageHash(PageHash(PageHash(0, &c, sizeof(c)), &net, sizeof(net)), &cur, sizeof(cur));
    for (int i = 0; i < 3; i++) {
        NovaFwProfile p = { .profile = 1u << i };
        fw(NOVAFWC_PROFILE_GET, &p, NULL);
        s = PageHash(s, &p, sizeof(p));
    }
    long long count = 0;
    fw(NOVAFWC_RULE_COUNT, NULL, &count);
    s = PageHash(s, &count, sizeof(count));
    NovaFwRule *r = calloc(1, sizeof(*r));
    for (int i = 0; r && i < RULES_SHOWN && i < count; i++) {
        memset(r, 0, sizeof(*r));
        r->index = i;
        if (!fw(NOVAFWC_RULE_AT, r, NULL)) s = PageHash(s, r, sizeof(*r));
    }
    free(r);
    if (s == sig) return false;
    sig = s;
    return true;
}
