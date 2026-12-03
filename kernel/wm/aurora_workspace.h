/* Included after the shell's clock and hotspot definitions. These cards
 * are part of the cached background: app windows always draw above them. */
#pragma once

static char g_workspace_user[32] = "User";
static char g_workspace_initials[3] = "U";
static int g_workspace_selected;

static void aurora_load_user(void)
{
    AppUserName(g_workspace_user, sizeof(g_workspace_user));
    int n = 0;
    for (int i = 0; g_workspace_user[i] && n < 2; i++) {
        if (g_workspace_user[i] == ' ' || (i && g_workspace_user[i - 1] != ' ')) continue;
        char c = g_workspace_user[i];
        g_workspace_initials[n++] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
    }
    g_workspace_initials[n] = '\0';
}

static const struct { ActKind kind; int app; } g_workspace_nav[NOVA_WM_WORKSPACE_MAX_NAV] = {
    { ACT_APP, APP_EXPLORER }, { ACT_START, 0 }, { ACT_APP, APP_NOTEPAD },
    { ACT_APP, APP_FIREFOX }, { ACT_APP, APP_NOTEPAD }, { ACT_APP, APP_CALENDAR },
    { ACT_APP, APP_PHOTOS }, { ACT_APP, APP_TERMINAL }, { ACT_APP, APP_SETTINGS },
    { ACT_APP, APP_SETUP },
};
#define WORKSPACE_NAV_COUNT (9 + (SetupIsLive() ? 1 : 0))

static const AppId workspace_shortcuts[] = { APP_EXPLORER, APP_NOTEPAD, APP_FIREFOX };
_Static_assert(sizeof(workspace_shortcuts) / sizeof(workspace_shortcuts[0]) == NOVA_WM_WORKSPACE_SHORTCUTS,
               "Workspace shortcut count");

static AppId workspace_card_app(unsigned index)
{
    return index < NOVA_WM_WORKSPACE_PINNED ? (AppId)g_workspace_nav[index + 4].app
                                             : workspace_shortcuts[index - NOVA_WM_WORKSPACE_PINNED];
}

static void run_aurora_action(int row)
{
    if (row < 0 || row >= WORKSPACE_NAV_COUNT) return;
    g_workspace_selected = row;
    if (g_workspace_nav[row].kind == ACT_START) start_open(true);
    else AppActivate((AppId)g_workspace_nav[row].app);
    WmInvalidateBackground();
}

static void workspace_text(NovaWmWorkspacePaint *out)
{
    out->nav_count = WORKSPACE_NAV_COUNT;
    out->selected = (uint32_t)g_workspace_selected;
    strncpy(out->time, g_clock_time, sizeof(out->time) - 1);
    strncpy(out->date, g_clock_short, sizeof(out->date) - 1);
    fit_text(g_workspace_user, 130, out->user, sizeof(out->user), false);
    strncpy(out->initials, g_workspace_initials, sizeof(out->initials) - 1);

    /* The cards display the cached clock and a separate local calendar sample. */
    RtcTime t;
    TzLocalNow(&t);
    static const char *const months[] = {
        "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December",
    };
    static const int offset[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    static const int lengths[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int month = t.month >= 1 && t.month <= 12 ? t.month : 1;
    int y = t.year - (month < 3);
    out->calendar_first = (uint32_t)((y + y / 4 - y / 100 + y / 400 + offset[month - 1] + 1) % 7);
    out->calendar_days = (uint32_t)lengths[month - 1];
    if (month == 2 && (t.year % 4 == 0 && (t.year % 100 != 0 || t.year % 400 == 0)))
        out->calendar_days++;
    out->calendar_today = t.day;
    ksnprintf(out->month, sizeof(out->month), "%s %u", months[month - 1], t.year);
    char greeting[64];
    ksnprintf(greeting, sizeof(greeting), "%s, %s",
              t.hour < 12 ? "Good morning" : t.hour < 18 ? "Good afternoon" : "Good evening",
              g_workspace_user);
    fit_text(greeting, 200, out->greeting, sizeof(out->greeting), false);
}

static void register_workspace_hits(const WorkspaceHits *hits, unsigned count)
{
    HOT_BG(hits->search, ACT_SEARCH, 0);
    for (unsigned i = 0; i < count; i++) HOT_BG(hits->nav[i], ACT_WORKSPACE, (int)i);
    HOT_BG(hits->account, ACT_APP, APP_SETTINGS);
    HOT_BG(hits->calendar, ACT_CLOCK, 0);
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_SHORTCUTS; i++)
        HOT_BG(hits->shortcuts[i], ACT_APP, workspace_shortcuts[i]);
}

static void draw_workspace_card_icon(unsigned index, GdiRect icon)
{
    AppDrawIcon(workspace_card_app(index), icon.x, icon.y, icon.w);
}

static void draw_aurora_workspace(void)
{
    if (!aurora_workspace_visible()) return;
    NovaWmWorkspacePaint view = { .width = GdiScreenW() };
    workspace_text(&view);
    WorkspaceHits hits = WorkspaceHitLayout(view.width, view.nav_count);
    WorkspacePaintCards(&view, &hits, draw_workspace_card_icon, NULL, NULL);
    register_workspace_hits(&hits, view.nav_count);
}
