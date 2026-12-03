/*
 * settings.c — Settings: live system, display, sound, personalization,
 *               Bluetooth (settings_bluetooth.c), apps (settings_apps.c), storage, network, Wi-Fi, firewall (settings_firewall.c),
 *               accounts, time & language, printers and about pages
 *               (System has Recovery: Reset this PC and Advanced startup)
 *
 * Every page is an entry of g_pages (its name, glyph, ms-settings: names,
 * search words and hooks); one frame draws them all: the sidebar (a search
 * box, then the pages; glyphs only in a narrow window), the page's title,
 * and its content, which scrolls (a scroll bar, the wheel, Page Up/Down)
 * whenever it is taller than the window.  go() is the one way to another
 * page: it closes the page's forms, wipes what was typed and logs
 * "[SETTINGS] Page: NAME".  "settings check" in the Terminal draws every
 * page at three window sizes and checks that each one draws something and
 * scrolls within its range (SettingsCheck).
 */

#include "apps.h"
#include "settings_snapshot.h"
#include "settings_view.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../mm/pmm.h"
#include "../ke/version.h"
#include "../ke/printf.h"
#include "../ke/timezone.h"
#include "../net/net.h"
#include "../nt/wlan.h"
#include "../wm/desktop.h"
#include "../wm/kbdlayout.h"
#include "../fs/persist.h"
#include "../fs/recovery.h"
#include "../fs/reset.h"
#include "../hal/display.h"
#include "../um/um.h"
#include "../drivers/audio.h"
#include "../wm/wallpaper.h"
#include "../ke/scheduler.h"
#include "iconset.h"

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
    char     path[RAMFS_PATH_MAX];   /* the picture, folder or set (C: path without "C:") */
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
    UINT32 thumbs_gen;               /* ... the wallpaper thumbnails shown (repainted when more are ready) */
    int nhits;                       /* ... what a click there does (set_paint records it) */
    PHit hits[PHITS_MAX];
    int acc_form;                    /* Accounts: the form open (ACC_*), or 0 */
    UINT32 acc_rid;                  /* ... the account it is about */
    int acc_focus;                   /* ... the field typed into */
    bool acc_admin;                  /* ... the account type chosen */
    char acc_text[3][UM_PASSWORD_MAX + 1];   /* ... its fields (wiped when it closes) */
    char acc_err[96];                /* ... why it was refused */
    char acc_note[96];               /* ... what the last change did */
    bool rec_ask;                    /* System, Recovery: "Reset this PC" waits for its confirmation */
    char rec_note[NOVA_WM_SETTINGS_RECOVERY_NOTE_MAX];               /* ... why a button did nothing */
    UINT32 prn_gen;                  /* Printers: the registry generation shown */
    bool prn_focus;                  /* ... typing an address to add */
    char prn_text[160];              /* ... the address */
    char prn_err[96];                /* ... why it was refused */
    int wifi_job;                    /* Wi-Fi: 0, or the scan (1) or connection (2, 3 disconnect) running */
    bool wifi_scanned;               /* ... a scan has run since the page opened */
    int wifi_n, wifi_sel;            /* ... the networks heard; the one chosen (-1 none) */
    WlanBss wifi_bss[WLAN_MAX_BSS];
    char wifi_ssid[33];              /* ... the network being joined */
    char wifi_key[64];               /* ... its passphrase, as typed (wiped once used) */
    char wifi_user[64];              /* ... an Enterprise network's user name, as typed */
    int wifi_field;                  /* ... which box typing goes to on an Enterprise network: 0 user, 1 password */
    char wifi_note[160];             /* ... what the last connection did */
    WlanInfo wifi_info;              /* ... the adapter, as last seen (WlanPeekInfo: never waits) */
    UiScroll sb;                     /* the page's content: pixels down */
    UiScroll nb;                     /* the sidebar's pages: pixels down (in a short window) */
    UINT32 live;                     /* System, Storage: the second shown (repainted each second) */
    bool find;                       /* the search box has the keyboard */
    char query[32];                  /* ... what is typed in it */
    int check;                       /* SettingsCheck: the step drawn last (0: not checking) */
    int check_drawn, check_bottom;   /* ... the step set_paint drew, and its content's height */
    int check_pass, check_fail;
    GdiRect check_frame;             /* ... the window as it was */
    bool check_close;                /* ... the check opened the window (it closes it again) */
} Settings;

static void ramdisk_usage(RamNode *d, UINT64 *bytes, int *files)
{
    for (RamNode *c = d->child; c; c = c->next) {
        if (c->dir) ramdisk_usage(c, bytes, files);
        else { *bytes += c->size; (*files)++; }
    }
}

static void describe_system_info(NovaWmSettingsSystemInfo *info)
{
    *info = (NovaWmSettingsSystemInfo){0};
    AppCpuName(info->cpu, sizeof(info->cpu));
    AppUptime(info->uptime, sizeof(info->uptime));
    uint64_t total, free_p, used;
    pmm_stats(&total, &free_p, &used);
    ksnprintf(info->memory, sizeof(info->memory), "%u MB (%u MB in use)",
              (unsigned)(total * 4 / 1024), (unsigned)(used * 4 / 1024));
    ksnprintf(info->version, sizeof(info->version), "NovaOS %s  -  desktop", NovaVersion());
}

static void recovery_click(Settings *st, int x, int y, int px, int py, int pw)
{
    if (UiHit(r_rec_restart(px, py, pw), x, y)) {
        st->rec_ask = false;
        if (RecoveryRequestMenu()) DesktopPowerRequest(POWER_RESTART);
        else ksnprintf(st->rec_note, sizeof(st->rec_note), "Advanced startup needs NovaOS installed on a disk.");
    } else if (UiHit(r_rec_reset(px, py, pw), x, y)) {
        if (!st->rec_ask) { st->rec_ask = true; st->rec_note[0] = '\0'; return; }
        st->rec_ask = false;
        if (ResetRequest()) DesktopPowerRequest(POWER_RESTART);
        else ksnprintf(st->rec_note, sizeof(st->rec_note), "Drive C: is not kept on a disk: there is nothing to reset.");
    } else if (st->rec_ask && UiHit(r_rec_cancel(px, py, pw), x, y)) {
        st->rec_ask = false;
    }
}

/* Display page: with more than one monitor, an arrangement of them on top
 * (drag one to move it; click one to choose it), then the chosen one's
 * resolution buttons (chips), modes_dy() below the page's top; set_mouse
 * finds them with the same numbers */
#define CHIP_W   SETTINGS_DISPLAY_CHIP_W
#define CHIP_H   SETTINGS_DISPLAY_CHIP_H
#define CHIP_GAP SETTINGS_DISPLAY_CHIP_GAP
#define SNAP     48                  /* logical px: edges this close line up */

static bool multi(void) { return GdiMonitorCount() > 1; }

static int modes_dy(void) { return SettingsDisplayModesY(multi()); }

/* The "DPI-aware apps" chips (96 and 192 DPI), on a monitor at scale 2:
 * their top, below the resolution chips (page coordinates) */
static int dpi_chips_dy(int mon, int w)
{
    return modes_dy() + SettingsDisplayModeHeight(DisplayHeadModeCount(mon), SettingsDisplayColumns(w)) + 26;
}

static int chosen(const Settings *st) { return st->mon >= 0 && st->mon < GdiMonitorCount() ? st->mon : 0; }

/* The arrangement: the virtual desktop scaled into the card at @top (page
 * coordinates x, w), with room around for a monitor to be dragged */
typedef struct { int ox, oy, num, den; GdiRect v; } Arr;

static Arr arr_of(int x, int top, int w)
{
    Arr a;
    a.v = GdiVirtualRect();
    GdiRect v = a.v;
    int bw = v.w + 2 * 1280 / 2, bh = v.h + 400;             /* the desktop and a margin */
    a.num = 1; a.den = 1;
    int aw = w - 32, ah = SETTINGS_DISPLAY_ARRANGE_H - 24;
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
    char res[96], scale[48], s1[32];
    int mon = chosen(st);
    DisplayMode cur = DisplayHeadMode(mon);
    int top = y;
    if (multi()) {
        SettingsPaintDisplayArrangeCard(x, y, w);
        Arr a = arr_of(x, y + SETTINGS_DISPLAY_ARRANGE_Y, w);
        for (int i = 0; i < GdiMonitorCount(); i++) {
            GdiRect r = arr_rect(&a, GdiMonitorRect(i));
            if (st->drag && i == mon) { r.x = st->drag_x; r.y = st->drag_y - st->sb.pos; }
            SettingsPaintDisplayHead(r, (unsigned)i, i == mon);
        }
        GdiRect m = GdiMonitorRect(mon);
        ksnprintf(s1, sizeof(s1), "Display %d%s", mon + 1, mon == 0 ? " (main display)" : "");
        ksnprintf(res, sizeof(res), "%d x %d, %d%%, at (%d, %d) - %s", cur.w, cur.h, GdiMonitorScale(mon) * 100,
                  m.x, m.y, DisplayHeadName(mon) ? DisplayHeadName(mon) : "");
        SettingsPaintDisplaySelected(x, y, w, s1, res);
    } else {
        int s = GdiScale();
        ksnprintf(res, sizeof(res), "%d x %d", cur.w, cur.h);
        ksnprintf(scale, sizeof(scale), "%d%% (desktop %d x %d)", s * 100, GdiScreenW(), GdiScreenH());
        SettingsPaintDisplayOverview(x, y, w, res, scale);
    }

    GdiTextBold(x, top + modes_dy() - 26, "Resolution", UI_TEXT);
    y = top + modes_dy();
    int cols = SettingsDisplayColumns(w), n = DisplayHeadModeCount(mon);
    for (int i = 0; i < n; i++) {
        DisplayMode m;
        DisplayHeadModeAt(mon, i, &m);
        int cx = x + (i % cols) * (CHIP_W + CHIP_GAP), cy = y + (i / cols) * (CHIP_H + CHIP_GAP);
        ksnprintf(s1, sizeof(s1), "%d x %d", m.w, m.h);
        SettingsPaintDisplayChip(cx, cy, s1, m.w == cur.w && m.h == cur.h);
    }
    y += SettingsDisplayModeHeight(n, cols);
    int dpi = GdiMonitorScale(mon) >= 2 ? GdiMonitorDpi(mon) : 0;
    return SettingsPaintDisplayFooter(x, y, w, dpi, DisplayDriverName(), DisplayAdapterName(), DisplayCanFlip());
}

/* Where a monitor dropped with its top left at (x, y) goes: touching
 * another monitor along the nearest edge, overlapping none, and lined up
 * with an edge of it when that is close */
static void snap_place(int mon, int *px, int *py)
{
    GdiRect me = GdiMonitorRect(mon);
    int bx = *px, by = *py;
    INT64 best = -1;
    for (int j = 0; j < GdiMonitorCount(); j++) {
        if (j == mon) continue;
        GdiRect o = GdiMonitorRect(j);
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
            for (int k = 0; k < GdiMonitorCount() && !clash; k++) {
                GdiRect q = GdiMonitorRect(k);
                if (k != mon && x < q.x + q.w && q.x < x + me.w && y < q.y + q.h && q.y < y + me.h) clash = true;
            }
            if (clash) continue;
            INT64 d = (INT64)(x - *px) * (x - *px) + (INT64)(y - *py) * (y - *py);
            if (best < 0 || d < best) { best = d; bx = x; by = y; }
        }
    }
    *px = bx; *py = by;
}

/* The native device sample serves input, repaint detection and draw capture.
 * Only its visible labels and volume state are shared with the painter. */
typedef struct {
    AudioDevice out[NOVA_WM_SETTINGS_SOUND_DEVICES], in[NOVA_WM_SETTINGS_SOUND_DEVICES];
    int nout, nin;
} SoundDevs;

_Static_assert(sizeof(((AudioDevice){0}).name) == sizeof(((NovaWmSettingsSoundDevice){0}).name),
               "Sound snapshot preserves complete device labels");

static void sound_devs(SoundDevs *d)
{
    d->nout = AudioDevices(false, d->out, NOVA_WM_SETTINGS_SOUND_DEVICES);
    d->nin = AudioDevices(true, d->in, NOVA_WM_SETTINGS_SOUND_DEVICES);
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

static void describe_sound_device(const AudioDevice *a, NovaWmSettingsSoundDevice *out)
{
    out->volume = a->volume;
    out->flags = (a->is_default ? NOVA_WM_SETTINGS_SOUND_DEFAULT : 0) |
                 (a->mute ? NOVA_WM_SETTINGS_SOUND_MUTED : 0);
    strncpy(out->name, a->name, sizeof(out->name) - 1);
}

static void describe_sound(const SoundDevs *d, NovaWmSettingsSoundInfo *out)
{
    *out = (NovaWmSettingsSoundInfo){ .output_count = (UINT32)d->nout, .input_count = (UINT32)d->nin };
    for (int i = 0; i < d->nout; i++) describe_sound_device(&d->out[i], &out->output[i]);
    for (int i = 0; i < d->nin; i++) describe_sound_device(&d->in[i], &out->input[i]);
}

/* A click at @dx on a row of device @a: on its slider, set its volume
 * there; elsewhere, make it the default */
static void sound_row_click(bool capture, const AudioDevice *a, int dx, int w)
{
    int sx = SettingsSoundSliderX(0, w);
    if (dx >= sx - 8 && dx <= sx + SETTINGS_SOUND_SLIDER + 8) {
        int v = dx - sx;
        v = v < 0 ? 0 : v > SETTINGS_SOUND_SLIDER ? SETTINGS_SOUND_SLIDER : v;
        UINT32 vol = (UINT32)((UINT64)v * 65536 / SETTINGS_SOUND_SLIDER);
        AudioSetMaster(capture, a->id, vol, vol, false);
        kprintf("[SETTINGS] %s volume %u%%\n", a->name, (unsigned)((vol * 100ull + 32768) / 65536));
        return;
    }
    AudioSetDefault(capture, a->id);
}

static int page_sound(Settings *st, int x, int y, int w)
{
    SoundDevs devices;
    sound_devs(&devices);
    st->sound_sig = sound_sig(&devices);
    NovaWmSettingsSoundInfo visible;
    describe_sound(&devices, &visible);
    return SettingsPaintSoundInfo(&visible, x, y, w);
}

/* A click on the Sound page at page coordinates (@dx, @dy) below its top */
static void sound_click(int dx, int dy, int w)
{
    SoundDevs d;
    sound_devs(&d);
    if (dx < 0 || dx >= w) return;
    int r = (dy - SETTINGS_SOUND_HEAD) / SETTINGS_SOUND_ROW;
    if (dy >= SETTINGS_SOUND_HEAD && (dy - SETTINGS_SOUND_HEAD) % SETTINGS_SOUND_ROW < SETTINGS_SOUND_CARD && r < d.nout) {
        sound_row_click(false, &d.out[r], dx, w);
        return;
    }
    int iy = dy - SettingsSoundInputY(d.nout) - SETTINGS_SOUND_HEAD;
    r = iy / SETTINGS_SOUND_ROW;
    if (iy >= 0 && iy % SETTINGS_SOUND_ROW < SETTINGS_SOUND_CARD && r < d.nin) sound_row_click(true, &d.in[r], dx, w);
}

static void describe_storage(NovaWmSettingsStorageInfo *out, int width)
{
    uint64_t total, free_p, used;
    pmm_stats(&total, &free_p, &used);
    UINT64 bytes = 0;
    int files = 0;
    ramdisk_usage(RamfsRoot(), &bytes, &files);

    memset(out, 0, sizeof(*out));
    out->memory_total_pages = total;
    ksnprintf(out->memory.text, sizeof(out->memory.text), "%u MB used of %u MB",
              (unsigned)(used * 4 / 1024), (unsigned)(total * 4 / 1024));
    out->memory.fill = SettingsStorageFill(width - 32, used, total);

    char size[64], where[40];
    AppFormatSize(bytes, size, sizeof(size));
    PersistWhere(where, sizeof(where));
    UINT64 dfree, dtotal;
    bool space = PersistSpace(&dfree, &dtotal);
    if (PersistDirect() && space) {
        char u[24], t[24];
        AppFormatSize(dtotal - dfree, u, sizeof(u));
        AppFormatSize(dtotal, t, sizeof(t));
        ksnprintf(out->disk_text, sizeof(out->disk_text), "%s used of %s on %s", u, t, where);
    } else if (PersistActive()) {
        ksnprintf(out->disk_text, sizeof(out->disk_text), "%s in %d file%s; saved to disk %s",
                  size, files, files == 1 ? "" : "s", where);
    } else {
        ksnprintf(out->disk_text, sizeof(out->disk_text), "%s in %d file%s; no disk found, reset on reboot",
                  size, files, files == 1 ? "" : "s");
    }
    out->disk_fill = space ? SettingsStorageFill(width - 32, dtotal - dfree, dtotal)
                           : SettingsStorageFill(width - 32, bytes, bytes + 1024 * 1024);
}

static int page_storage(int x, int y, int w)
{
    NovaWmSettingsStorageInfo storage;
    describe_storage(&storage, w);
    return SettingsPaintStorage(&storage, x, y, w);
}

/* Network: the Edit button on the Ethernet card, and the IP settings form
 * (layout shared by set_paint + set_mouse) */
#define NET_FIELDS NOVA_WM_SETTINGS_NETWORK_FIELDS

static void net_begin_edit(Settings *st)
{
    NetStatus ns;
    NetConfig c;
    NetGetStatus(&ns);
    NetGetConfig(&c);
    memset(st->net_text, 0, sizeof(st->net_text));
    st->net_manual = c.manual_ip;
    UINT32 ip = c.manual_ip ? c.ip : ns.configured ? ns.ip : 0;      /* (start from what is in use) */
    UINT32 v[NET_FIELDS] = { ip, c.manual_ip ? c.mask : ns.configured ? ns.mask : 0,
                             c.manual_ip ? c.gw : ns.configured ? ns.gw : 0,
                             c.manual_dns ? c.dns[0] : 0, c.manual_dns ? c.dns[1] : 0 };
    for (int f = 0; f < NET_FIELDS; f++)
        if (v[f]) NetFormatIp(v[f], st->net_text[f], sizeof(st->net_text[f]));
    st->net_focus = st->net_manual ? 0 : 3;
    st->net_err[0] = '\0';
    st->net_edit = true;
}

static void net_save(Settings *st)
{
    NetConfig c = { 0 };
    UINT32 v[NET_FIELDS] = { 0 };
    for (int f = 0; f < NET_FIELDS; f++) {
        if (!SettingsNetworkFieldShown(st->net_manual, f) || !st->net_text[f][0]) continue;
        if (!NetParseIp(st->net_text[f], &v[f])) {
            ksnprintf(st->net_err, sizeof(st->net_err), "The %s is not a valid IPv4 address.", SettingsNetworkFieldLabel(f));
            st->net_focus = f;
            return;
        }
    }
    c.manual_ip = st->net_manual;
    c.ip = v[0]; c.mask = v[1]; c.gw = v[2];
    c.dns[0] = v[3]; c.dns[1] = v[4];
    c.manual_dns = v[3] || v[4] || c.manual_ip;
    if (NetSetConfig(&c, st->net_err, sizeof(st->net_err))) st->net_edit = false;
}

static bool net_mouse(Settings *st, int x, int y, int w, int mx, int my)
{
    if (!st->net_edit) {
        NetStatus ns;
        NetGetStatus(&ns);
        if (ns.present && UiHit(SettingsNetworkEdit(x, y, w), mx, my)) { net_begin_edit(st); return true; }
        return false;
    }
    for (int i = 0; i < 2; i++)
        if (UiHit(SettingsNetworkChip(x, y, i), mx, my)) {
            st->net_manual = i == 1;
            if (!SettingsNetworkFieldShown(st->net_manual, st->net_focus)) st->net_focus = 3;
            return true;
        }
    for (int f = 0; f < NET_FIELDS; f++)
        if (SettingsNetworkFieldShown(st->net_manual, f) && UiHit(SettingsNetworkBox(st->net_manual, x, y, w, f), mx, my)) { st->net_focus = f; return true; }
    if (UiHit(SettingsNetworkSave(st->net_manual, x, y), mx, my)) { net_save(st); return true; }
    if (UiHit(SettingsNetworkCancel(st->net_manual, x, y), mx, my)) { st->net_edit = false; return true; }
    return false;
}

static void net_key(Settings *st, const KeyEvent *k)
{
    if (k->scancode == KEY_ESC) { st->net_edit = false; return; }
    if (k->scancode == KEY_ENTER && !k->extended) { net_save(st); return; }
    if (k->scancode == KEY_TAB || (k->extended && (k->scancode == KEY_UP || k->scancode == KEY_DOWN))) {
        int d = (k->scancode == KEY_UP || (k->scancode == KEY_TAB && k->shift)) ? -1 : 1, f = st->net_focus;
        do f = (f + d + NET_FIELDS) % NET_FIELDS; while (!SettingsNetworkFieldShown(st->net_manual, f));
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

_Static_assert(NET_IP6_MAX + 9 <= NOVA_WM_SETTINGS_NETWORK_ROWS, "Network visible row capacity");

static void network_row(NovaWmSettingsNetworkInfo *out, const char *label, const char *value)
{
    NovaWmSettingsNetworkRow *row = &out->rows[out->count++];
    strncpy(row->label, label, sizeof(row->label) - 1);
    if (value) strncpy(row->value, value, sizeof(row->value) - 1);
}

static void describe_network(const Settings *st, NovaWmSettingsNetworkInfo *out)
{
    NetStatus ns;
    NetGetStatus(&ns);
    memset(out, 0, sizeof(*out));
    out->state = !ns.present ? NOVA_WM_NET_ABSENT : !ns.link ? NOVA_WM_NET_DOWN :
                 ns.configured ? NOVA_WM_NET_READY : ns.dhcp6 ? NOVA_WM_NET_IPV6 : NOVA_WM_NET_WAITING;
    out->dot = ns.configured || ns.dhcp6 ? 2 : ns.link ? 1 : 0;
    if (!ns.present) return;
    if (st->net_edit) {
        out->editing = true;
        out->manual = st->net_manual;
        out->focus = st->net_focus;
        memcpy(out->fields, st->net_text, sizeof(out->fields));
        strncpy(out->error, st->net_err, sizeof(out->error) - 1);
        return;
    }
    char mac[24], ip[20], mask[20], gw[20], dns[48], d2[20];
    ksnprintf(mac, sizeof(mac), "%02X-%02X-%02X-%02X-%02X-%02X", ns.mac[0], ns.mac[1],
              ns.mac[2], ns.mac[3], ns.mac[4], ns.mac[5]);
    network_row(out, "Adapter", ns.adapter);
    network_row(out, "Physical address (MAC)", mac);
    for (int i = 0; i < ns.ip6_count; i++) {                  /* the DHCPv6 lease (RFC 8415) */
        if (!ns.ip6_dhcp[i]) continue;
        NetIp a6 = { .v6 = true };
        char text[48];
        memcpy(a6.a, ns.ip6[i], 16);
        NetFormatAddr(&a6, text, sizeof(text));
        network_row(out, "IPv6 address (DHCPv6)", text);
    }
    if (ns.dhcp6) {
        char lease[64];
        if (ns.dhcp6_valid == 0xFFFFFFFFu) strcpy(lease, "Does not expire");
        else {
            UINT32 left = ns.dhcp6_valid > ns.dhcp6_age ? ns.dhcp6_valid - ns.dhcp6_age : 0;
            ksnprintf(lease, sizeof(lease), "Expires in %u min %u s (renewed before then)", (unsigned)(left / 60), (unsigned)(left % 60));
        }
        network_row(out, "DHCPv6 lease", lease);
    }
    if (ns.dns_suffix[0]) { network_row(out, "DNS suffix search list", ns.dns_suffix); }
    if (!ns.configured) return;
    NetFormatIp(ns.ip, ip, sizeof(ip));
    NetFormatIp(ns.mask, mask, sizeof(mask));
    NetFormatIp(ns.gw, gw, sizeof(gw));
    if (ns.dns[0]) NetFormatIp(ns.dns[0], dns, sizeof(dns));
    else strcpy(dns, "None");
    if (ns.dns[1]) {
        NetFormatIp(ns.dns[1], d2, sizeof(d2));
        strcat(dns, ", ");
        strcat(dns, d2);
    }
    network_row(out, ns.manual_ip ? "IPv4 address (manual)" : "IPv4 address (DHCP)", ip);
    network_row(out, "Subnet mask", mask);
    network_row(out, "Default gateway", ns.gw ? gw : "None");
    network_row(out, ns.manual_dns ? "DNS servers (manual)" : "DNS servers", dns);
    char roots[48];
    int imported, n = NetRootCount(&imported);
    if (imported) ksnprintf(roots, sizeof(roots), "%d (%d imported)", n, imported);
    else          ksnprintf(roots, sizeof(roots), "%d (Mozilla CA list)", n);
    network_row(out, "Trusted root certificates (HTTPS)", roots);
}

static int page_network(Settings *st, int x, int y, int w)
{
    NovaWmSettingsNetworkInfo network;
    describe_network(st, &network);
    return SettingsPaintNetwork(&network, x, y, w);
}

/* Wi-Fi: the adapter's state, the networks its last scan heard (a scan
 * runs when the page opens and on Refresh), and joining one: choose it
 * (a click, or Up and Down), type its passphrase if it is secured (on a
 * WPA2-Enterprise network a user name and password, or nothing to sign in
 * with the certificate in the personal store), then Connect (or Enter).  Scans and connections run in the background
 * through NovaOS's WDI upper edge (kernel/nt/wdi.c), as netsh wlan's do.
 * Layout shared by set_paint + set_mouse. */
static bool wifi_secured(const WlanBss *b) { return b->privacy || b->rsn_len; }
/* WPA2- or WPA3-Enterprise only (802.1X, AKM 1 or 5, without PSK or SAE): a user name
 * and password (PEAP), or neither when a certificate is in the personal
 * store (EAP-TLS) */
static bool wifi_enterprise(const WlanBss *b)
{
    return (b->akms & ((1u << 1) | (1u << 5))) && !(b->akms & ((1u << 2) | (1u << 8)));
}
static bool wifi_sel_enterprise(const Settings *st)
{
    return st->wifi_sel >= 0 && st->wifi_sel < st->wifi_n && wifi_enterprise(&st->wifi_bss[st->wifi_sel]);
}
static int wifi_row_y(const Settings *st, int y, int i)
{
    return SettingsWifiRowY(y, i, st->wifi_sel, wifi_sel_enterprise(st));
}

static void wifi_scan(Settings *st)
{
    if (st->wifi_job || !WlanCount()) return;
    if (WlanScanStart(0)) st->wifi_job = 1;
}

static void wifi_connect(Settings *st)
{
    if (st->wifi_job || st->wifi_sel < 0 || st->wifi_sel >= st->wifi_n) return;
    const WlanBss *b = &st->wifi_bss[st->wifi_sel];
    bool ent = wifi_enterprise(b);
    if (ent && st->wifi_key[0] && !st->wifi_user[0]) {          /* (PEAP: both) */
        ksnprintf(st->wifi_note, sizeof(st->wifi_note), "Type your user name for \"%s\".", b->ssid);
        st->wifi_field = 0;
        return;
    }
    if (ent && !st->wifi_key[0] && !NetPersonalCount()) {       /* (EAP-TLS needs a certificate) */
        ksnprintf(st->wifi_note, sizeof(st->wifi_note), "Type your user name and password for \"%s\", or import "
                  "your certificate (certutil -importpfx).", b->ssid);
        return;
    }
    if (wifi_secured(b) && !ent && !st->wifi_key[0]) {
        ksnprintf(st->wifi_note, sizeof(st->wifi_note), "Type the network security key for \"%s\".", b->ssid);
        return;
    }
    strcpy(st->wifi_ssid, b->ssid);
    /* (Enterprise: a user name with a password signs in with PEAP; a user
     * name alone, or nothing, with that user's or the newest certificate) */
    if (!WlanConnectStartAs(0, st->wifi_ssid, wifi_secured(b) ? st->wifi_key : NULL,
                            ent && st->wifi_user[0] ? st->wifi_user : NULL)) {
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
    if (WlanConnectStart(0, NULL, NULL)) { st->wifi_job = 3; st->wifi_note[0] = '\0'; }
}

/* A background scan or connection finished: true if the page changed */
static bool wifi_poll(Settings *st)
{
    if (st->wifi_job == 1) {
        int n;
        UINT32 status;
        if (!WlanScanDone(st->wifi_bss, WLAN_MAX_BSS, &n, &status)) return false;
        char chosen[33] = "";
        if (st->wifi_sel >= 0 && st->wifi_sel < st->wifi_n) strcpy(chosen, st->wifi_bss[st->wifi_sel].ssid);
        st->wifi_n = n < 0 ? 0 : n;
        st->wifi_sel = -1;
        for (int i = 0; i < st->wifi_n; i++) if (chosen[0] && !strcmp(st->wifi_bss[i].ssid, chosen)) st->wifi_sel = i;
        if (n < 0) ksnprintf(st->wifi_note, sizeof(st->wifi_note), "The scan failed (0x%08x).", status);
        kprintf("[SETTINGS] Wi-Fi: %d network(s) found\n", st->wifi_n);
        st->wifi_job = 0;
        st->wifi_scanned = true;
        return true;
    }
    if (st->wifi_job == 2 || st->wifi_job == 3) {
        int r;
        UINT32 status;
        if (!WlanConnectDone(&r, &status)) return false;
        const char *s = st->wifi_ssid;
        switch (r) {
        case WLAN_OK:
            if (st->wifi_job == 2) kprintf("[SETTINGS] Wi-Fi: connected to %s\n", s);
            else kprintf("[SETTINGS] Wi-Fi: disconnected\n");
            st->wifi_note[0] = '\0';
            st->wifi_sel = -1;
            break;
        case WLAN_NO_NETWORK:  ksnprintf(st->wifi_note, sizeof(st->wifi_note), "\"%s\" is not in range now.", s); break;
        case WLAN_BAD_KEY:     ksnprintf(st->wifi_note, sizeof(st->wifi_note),
                                         "The network security key isn't correct: \"%s\" did not accept it.", s); break;
        case WLAN_KEY_FORMAT:  strcpy(st->wifi_note, "A WPA2 passphrase is 8 to 63 characters, or 64 hexadecimal "
                                                     "digits; a WPA3 password 8 to 63 characters."); break;
        case WLAN_NEEDS_KEY:   ksnprintf(st->wifi_note, sizeof(st->wifi_note), "Type the network security key for \"%s\".", s);
                               break;
        case WLAN_UNSUPPORTED: ksnprintf(st->wifi_note, sizeof(st->wifi_note), "\"%s\" uses security NovaOS does not "
                                         "support yet (WEP, WPA or WPA3-Enterprise 192-bit).", s); break;
        case WLAN_NEEDS_USER:  ksnprintf(st->wifi_note, sizeof(st->wifi_note), "\"%s\" is an Enterprise network: type your "
                                         "user name and password, or import your certificate (certutil -importpfx).", s);
                               break;
        case WLAN_NO_CERT:     ksnprintf(st->wifi_note, sizeof(st->wifi_note), "There is no certificate for that user "
                                         "in the personal store: type the password too, or import the certificate."); break;
        case WLAN_UNTRUSTED:   ksnprintf(st->wifi_note, sizeof(st->wifi_note), "The sign-in server of \"%s\" has a "
                                         "certificate from a root that is not trusted.", s); break;
        case WLAN_CERT_REFUSED: ksnprintf(st->wifi_note, sizeof(st->wifi_note), "The sign-in server of \"%s\" did not "
                                          "accept your certificate.", s); break;
        default:               ksnprintf(st->wifi_note, sizeof(st->wifi_note), "Can't connect to \"%s\" (0x%08x).", s, status);
        }
        if (r != WLAN_OK) kprintf("[SETTINGS] Wi-Fi: %s\n", st->wifi_note);
        st->wifi_job = 0;
        return true;
    }
    return false;
}

static void describe_wifi(const Settings *st, bool have, const WlanInfo *info, NovaWmSettingsWifiInfo *out)
{
    memset(out, 0, sizeof(*out));
    out->selected = -1;
    strcpy(out->adapter, have && info->description[0] ? info->description : "Wi-Fi");
    if (!have) {
        strcpy(out->state, "No Wi-Fi adapter found");
        return;
    }
    out->flags = NOVA_WM_WIFI_HAVE;
    if (info->connected) out->flags |= NOVA_WM_WIFI_CONNECTED;
    if (st->wifi_scanned) out->flags |= NOVA_WM_WIFI_SCANNED;
    if (st->wifi_job == 2) ksnprintf(out->state, sizeof(out->state), "Connecting to %s...", st->wifi_ssid);
    else if (st->wifi_job == 3) strcpy(out->state, "Disconnecting...");
    else if (info->connected)
        ksnprintf(out->state, sizeof(out->state), "Connected to %s (%s)", info->bss.ssid, info->bss.auth);
    else if (st->wifi_job == 1) strcpy(out->state, "Looking for networks...");
    else strcpy(out->state, "Not connected");

    out->count = (unsigned)(st->wifi_n < NOVA_WM_SETTINGS_WIFI_MAX_ROWS ? st->wifi_n : NOVA_WM_SETTINGS_WIFI_MAX_ROWS);
    if (st->wifi_sel >= 0 && st->wifi_sel < (int)out->count) out->selected = st->wifi_sel;
    for (unsigned i = 0; i < out->count; ++i) {
        const WlanBss *b = &st->wifi_bss[i];
        NovaWmSettingsWifiRow *r = &out->rows[i];
        bool here = info->connected && !strcmp(info->bss.ssid, b->ssid);
        bool secure = wifi_secured(b), enterprise = wifi_enterprise(b);
        r->quality = b->quality;
        if (here) r->flags |= NOVA_WM_WIFI_ROW_CONNECTED;
        if (secure) r->flags |= NOVA_WM_WIFI_ROW_SECURE;
        if ((int)i == out->selected && enterprise) r->flags |= NOVA_WM_WIFI_ROW_ENTERPRISE;
        strcpy(r->name, b->ssid[0] ? b->ssid : "(hidden network)");
        ksnprintf(r->detail, sizeof(r->detail), "%s%s  -  Signal %u%%  -  %s GHz, channel %u",
                  here ? "Connected  -  " : "", secure ? b->auth : "Open", b->quality,
                  b->band == 1 ? "2.4" : b->band == 2 ? "5" : "6", b->channel);
        if ((int)i != out->selected || here) continue;
        if (enterprise) {
            strcpy(out->user, st->wifi_user);
            if (st->wifi_field == 0) out->flags |= NOVA_WM_WIFI_USER_FOCUS;
        }
        if (secure) {
            out->masked_length = (unsigned)strlen(st->wifi_key);
            if (enterprise && !out->masked_length && NetPersonalCount()) out->flags |= NOVA_WM_WIFI_CERTIFICATE;
        }
    }
    if (st->wifi_n > NOVA_WM_SETTINGS_WIFI_MAX_ROWS)
        ksnprintf(out->more, sizeof(out->more), "and %d more", st->wifi_n - NOVA_WM_SETTINGS_WIFI_MAX_ROWS);
    strcpy(out->note, st->wifi_note);
}

static int page_wifi(Settings *st, int x, int y, int w)
{
    bool have = WlanCount() > 0;
    if (have) WlanPeekInfo(0, &st->wifi_info);
    NovaWmSettingsWifiInfo wifi;
    describe_wifi(st, have, &st->wifi_info, &wifi);
    return SettingsPaintWifi(&wifi, x, y, w);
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
    if (!WlanCount()) return;
    if (UiHit(SettingsWifiRefresh(x, y, w), mx, my)) { wifi_scan(st); return; }
    bool connected = st->wifi_info.connected;
    if (connected && UiHit(SettingsWifiDisconnect(x, y, w), mx, my)) { wifi_disconnect(st); return; }
    if (st->wifi_sel >= 0) {
        int row_y = wifi_row_y(st, y, st->wifi_sel);
        bool enterprise = wifi_sel_enterprise(st);
        if (UiHit(SettingsWifiConnect(x, row_y, w, enterprise), mx, my)) { wifi_connect(st); return; }
        if (UiHit(SettingsWifiKey(x, row_y, w, enterprise), mx, my)) { st->wifi_field = 1; return; }
        if (enterprise && UiHit(SettingsWifiUser(x, row_y, w), mx, my)) { st->wifi_field = 0; return; }
    }
    int n = st->wifi_n < NOVA_WM_SETTINGS_WIFI_MAX_ROWS ? st->wifi_n : NOVA_WM_SETTINGS_WIFI_MAX_ROWS;
    for (int i = 0; i < n; i++)
        if (UiHit(RECT(x, wifi_row_y(st, y, i), w, SETTINGS_WIFI_ROW_H - 8), mx, my)) { wifi_choose(st, i == st->wifi_sel ? -1 : i); return; }
}

/* Up and Down choose a network, typing goes to its passphrase (on an
 * Enterprise network to the user name, then after Tab to the password),
 * Enter connects, F5 scans again, Esc lets go (then Up and Down move between
 * pages again); false: not the page's key */
static bool wifi_key(Settings *st, const KeyEvent *k)
{
    int n = st->wifi_n < NOVA_WM_SETTINGS_WIFI_MAX_ROWS ? st->wifi_n : NOVA_WM_SETTINGS_WIFI_MAX_ROWS;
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
    current_locale(cur, sizeof(cur));
    int tz = TzCurrent(), kbd = KbdCurrent();
    if (!strcmp(cur, st->locale) && tz == st->tz && kbd == st->kbd) return false;
    strcpy(st->locale, cur);
    st->tz = tz;
    st->kbd = kbd;
    return true;
}

static bool tick_thumbs(Settings *st)                         /* wallpaper thumbnails made */
{
    UINT32 g = WallpaperThumbsGen();
    if (g == st->thumbs_gen) return false;
    st->thumbs_gen = g;
    return true;
}

static bool tick_printers(Settings *st)
{
    UINT32 generation = um_registry_generation();
    if (generation == st->prn_gen) return false;
    st->prn_gen = generation;
    return true;
}

static bool tick_sound(Settings *st)                          /* a device plugged in or out */
{
    SoundDevs d;
    sound_devs(&d);
    UINT32 signature = sound_sig(&d);
    if (signature == st->sound_sig) return false;
    st->sound_sig = signature;
    return true;
}

static bool tick_wifi(Settings *st)                           /* the first scan; the adapter's state */
{
    if (!st->wifi_scanned && !st->wifi_job) { wifi_scan(st); return st->wifi_job != 0; }
    UINT32 sig = WlanCount() ? 1u : 0;
    if (sig && WlanPeekInfo(0, &st->wifi_info)) {
        const WlanInfo *info = &st->wifi_info;
        sig |= (info->connected ? 2u : 0) ^ ((UINT32)info->bss.quality << 2) ^ ((UINT32)info->bss.ssid[0] << 9);
    } else if (sig) sig = st->sig;                            /* (busy: nothing new to show) */
    if (sig == st->sig) return false;
    st->sig = sig;
    return true;
}

static bool tick_network(Settings *st)                        /* the connection's state */
{
    NetStatus ns;
    NetGetStatus(&ns);
    UINT32 sig = ns.ip ^ ns.gw ^ ns.dns[0] ^ (ns.link ? 1u : 0) ^ (ns.configured ? 2u : 0) ^ (ns.dhcp6 ? 4u : 0) ^
                 ((UINT32)ns.ip6_count << 3) ^ (ns.dhcp6_valid - ns.dhcp6_age) / 60 << 6 ^ (ns.present ? 1u << 30 : 0);
    if (sig == st->sig) return false;
    st->sig = sig;
    return true;
}

static bool tick_display(Settings *st)                        /* a monitor plugged in or out, a mode changed */
{
    int mon = chosen(st);
    DisplayMode m = DisplayHeadMode(mon);
    UINT32 sig = (UINT32)GdiMonitorCount() ^ (UINT32)m.w << 4 ^ (UINT32)m.h << 17 ^ (UINT32)GdiMonitorScale(mon) << 28 ^
                 (UINT32)GdiMonitorDpi(mon) << 20;
    if (sig == st->sig) return false;
    st->sig = sig;
    return true;
}

/* System (its uptime and memory) each second; Storage every five */
static bool tick_live(Settings *st, UINT32 every)
{
    UINT32 now = (UINT32)(sched_ticks() / 100 / every);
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
#define ADD_ROW_H SETTINGS_BACKGROUND_ADD_ROW_H
static const AppId g_preview_apps[] = { APP_EXPLORER, APP_TERMINAL, APP_SETTINGS, APP_FIREFOX, APP_PHOTOS, APP_NOTEPAD };
_Static_assert(sizeof(g_preview_apps) / sizeof(*g_preview_apps) == NOVA_WM_SETTINGS_ICONS_PREVIEWS,
               "Settings Icons preview count");
_Static_assert(ICONSET_MAX + 1 == NOVA_WM_SETTINGS_ICONS_MAX_SETS, "Settings Icons set capacity");

static void hit(Settings *st, GdiRect r, GdiRect c, PHitKind kind, int i, RamNode *node)
{
    if (st->nhits >= PHITS_MAX || !GdiInClip(r)) return;     /* (parts scrolled out of view are not clickable) */
    PHit *h = &st->hits[st->nhits++];
    h->r = RECT(r.x - c.x, r.y - c.y, r.w, r.h);
    h->kind = kind;
    h->i = i;
    h->path[0] = '\0';
    if (node) {
        char p[RAMFS_PATH_MAX];
        RamfsPath(node, p, sizeof(p));
        strncpy(h->path, p[1] == ':' ? p + 2 : p, sizeof(h->path) - 1);
        h->path[sizeof(h->path) - 1] = '\0';
    }
}

/* "name ...... in Downloads  [Add]" */
static void add_row(Settings *st, GdiRect c, int x, int y, int w, RamNode *n, PHitKind kind)
{
    char where[RAMFS_PATH_MAX];
    RamfsPath(n->parent, where, sizeof(where));
    SettingsPaintBackgroundAddRow(x, y, w, n->name, where);
    hit(st, SettingsBackgroundAddButton(x, y, w), c, kind, 0, n);
}

static int background_tab(Settings *st, GdiRect c, int x, int y, int w)
{
    RamNode *pics[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES];
    RamNode *cand[NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES];
    int np = WallpaperList(pics, NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES);
    int nc = WallpaperCandidates(cand, NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES);
    SettingsBackgroundLayout a = SettingsBackgroundLayoutOf(x, y - CHIP_H - 16, w, np, nc);
    const char *cur = WallpaperCurrent();
    GdiTextBold(x, a.theme_y, "Theme", UI_TEXT);
    for (int i = 0; i < DesktopThemeCount(); i++) {
        GdiRect r = SettingsBackgroundThemeRect(&a, (unsigned)i);
        SettingsPaintPersonalizationCard(r, i == DesktopTheme());
        DesktopDrawThemePreview(i, RECT(r.x + 6, r.y + 6, r.w - 12, SETTINGS_THEME_CARD_H - 12));
        GdiTextT(r.x + 10, r.y + SETTINGS_THEME_CARD_H + 2, DesktopThemeName(i), UI_TEXT);
        hit(st, r, c, PH_THEME, i, NULL);
    }
    SettingsPaintBackgroundPictureHeading(&a, !np);
    for (int i = 0; i < np; i++) {
        GdiRect r = SettingsBackgroundPictureRect(&a, (unsigned)i);
        char path[RAMFS_PATH_MAX];
        RamfsPath(pics[i], path, sizeof(path));
        bool active = DesktopAurora() && !strcmp(path + 2, cur);
        SettingsPaintBackgroundPicture(r, pics[i]->name, active, WallpaperThumb(pics[i]));
        hit(st, r, c, PH_PICTURE, 0, pics[i]);
    }
    SettingsPaintBackgroundAddHeading(&a, !nc);
    for (int i = 0; i < nc; i++)
        add_row(st, c, x, a.add_y + 26 + i * ADD_ROW_H, w, cand[i], PH_ADD_PICTURE);
    return a.bottom - y;
}

static int icons_tab(Settings *st, GdiRect c, int x, int y, int w)
{
    RamNode *sets[ICONSET_MAX], *cand[NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES];
    int ns = IconSetList(sets, ICONSET_MAX), nc = IconSetCandidates(cand, NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES);
    SettingsPaintIconsHeader(x, y);
    for (int i = 0; i <= ns; ++i) {
        RamNode *d = i ? sets[i - 1] : NULL;
        const char *name = d ? d->name : "Built-in";
        bool active = d ? !strcmp(IconSetCurrent(), d->name) : !IconSetCurrent()[0];
        GdiRect card = SettingsIconsCardRect(x, y, w, (unsigned)i);
        SettingsPaintIconsCard(card, name, active);
        for (unsigned k = 0; k < NOVA_WM_SETTINGS_ICONS_PREVIEWS; ++k) {
            GdiRect icon = SettingsIconsPreviewRect(card, k);
            IconSetDrawPreview(d, g_preview_apps[k], icon.x, icon.y, icon.w);
        }
        hit(st, card, c, PH_ICONSET, 0, d);
    }
    int add_y = SettingsIconsAddY(y, (unsigned)ns + 1);
    SettingsPaintIconsAddHeading(x, add_y, !nc);
    for (int i = 0; i < nc; ++i)
        add_row(st, c, x, add_y + i * ADD_ROW_H, w, cand[i], PH_ADD_ICONSET);
    return SettingsIconsBodyHeight((unsigned)ns + 1, (unsigned)nc) - CHIP_H - 16;
}

static int page_personalize(Settings *st, GdiRect c, int x, int y, int w)
{
    st->nhits = 0;
    for (int i = 0; i < 2; i++) {
        GdiRect r = SettingsPersonalizationTabRect(x, y, (unsigned)i);
        SettingsPaintPersonalizationTab(r, (unsigned)i, i == st->ptab);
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
        RamNode *n = h->path[0] ? RamfsResolve(NULL, h->path) : NULL;
        switch (h->kind) {
        case PH_TAB:         if (st->ptab != h->i) { st->ptab = h->i; UiScrollTo(&st->sb, 0); } break;
        case PH_THEME:       DesktopSetTheme(h->i); break;
        case PH_PICTURE:     DesktopSetPicture(h->path); break;
        case PH_ADD_PICTURE: {
            char path[RAMFS_PATH_MAX];
            if (n && WallpaperInstall(n, path, sizeof(path))) DesktopSetPicture(path);
            break; }
        case PH_ICONSET:     IconSetChoose(n ? n->name : ""); break;
        case PH_ADD_ICONSET: if (n) IconSetInstall(n); break;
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
 * (welcome.c); tzutil /s NAME in the Terminal sets it too.  The keyboard
 * row's Change opens its keyboard layout page (wm/kbdlayout.c). */
#define INTL_KEY "User\\" UM_USER_SID "\\Control Panel\\International"
static void current_locale(char *out, int cap)
{
    if (!um_registry_get_sz(INTL_KEY, "LocaleName", out, cap) || !out[0]) strcpy(out, "en-US");
}

static void describe_time(NovaWmSettingsTimeInfo *out)
{
    *out = (NovaWmSettingsTimeInfo){0};
    char locale[32];
    current_locale(locale, sizeof(locale));
    for (unsigned i = 0; i < NOVA_WM_SETTINGS_TIME_FORMATS; ++i) {
        const SettingsTimeFormat *format = SettingsTimeFormatAt(i);
        if (strcmp(format->name, locale)) continue;
        out->active_format = i + 1;
        ksnprintf(out->regional, sizeof(out->regional), "%s  (%s)", format->label, locale);
        break;
    }
    if (!out->active_format)
        strncpy(out->regional, locale, sizeof(out->regional) - 1);
    const TzZone *zone = TzAt(TzCurrent());
    if (zone) strncpy(out->zone, zone->display, sizeof(out->zone) - 1);
    strncpy(out->keyboard, KbdName(KbdCurrent()), sizeof(out->keyboard) - 1);
}

static void set_locale(const char *name)
{
    RamNode *exe = RamfsResolve(NULL, "\\Windows\\System32\\intl.exe");
    char cmd[48];
    ksnprintf(cmd, sizeof(cmd), "intl %s", name);
    if (!exe || !UmSpawnDetached(exe, cmd, exe->parent))
        kprintf("[SETTINGS] Cannot start intl.exe: %s\n", exe ? "out of memory" : "not installed");
}

/* -----------------------------------------------------------------------
 * Accounts: Windows 11's Accounts page.  "Your info" (the account signed
 * in: its picture, type, password), then "Other users": each with
 * "Change account type" and "Remove", and "Add account" (Windows' "Create
 * a user for this PC": name, password twice, Standard user or
 * Administrator).  Only an administrator changes other accounts (step
 * 33.2 asks for consent first).  The forms take the keyboard: Tab between
 * the fields, Enter to go on, Esc to cancel.  Clicks go by st->hits.
 * ----------------------------------------------------------------------- */
enum { ACC_NONE, ACC_ADD, ACC_PASSWORD, ACC_PICTURE, ACC_TYPE, ACC_REMOVE };
#define ACC_ROW_H 60

static bool acc_me(UmAccount *a) { return um_account_get(um_session_rid(), a); }
static bool acc_can_manage(void)
{
    UmAccount me;
    return acc_me(&me) && (me.flags & UM_ACCT_ADMIN);
}

static const char *acc_type(const UmAccount *a) { return (a->flags & UM_ACCT_ADMIN) ? "Administrator" : "Standard user"; }

/* The account's picture (a PNG's thumbnail) or its initial in a circle */
static void acc_avatar(const UmAccount *a, int x, int y, int size)
{
    char pic[96];
    RamNode *f = um_account_picture(a->rid, pic, sizeof(pic)) ? RamfsResolve(NULL, pic + 2) : NULL;
    if (f && !f->dir && WallpaperDrawThumb(f, RECT(x, y, size, size))) return;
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
    UmAccount a;
    st->acc_admin = form == ACC_TYPE && um_account_get(rid, &a) && (a.flags & UM_ACCT_ADMIN);
    if (form == ACC_PASSWORD && um_account_get(rid, &a) && !a.password) st->acc_focus = 1;   /* (no current one to type) */
}

static void acc_close(Settings *st, const char *note)
{
    acc_wipe(st);
    st->acc_form = ACC_NONE;
    st->acc_err[0] = 0;
    ksnprintf(st->acc_note, sizeof(st->acc_note), "%s", note ? note : "");
}

/* The form's text fields: their labels, and whether one is shown */
static const char *acc_label(const Settings *st, int f)
{
    if (st->acc_form == ACC_ADD) return f == 0 ? "User name" : f == 1 ? "Password" : "Confirm password";
    return f == 0 ? "Current password" : f == 1 ? "New password" : "Confirm new password";
}
static bool acc_field_shown(const Settings *st, int f)
{
    UmAccount a;
    if (st->acc_form == ACC_ADD) return true;
    if (st->acc_form != ACC_PASSWORD) return false;
    return f || (um_account_get(st->acc_rid, &a) && a.password);
}
static GdiRect acc_box(int x, int y, int w, int f) { return RECT(x + w - 16 - 260, y + 40 + f * 50 + 6, 260, 32); }

static void acc_status(UINT32 st, char *out, int cap, const char *name)
{
    const char *why = st == 0xC0000062u ? "That user name isn't allowed (1-20 characters, none of \" / \\ [ ] : ; | = , + * ? < > @)." :
                      st == 0xC0000063u ? "There is already an account with that name." :
                      st == 0xC0000069u ? "This is the last administrator: another account has to be one first." :
                      st == 0xC0000022u ? "That account is signed in: sign it out first." :
                      st == 0xC000006Cu ? "The password is too long." : NULL;
    if (why) ksnprintf(out, (size_t)cap, "%s", why);
    else ksnprintf(out, (size_t)cap, "Couldn't change %s (status 0x%08X).", name, st);
}

static void acc_submit(Settings *st)
{
    char (*t)[UM_PASSWORD_MAX + 1] = st->acc_text;
    UmAccount a;
    if (st->acc_form == ACC_ADD) {
        if (!um_account_name_ok(t[0])) { acc_status(0xC0000062u, st->acc_err, sizeof(st->acc_err), t[0]); st->acc_focus = 0; return; }
        if (strcmp(t[1], t[2])) { strcpy(st->acc_err, "The passwords don't match."); st->acc_focus = 2; return; }
        UINT32 rid = 0, r = um_account_add(t[0], t[1], st->acc_admin ? UM_ACCT_ADMIN : 0, &rid);
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), t[0]); return; }
        kprintf("[SETTINGS] Added account %s (%s)\n", t[0], st->acc_admin ? "administrator" : "standard user");
        char note[96];
        ksnprintf(note, sizeof(note), "%s can sign in now: Start, your account, %s.", t[0], t[0]);
        acc_close(st, note);
        return;
    }
    if (st->acc_form == ACC_PASSWORD) {
        if (!um_account_get(st->acc_rid, &a)) { acc_close(st, NULL); return; }
        if (a.password && !um_account_check(a.rid, t[0])) { strcpy(st->acc_err, "The current password is incorrect."); st->acc_focus = 0; t[0][0] = 0; return; }
        if (strcmp(t[1], t[2])) { strcpy(st->acc_err, "The passwords don't match."); st->acc_focus = 2; return; }
        UINT32 r = um_account_set_password(a.rid, t[1]);
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), a.name); return; }
        kprintf("[SETTINGS] %s's password %s\n", a.name, t[1][0] ? "changed" : "removed");
        acc_close(st, t[1][0] ? "Your password was changed." : "Your password was removed.");
        return;
    }
    if (st->acc_form == ACC_TYPE) {
        if (!um_account_get(st->acc_rid, &a)) { acc_close(st, NULL); return; }
        UINT32 r = um_account_set_flags(a.rid, (a.flags & ~UM_ACCT_ADMIN) | (st->acc_admin ? UM_ACCT_ADMIN : 0));
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), a.name); return; }
        char note[96];
        ksnprintf(note, sizeof(note), "%s is now %s.", a.name, st->acc_admin ? "an administrator" : "a standard user");
        acc_close(st, note);
        return;
    }
    if (st->acc_form == ACC_REMOVE) {
        if (!um_account_get(st->acc_rid, &a)) { acc_close(st, NULL); return; }
        UINT32 r = um_account_delete(a.rid);
        if (r) { acc_status(r, st->acc_err, sizeof(st->acc_err), a.name); return; }
        um_account_delete_profile(a.rid);                           /* ("Delete account and data") */
        kprintf("[SETTINGS] Removed account %s\n", a.name);
        char note[96];
        ksnprintf(note, sizeof(note), "%s's account and files were removed.", a.name);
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
    enum { ACCOUNT_CHIP_W = 168 };
    for (int i = 0; i < 2; i++) {
        GdiRect r = RECT(x + i * (ACCOUNT_CHIP_W + CHIP_GAP), y, ACCOUNT_CHIP_W, CHIP_H);
        bool on = st->acc_admin == (i == 1);
        GdiRoundRect(r, 6, on ? UI_ACCENT : UI_CARD, GDI_TRANSPARENT);
        GdiTextCenter(r.x, r.y + 8, r.w, kinds[i], on ? GDI_WHITE : UI_TEXT);
        hit(st, r, c, AH_CHIP, i, NULL);
    }
}

static int acc_form(Settings *st, GdiRect c, int x, int y, int w)
{
    UmAccount a;
    bool known = um_account_get(st->acc_rid, &a);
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
        ksnprintf(t, sizeof(t), "Change account type: %s", a.full[0] ? a.full : a.name);
        GdiTextBold(x, y, t, UI_TEXT);
        acc_chips(st, c, x, y + 32);
        GdiTextT(x, y + 32 + CHIP_H + 16, "An administrator can change settings, install programs and manage other accounts.", UI_TEXT2);
        acc_buttons(st, c, x, y + 32 + CHIP_H + 48, "OK");
        return y + 32 + CHIP_H + 48 + 32 + (st->acc_err[0] ? 12 + GDI_FONT_H : 0);
    }
    if (st->acc_form == ACC_REMOVE) {
        char t[64], l[160];
        ksnprintf(t, sizeof(t), "Delete account and data? (%s)", a.name);
        GdiTextBold(x, y, t, UI_TEXT);
        ksnprintf(l, sizeof(l), "Deleting %s's account removes their files from this PC: %s.", a.name, a.profile[0] ? a.profile : "C:\\Users\\...");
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
    UmAccount plain = a;
    char pic[96];
    um_account_picture(a.rid, pic, sizeof(pic));
    GdiFillCircle(x + sz / 2, y + sz / 2 - 6, 26, UI_ACCENT_BG);
    char ini[2] = { plain.name[0] >= 'a' && plain.name[0] <= 'z' ? (char)(plain.name[0] - 32) : plain.name[0], 0 };
    GdiTextCenter(x, y + sz / 2 - 14, sz, ini, GDI_WHITE);
    GdiTextCenter(x, y + sz - 20, sz, "None", UI_TEXT2);
    if (!pic[0]) GdiRoundBorderAlpha(none, 8, UI_ACCENT, 255);
    hit(st, none, c, AH_PIC_NONE, 0, NULL);
    RamNode *pics[24];
    int np = WallpaperList(pics, 24);
    for (int i = 0; i < np; i++) {
        int k = i + 1;
        GdiRect r = RECT(x + (k % cols) * (sz + 12), y + (k / cols) * (sz + 12), sz, sz);
        if (!WallpaperDrawThumb(pics[i], r)) GdiRoundRect(r, 8, UI_HOVER, GDI_TRANSPARENT);
        char path[RAMFS_PATH_MAX];
        RamfsPath(pics[i], path, sizeof(path));
        if (pic[0] && !strcmp(path, pic)) GdiRoundBorderAlpha(r, 8, UI_ACCENT, 255);
        hit(st, r, c, AH_PIC, 0, pics[i]);
    }
    int ey = y + ((np + 1 + cols - 1) / cols) * (sz + 12) + 8;
    GdiRect k = RECT(x, ey, 100, 32);
    UiButton(k, "Cancel", false);
    hit(st, k, c, AH_CANCEL, 0, NULL);
    return ey + 32;
}

static void describe_account_row(const UmAccount *a, NovaWmSettingsAccountRow *row, bool current)
{
    unsigned char initial = (unsigned char)a->name[0];
    row->initial = initial >= 'a' && initial <= 'z' ? initial - 'a' + 'A' : initial;
    strncpy(row->name, a->full[0] ? a->full : a->name, sizeof(row->name) - 1);
    if (current)
        ksnprintf(row->status, sizeof(row->status), "Local account  -  %s  -  %s",
                  acc_type(a), a->password ? "Password set" : "No password");
    else
        ksnprintf(row->status, sizeof(row->status), "%s%s%s", acc_type(a),
                  a->flags & UM_ACCT_DISABLED ? "  -  Disabled" : "",
                  um_session_signed_in(a->rid) ? "  -  Signed in" : "");
}

static RamNode *account_picture_node(UINT32 rid)
{
    char picture[96];
    RamNode *node = um_account_picture(rid, picture, sizeof(picture)) ? RamfsResolve(NULL, picture + 2) : NULL;
    return node && !node->dir ? node : NULL;
}

static bool describe_accounts(const Settings *st, NovaWmSettingsAccountsInfo *p, SettingsAccountIds ids,
                              RamNode *nodes[NOVA_WM_SETTINGS_ACCOUNT_ASSETS])
{
    UmAccount me;
    if (!acc_me(&me)) return false;
    memset(p, 0, sizeof(*p));
    memset(ids, 0, sizeof(SettingsAccountIds));
    memset(nodes, 0, sizeof(*nodes) * NOVA_WM_SETTINGS_ACCOUNT_ASSETS);
    ids[0] = me.rid;
    if (st->acc_form == ACC_PICTURE) {
        if (st->acc_rid != me.rid) return false;
        p->page = NOVA_WM_ACCOUNTS_PICTURES;
        describe_account_row(&me, &p->current, true);
        p->count = WallpaperList(nodes, NOVA_WM_SETTINGS_ACCOUNT_ASSETS);
        char configured[96];
        if (um_account_picture(me.rid, configured, sizeof(configured))) {
            p->picture_selection = UINT32_MAX;
            for (unsigned i = 0; i < p->count; i++) {
                char path[RAMFS_PATH_MAX];
                RamfsPath(nodes[i], path, sizeof(path));
                if (!strcmp(path, configured)) {
                    p->picture_selection = i + 1;
                    break;
                }
            }
        }
        return true;
    }
    if (st->acc_form == ACC_TYPE || st->acc_form == ACC_REMOVE) {
        UmAccount target;
        if (!(me.flags & UM_ACCT_ADMIN) || !um_account_get(st->acc_rid, &target)) return false;
        ids[1] = target.rid;
        bool type = st->acc_form == ACC_TYPE;
        p->page = type ? NOVA_WM_ACCOUNTS_TYPE : NOVA_WM_ACCOUNTS_REMOVE;
        p->admin = type && st->acc_admin;
        strncpy(p->note, st->acc_err, sizeof(p->note) - 1);
        if (type)
            ksnprintf(p->current.name, sizeof(p->current.name), "Change account type: %s",
                      target.full[0] ? target.full : target.name);
        else {
            ksnprintf(p->current.name, sizeof(p->current.name), "Delete account and data? (%s)", target.name);
            ksnprintf(p->explanation, sizeof(p->explanation),
                      "Deleting %s's account removes their files from this PC: %s.", target.name,
                      target.profile[0] ? target.profile : "C:\\Users\\...");
        }
        return true;
    }
    if (st->acc_form) {
        bool add = st->acc_form == ACC_ADD;
        if (add ? !(me.flags & UM_ACCT_ADMIN) : (st->acc_form != ACC_PASSWORD || st->acc_rid != me.rid))
            return false;
        p->page = add ? NOVA_WM_ACCOUNTS_ADD : NOVA_WM_ACCOUNTS_PASSWORD;
        p->fields = add || me.password ? 7 : 6;
        if ((unsigned)st->acc_focus > 2 || !(p->fields & (1u << st->acc_focus))) return false;
        p->focus = st->acc_focus;
        p->admin = add && st->acc_admin;
        strncpy(p->note, st->acc_err, sizeof(p->note) - 1);
        if (add) strncpy(p->user_name, st->acc_text[0], sizeof(p->user_name) - 1);
        for (unsigned i = 0; i < 3; i++) {
            if ((add && !i) || !(p->fields & (1u << i))) continue;
            unsigned dots = 0;
            while (dots < NOVA_WM_SETTINGS_PASSWORD_DOTS && st->acc_text[i][dots]) ++dots;
            p->dots[i] = dots;
        }
        return true;
    }

    nodes[0] = account_picture_node(me.rid);
    p->admin = !!(me.flags & UM_ACCT_ADMIN);
    p->password = me.password;
    strncpy(p->note, st->acc_note, sizeof(p->note) - 1);
    describe_account_row(&me, &p->current, true);
    UmAccount all[NOVA_WM_SETTINGS_ACCOUNT_ROWS];
    int count = um_accounts_list(all, NOVA_WM_SETTINGS_ACCOUNT_ROWS);
    for (int i = 0; i < count; ++i) {
        if (all[i].rid == me.rid) continue;
        describe_account_row(&all[i], &p->others[p->count], false);
        ++p->count;
        ids[p->count] = all[i].rid;
        nodes[p->count] = account_picture_node(all[i].rid);
    }
    return true;
}

typedef struct {
    Settings *settings;
    GdiRect client;
    const uint32_t *ids;
    RamNode *const *nodes;
} AccountsHitContext;

static void accounts_hit(void *context, GdiRect box, enum SettingsAccountAction action, unsigned index)
{
    static const PHitKind kinds[] = {
        [SETTINGS_ACCOUNT_ADD] = AH_ADD, [SETTINGS_ACCOUNT_PASSWORD] = AH_PASSWORD,
        [SETTINGS_ACCOUNT_PICTURE] = AH_PICTURE, [SETTINGS_ACCOUNT_TYPE] = AH_TYPE,
        [SETTINGS_ACCOUNT_REMOVE] = AH_REMOVE, [SETTINGS_ACCOUNT_FIELD] = AH_FIELD,
        [SETTINGS_ACCOUNT_CHIP] = AH_CHIP, [SETTINGS_ACCOUNT_OK] = AH_OK, [SETTINGS_ACCOUNT_CANCEL] = AH_CANCEL,
        [SETTINGS_ACCOUNT_PICTURE_NONE] = AH_PIC_NONE, [SETTINGS_ACCOUNT_PICTURE_CHOICE] = AH_PIC,
    };
    AccountsHitContext *ctx = context;
    unsigned target = index;
    if (action == SETTINGS_ACCOUNT_PASSWORD || action == SETTINGS_ACCOUNT_PICTURE ||
        action == SETTINGS_ACCOUNT_TYPE || action == SETTINGS_ACCOUNT_REMOVE)
        target = ctx->ids[index];
    RamNode *node = action == SETTINGS_ACCOUNT_PICTURE_CHOICE ? ctx->nodes[index] : NULL;
    hit(ctx->settings, box, ctx->client, kinds[action], (int)target, node);
}

static int page_accounts(Settings *st, GdiRect c, int x, int y, int w)
{
    st->nhits = 0;
    NovaWmSettingsAccountsInfo info;
    SettingsAccountIds ids;
    RamNode *nodes[NOVA_WM_SETTINGS_ACCOUNT_ASSETS];
    if (describe_accounts(st, &info, ids, nodes)) {
        const UINT32 *images[NOVA_WM_SETTINGS_ACCOUNT_ASSETS] = {0};
        for (unsigned i = 0; i < NOVA_WM_SETTINGS_ACCOUNT_ASSETS; ++i) {
            GdiRect r = SettingsAccountsImageRect(&info, i, x, y, w);
            if (nodes[i] && GdiInClip(r)) images[i] = WallpaperThumb(nodes[i]);
        }
        AccountsHitContext ctx = {st, c, ids, nodes};
        return SettingsAccountsBody(&info, x, y, w, true, accounts_hit, &ctx, images, NOVA_WM_WALLPAPER_THUMB_WIDTH);
    }
    if (st->acc_form) return acc_form(st, c, x, y, w);
    UmAccount me;
    if (!acc_me(&me)) {
        GdiTextT(x, y, "The account signed in could not be read; sign out and in again.", UI_TEXT2);
        return y + GDI_FONT_H;
    }
    bool admin = me.flags & UM_ACCT_ADMIN;

    /* Your info */
    GdiRoundRect(RECT(x, y, w, 104), 8, UI_CARD, GDI_TRANSPARENT);
    acc_avatar(&me, x + 20, y + 20, 64);
    GdiTextLarge(x + 104, y + 20, me.full[0] ? me.full : me.name, UI_TEXT);
    char sub[96];
    ksnprintf(sub, sizeof(sub), "Local account  -  %s  -  %s", acc_type(&me), me.password ? "Password set" : "No password");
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
    static UmAccount all[16];
    int n = um_accounts_list(all, 16), shown = 0;
    for (int i = 0; i < n; i++) {
        const UmAccount *a = &all[i];
        if (a->rid == me.rid) continue;
        shown++;
        GdiRoundRect(RECT(x, y, w, ACC_ROW_H - 6), 6, UI_CARD, GDI_TRANSPARENT);
        acc_avatar(a, x + 14, y + 9, 36);
        GdiTextT(x + 62, y + 8, a->full[0] ? a->full : a->name, UI_TEXT);
        ksnprintf(sub, sizeof(sub), "%s%s%s", acc_type(a), (a->flags & UM_ACCT_DISABLED) ? "  -  Disabled" : "",
                  um_session_signed_in(a->rid) ? "  -  Signed in" : "");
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
        case AH_PIC_NONE: um_account_set_picture(st->acc_rid, ""); acc_close(st, "Your picture was removed."); break;
        case AH_PIC: {
            char path[RAMFS_PATH_MAX + 2];
            ksnprintf(path, sizeof(path), "C:%s", h->path);
            um_account_set_picture(st->acc_rid, path);
            kprintf("[SETTINGS] Account picture %s\n", path);
            acc_close(st, "Your picture was changed.");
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
    size_t n = strlen(t), cap = st->acc_form == ACC_ADD && st->acc_focus == 0 ? UM_ACCOUNT_NAME_MAX : UM_PASSWORD_MAX;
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
#define PRN_KEY    "Machine\\SYSTEM\\CurrentControlSet\\Control\\Print\\Printers"
#define PRN_DEVICE "User\\" UM_USER_SID "\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Windows"
#define PRN_MAX    NOVA_WM_SETTINGS_PRINTER_MAX
typedef struct { char name[128], port[160], location[96]; UINT32 status; bool pending; } Prn;
static Prn g_prn[PRN_MAX];

static int prn_list(Prn *p, int cap)
{
    int n = 0;
    for (UINT32 i = 0; n < cap; i++) {
        UINT16 w[128];
        int len = um_registry_enum_key(PRN_KEY, i, w, 127, NULL);
        if (len < 0) break;
        if (len > 127) continue;
        Prn *q = &p[n];
        memset(q, 0, sizeof(*q));
        bool ascii = true;
        for (int k = 0; k < len; k++) { if (w[k] < 0x20 || w[k] > 0x7E) ascii = false; q->name[k] = (char)w[k]; }
        if (!ascii) continue;                   /* (the kernel's registry paths are ASCII) */
        char path[300];
        ksnprintf(path, sizeof(path), PRN_KEY "\\%s", q->name);
        um_registry_get_sz(path, "Port", q->port, sizeof(q->port));
        um_registry_get_sz(path, "Location", q->location, sizeof(q->location));
        UINT32 v = 0;
        if (um_registry_get_dword(path, "Status", &v)) q->status = v;
        q->pending = um_registry_get_dword(path, "Pending Setup", &v) && v;
        n++;
    }
    return n;
}

/* The default printer's name (as winspool.drv picks it: "Device", else the first printer) */
static void prn_default(const Prn *p, int n, char *out, int cap)
{
    char dev[300];
    out[0] = '\0';
    if (um_registry_get_sz(PRN_DEVICE, "Device", dev, sizeof(dev))) {
        char *comma = strchr(dev, ',');
        if (comma) *comma = '\0';
        for (int i = 0; i < n; i++) if (!strcmp(p[i].name, dev)) { strncpy(out, dev, (size_t)cap - 1); out[cap - 1] = '\0'; return; }
    }
    if (n) { strncpy(out, p[0].name, (size_t)cap - 1); out[cap - 1] = '\0'; }
}

static void describe_printers(const Settings *st, NovaWmSettingsPrinterInfo *out)
{
    Prn *p = g_prn;
    int n = prn_list(p, PRN_MAX);
    char def[128];
    prn_default(p, n, def, sizeof(def));
    memset(out, 0, sizeof(*out));
    out->count = n;
    out->focused = st->prn_focus;
    strncpy(out->address, st->prn_text, sizeof(out->address) - 1);
    strncpy(out->error, st->prn_err, sizeof(out->error) - 1);
    if (n > NOVA_WM_SETTINGS_PRINTER_ROWS) ksnprintf(out->more, sizeof(out->more), "and %d more", n - NOVA_WM_SETTINGS_PRINTER_ROWS);
    for (int i = 0; i < n && i < NOVA_WM_SETTINGS_PRINTER_ROWS; ++i) {
        NovaWmSettingsPrinterRow *row = &out->rows[i];
        row->primary = !strcmp(p[i].name, def);
        strncpy(row->name, p[i].name, sizeof(row->name) - 1);
        const char *state = p[i].pending ? "Setting up..." : (p[i].status & 0x80) ? "Offline" :
                            (p[i].status & 0x1) ? "Paused" : "Ready";
        const char *where = p[i].location[0] ? p[i].location : strcmp(p[i].port, "PORTPROMPT:") ? p[i].port : "";
        ksnprintf(row->status, sizeof(row->status), "%s%s%s%s", row->primary ? "Default  -  " : "", state,
                  where[0] ? "  -  " : "", where);
    }
}

static int page_printers(Settings *st, int x, int y, int w)
{
    NovaWmSettingsPrinterInfo info;
    describe_printers(st, &info);
    st->prn_gen = um_registry_generation();
    return SettingsPaintPrinters(&info, x, y, w);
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
        ksnprintf(url, sizeof(url), "%s", t);
    } else {
        ksnprintf(url, sizeof(url), strchr(t, '/') ? "ipp://%s" : "ipp://%s/ipp/print", t);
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
        if (k == 1) ksnprintf(name, sizeof(name), "Printer at %s", h);
        else ksnprintf(name, sizeof(name), "Printer at %s (%d)", h, k);
        ksnprintf(path, sizeof(path), PRN_KEY "\\%s", name);
        if (!um_registry_key_exists(path)) break;
    }
    um_registry_set_sz(path, "Name", name);
    um_registry_set_sz(path, "Port", url);
    um_registry_set_sz(path, "Printer Driver", "Microsoft IPP Class Driver");
    um_registry_set_sz(path, "Print Processor", "winprint");
    um_registry_set_sz(path, "Datatype", "RAW");
    um_registry_set_sz(path, "Description", "");
    um_registry_set_sz(path, "Location", "");
    um_registry_set_dword(path, "Attributes", 0x10);         /* PRINTER_ATTRIBUTE_NETWORK */
    um_registry_set_dword(path, "Priority", 1);
    um_registry_set_dword(path, "Pending Setup", 1);         /* (the spooler names it) */
    kprintf("[SETTINGS] Added printer \"%s\" on %s\n", name, url);
    st->prn_text[0] = '\0';
    st->prn_focus = false;
}

static void prn_mouse(Settings *st, int x, int y, int w, int mx, int my)
{
    Prn *p = g_prn;
    int n = prn_list(p, PRN_MAX);
    char def[128];
    prn_default(p, n, def, sizeof(def));
    int ay = SettingsPrinterFormY(y, n);
    st->prn_focus = UiHit(SettingsPrinterAddress(x, ay, w), mx, my);
    if (UiHit(SettingsPrinterAdd(x, ay, w), mx, my)) { prn_add(st); return; }
    for (int i = 0; i < n && i < NOVA_WM_SETTINGS_PRINTER_ROWS; i++) {
        char path[300];
        ksnprintf(path, sizeof(path), PRN_KEY "\\%s", p[i].name);
        bool is_def = !strcmp(p[i].name, def);
        if (!is_def && UiHit(SettingsPrinterDefault(x, y, w, i), mx, my)) {
            char dev[300];
            ksnprintf(dev, sizeof(dev), "%s,winspool,%s", p[i].name, p[i].port);
            um_registry_set_sz(PRN_DEVICE, "Device", dev);
            return;
        }
        if (UiHit(SettingsPrinterRemove(x, y, w, i), mx, my)) {
            um_registry_delete_tree(path);
            if (is_def) um_registry_delete_value(PRN_DEVICE, "Device");
            kprintf("[SETTINGS] Removed printer \"%s\"\n", p[i].name);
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

static void describe_about_version(char version[96])
{
    ksnprintf(version, 96, "Version %s  -  a Windows-compatible OS research project", NovaVersion());
}

static int page_about(int x, int y, int w)
{
    char version[96];
    describe_about_version(version);
    return SettingsPaintAbout(version, x, y, w);
}

/* -----------------------------------------------------------------------
 * The pages, and the frame that shows them
 * ----------------------------------------------------------------------- */

/* Mouse hooks get client coordinates (x, y) and the page's origin (px, py:
 * its content's top left, client-relative) and width; for a page with
 * .hits, y is where the pointer is, for the others where it is in the
 * unscrolled page, which the page's layout functions compute against */
typedef struct {
    const char *name;
    Glyph glyph;
    const char *uri;                 /* its ms-settings: names (space separated) */
    const char *keys;                /* what the search box and Start's search find it by */
    int  (*paint)(Settings *st, GdiRect c, int x, int y, int w);   /* the content's bottom */
    void (*mouse)(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw);
    bool (*key)(Settings *st, const KeyEvent *k);                  /* (pressed keys) true: taken */
    bool (*tick)(Settings *st);
    bool hits;                       /* the page's clicks go by st->hits (recorded as drawn) */
} SetPage;

static int paint_system(Settings *st, GdiRect c, int x, int y, int w)
{
    (void)c;
    NovaWmSettingsSystemInfo info;
    describe_system_info(&info);
    SettingsPaintSystemInfo(&info, x, y, w);
    return SettingsPaintRecovery(x, y, w, st->rec_ask, st->rec_note);
}
static int paint_display(Settings *st, GdiRect c, int x, int y, int w)  { (void)c; return page_display(st, x, y, w); }
static int paint_sound(Settings *st, GdiRect c, int x, int y, int w)    { (void)c; return page_sound(st, x, y, w); }
static int paint_storage(Settings *st, GdiRect c, int x, int y, int w)  { (void)c; (void)st; return page_storage(x, y, w); }
static int paint_network(Settings *st, GdiRect c, int x, int y, int w)  { (void)c; return page_network(st, x, y, w); }
static int paint_wifi(Settings *st, GdiRect c, int x, int y, int w)     { (void)c; return page_wifi(st, x, y, w); }
static int paint_time(Settings *st, GdiRect c, int x, int y, int w)
{
    (void)st; (void)c;
    NovaWmSettingsTimeInfo time;
    describe_time(&time);
    return SettingsPaintTimeInfo(&time, x, y, w);
}
static int paint_firewall(Settings *st, GdiRect c, int x, int y, int w) { (void)c; (void)st; return FirewallPagePaint(x, y, w); }
static int paint_bluetooth(Settings *st, GdiRect c, int x, int y, int w) { (void)c; (void)st; return BluetoothPagePaint(x, y, w); }
static int paint_printers(Settings *st, GdiRect c, int x, int y, int w) { (void)c; return page_printers(st, x, y, w); }
static int paint_about(Settings *st, GdiRect c, int x, int y, int w)    { (void)c; (void)st; return page_about(x, y, w); }
static int paint_apps(Settings *st, GdiRect c, int x, int y, int w)     { (void)c; (void)st; return AppsPagePaint(x, y, w); }

static void mouse_system(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    (void)c;
    if (msg == WM_MOUSE_DOWN) recovery_click(st, x, y, px, py, pw);
}

static void mouse_display(Settings *st, GdiRect c, WmMouseMsg msg, int x, int y, int px, int py, int pw)
{
    if (multi()) {
        /* the arrangement (layout matches page_display) */
        Arr a = arr_of(px, py + SETTINGS_DISPLAY_ARRANGE_Y, pw);
        if (msg == WM_MOUSE_DOWN) {
            for (int i = GdiMonitorCount() - 1; i >= 0; i--) {
                GdiRect r = arr_rect(&a, GdiMonitorRect(i));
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
            GdiRect m = GdiMonitorRect(st->mon);
            if (mx != m.x || my != m.y) DesktopSetMonitorOrigin(st->mon, mx, my, true);
            return;
        }
    }
    if (msg != WM_MOUSE_DOWN) return;
    /* resolution chips, then the DPI chips (layout matches page_display) */
    int cols = SettingsDisplayColumns(pw);
    int mon0 = chosen(st), dy = py + dpi_chips_dy(mon0, pw);
    if (GdiMonitorScale(mon0) >= 2 && y >= dy && y < dy + CHIP_H && x >= px &&
        (x - px) % (CHIP_W + CHIP_GAP) < CHIP_W && (x - px) / (CHIP_W + CHIP_GAP) < 2) {
        DesktopSetMonitorDpi(mon0, (x - px) / (CHIP_W + CHIP_GAP) ? 192 : 96, true);
        return;
    }
    int my = py + modes_dy();
    if (x < px || y < my) return;
    int col = (x - px) / (CHIP_W + CHIP_GAP), r = (y - my) / (CHIP_H + CHIP_GAP);
    if (col >= cols || (x - px) % (CHIP_W + CHIP_GAP) >= CHIP_W || (y - my) % (CHIP_H + CHIP_GAP) >= CHIP_H) return;
    DisplayMode m;
    int mon = chosen(st);
    if (!DisplayHeadModeAt(mon, r * cols + col, &m)) return;
    if (DesktopSetHeadMode(mon, m.w, m.h)) DesktopSaveHeadMode(mon, m.w, m.h);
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
    if (UiHit(SettingsTimeChangeButton(px, py + SETTINGS_TIME_ZONE_Y, pw), x, y)) {
        WelcomeTimeZone();
        return;
    }
    if (UiHit(SettingsTimeChangeButton(px, py + SETTINGS_TIME_KEYBOARD_Y, pw), x, y)) {
        WelcomeKeyboard();
        return;
    }
    int cols = SettingsTimeColumns(pw), ly = py + SETTINGS_TIME_FORMATS_Y;
    if (x < px || y < ly) return;
    int col = (x - px) / (SETTINGS_TIME_CHIP_W + CHIP_GAP), row = (y - ly) / (CHIP_H + CHIP_GAP);
    if (col >= cols || (x - px) % (SETTINGS_TIME_CHIP_W + CHIP_GAP) >= SETTINGS_TIME_CHIP_W ||
        (y - ly) % (CHIP_H + CHIP_GAP) >= CHIP_H) return;
    const SettingsTimeFormat *format = SettingsTimeFormatAt((unsigned)(row * cols + col));
    if (format) set_locale(format->name);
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

/* (Start's search lists these too: desktop.c asks SettingsPageName/Keys) */
static const SetPage g_pages[] = {
    [SETTINGS_SYSTEM] = { "System", GL_PC, "system recovery",
        "system about pc processor memory uptime recovery reset advanced startup safe mode",
        paint_system, mouse_system, NULL, tick_system, false },
    [SETTINGS_BLUETOOTH] = { "Bluetooth & devices", GL_BLUETOOTH, "bluetooth connecteddevices devices",
        "bluetooth devices device pair pairing mouse keyboard headset headphones wireless add remove",
        paint_bluetooth, mouse_bluetooth, key_bluetooth, tick_bluetooth, false },
    [SETTINGS_DISPLAY] = { "Display", GL_WINDOWS, "display screenrotation",
        "display screen resolution scale monitor dpi arrange multiple displays adapter",
        paint_display, mouse_display, NULL, tick_display, false },
    [SETTINGS_SOUND] = { "Sound", GL_SPEAKER, "sound sound-devices apps-volume",
        "sound audio speakers headphones headset microphone output input device usb volume",
        paint_sound, mouse_sound, NULL, tick_sound, false },
    [SETTINGS_PERSONALIZE] = { "Personalization", GL_PICTURES,
        "personalization personalization-background personalization-colors themes",
        "personalization wallpaper background theme colors icons icon set picture",
        page_personalize, mouse_personalize, NULL, tick_thumbs, true },
    [SETTINGS_APPS] = { "Apps", GL_CODE, "appsfeatures installed-apps appsforwebsites",
        "apps installed uninstall remove programs packages msix appx store features",
        paint_apps, mouse_apps, key_apps, tick_apps, false },
    [SETTINGS_STORAGE] = { "Storage", GL_FOLDER, "storagesense savelocations",
        "storage disk drive space memory ram",
        paint_storage, NULL, NULL, tick_storage, false },
    [SETTINGS_NETWORK] = { "Network", GL_NETWORK, "network network-status network-ethernet network-advancedsettings",
        "network ethernet internet ip dns certificates dhcp gateway adapter",
        paint_network, mouse_network, key_network, tick_network, false },
    [SETTINGS_WIFI] = { "Wi-Fi", GL_NETWORK, "network-wifi network-wifisettings availablenetworks",
        "wi-fi wifi wireless wlan networks ssid connect join",
        paint_wifi, mouse_wifi, wifi_key, tick_wifi, false },
    [SETTINGS_FIREWALL] = { "Firewall", GL_SHIELD, "windowsdefender network-firewall",
        "firewall network security protection public private profile allow app port rule",
        paint_firewall, mouse_firewall, NULL, tick_firewall, false },
    [SETTINGS_ACCOUNTS] = { "Accounts", GL_PERSON, "accounts yourinfo otherusers signinoptions",
        "accounts users user add other family password sign in picture administrator switch",
        page_accounts, mouse_accounts, key_accounts, tick_thumbs, true },
    [SETTINGS_TIME_LANGUAGE] = { "Time & language", GL_GEAR, "dateandtime regionformatting regionlanguage keyboard",
        "time language region regional format locale date number currency zone keyboard layout",
        paint_time, mouse_time, NULL, tick_time_language, false },
    [SETTINGS_PRINTERS] = { "Printers", GL_PRINTER, "printers",
        "printers printing printer scanner ipp default add network",
        paint_printers, mouse_printers, key_printers, tick_printers, false },
    [SETTINGS_ABOUT] = { "About", GL_NOVA, "about",
        "about version fonts licence",
        paint_about, NULL, NULL, NULL, false },
};
#define N_PAGES ((int)(sizeof(g_pages) / sizeof(g_pages[0])))

int SettingsPageCount(void) { return N_PAGES; }
const char *SettingsPageName(int page) { return page >= 0 && page < N_PAGES ? g_pages[page].name : ""; }
const char *SettingsPageKeys(int page) { return page >= 0 && page < N_PAGES ? g_pages[page].keys : ""; }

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
        if (n && !ci_has(g_pages[page].name, q, n) && !ci_has(g_pages[page].keys, q, n)) return false;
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

/* The page named by @uri ("ms-settings:display", "display", "Wi-Fi"), or -1 */
static int page_by_uri(const char *uri)
{
    if (!strncmp(uri, "ms-settings:", 12) || !strncmp(uri, "MS-SETTINGS:", 12)) uri += 12;
    size_t n = 0;
    while (uri[n] && uri[n] != '?' && uri[n] != '#' && uri[n] != ' ') n++;
    if (!n) return SETTINGS_SYSTEM;                           /* (ms-settings: alone: Windows' home page) */
    for (int i = 0; i < N_PAGES; i++) {
        const char *u = g_pages[i].uri;
        while (*u) {                                          /* one of its ms-settings: names */
            size_t k = 0;
            while (u[k] && u[k] != ' ') k++;
            bool same = k == n;
            for (size_t j = 0; same && j < n; j++) same = (u[j] | 0x20) == (uri[j] | 0x20);
            if (same) return i;
            u += k;
            while (*u == ' ') u++;
        }
        const char *nm = g_pages[i].name;                     /* its name */
        bool same = strlen(nm) == n;
        for (size_t j = 0; same && j < n; j++) same = (nm[j] | 0x20) == (uri[j] | 0x20);
        if (same) return i;
    }
    return -1;
}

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
        UiScrollSet(&st->sb, 0, st->sb.page);
        UiScrollTo(&st->sb, 0);
    }
    if (log) kprintf("[SETTINGS] Page: %s\n", g_pages[page].name);
}

_Static_assert(N_PAGES <= NOVA_WM_SETTINGS_MAX_NAV, "Settings navigation capacity");

static void describe_navigation(const Settings *st, GdiRect c, const SettingsFrame *f,
                                UiScroll *bar, NovaWmSettingsNavigation *out)
{
    int vis[N_PAGES], n = nav_list(st, vis), top = SettingsNavTop(f);
    UiScrollSet(bar, n * SETTINGS_ITEM_H + 8, c.h - top);
    GdiRect r = RECT(f->side - 1 - UI_SB_W, top, UI_SB_W, c.h - top);
    if (!out) {
        UiScrollDescribe(bar, r, NULL);
        return;
    }

    *out = (NovaWmSettingsNavigation){ .count = (uint32_t)n, .find = st->find };
    strncpy(out->query, st->query, sizeof(out->query) - 1);
    for (int i = 0; i < n; i++) {
        int page = vis[i];
        NovaWmSettingsNavRow *row = &out->rows[i];
        row->glyph = (uint32_t)g_pages[page].glyph;
        row->current = page == st->page;
        strncpy(row->label, g_pages[page].name, sizeof(row->label) - 1);
    }
    UiScrollDescribe(bar, r, &out->bar);
}

static void sidebar(Settings *st, GdiRect c, const SettingsFrame *f)
{
    NovaWmSettingsNavigation nav;
    describe_navigation(st, c, f, &st->nb, &nav);
    SettingsPaintSidebar(&nav, c, f);
}

static void set_paint(WND *w)
{
    Settings *st = w->user;
    GdiRect c = WmClientRect(w);
    SettingsFrame f = SettingsFrameOf(c);
    if (st->page < 0 || st->page >= N_PAGES) st->page = SETTINGS_SYSTEM;
    const SetPage *pg = &g_pages[st->page];

    sidebar(st, c, &f);
    GdiTextLarge(c.x + f.px, c.y + 20, pg->name, UI_TEXT);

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
    if (st->sb.pos != pos) WmInvalidate();                    /* (it got shorter: drawn again in range) */
    UiScrollDraw(&st->sb, RECT(c.w - UI_SB_W, f.view.y, UI_SB_W, f.view.h), c);
    if (st->check) { st->check_drawn = st->check; st->check_bottom = bottom - top; }
}

bool SettingsIsWindow(const WND *w)
{
    return w && w->app == APP_SETTINGS && w->on_paint == set_paint && w->user;
}

uint32_t SettingsScenePaintOperation(const WND *w)
{
    if (!SettingsIsWindow(w)) return 0;
    const Settings *st = w->user;
    if (st->check) return 0;
    switch (st->page) {
    case SETTINGS_PERSONALIZE:
        return st->ptab ? NOVA_WM_SCENE_SETTINGS_ICONS : NOVA_WM_SCENE_SETTINGS_BACKGROUND;
    case SETTINGS_SYSTEM: return NOVA_WM_SCENE_SETTINGS_SYSTEM;
    case SETTINGS_DISPLAY: return NOVA_WM_SCENE_SETTINGS_DISPLAY;
    case SETTINGS_SOUND: return NOVA_WM_SCENE_SETTINGS_SOUND;
    case SETTINGS_STORAGE: return NOVA_WM_SCENE_SETTINGS_STORAGE;
    case SETTINGS_TIME_LANGUAGE: return NOVA_WM_SCENE_SETTINGS_TIME_LANGUAGE;
    case SETTINGS_ABOUT: return NOVA_WM_SCENE_SETTINGS_ABOUT;
    case SETTINGS_APPS: return NOVA_WM_SCENE_SETTINGS_APPS;
    case SETTINGS_PRINTERS: return NOVA_WM_SCENE_SETTINGS_PRINTERS;
    case SETTINGS_NETWORK: return NOVA_WM_SCENE_SETTINGS_NETWORK;
    case SETTINGS_WIFI: return NOVA_WM_SCENE_SETTINGS_WIFI;
    case SETTINGS_FIREWALL: return NOVA_WM_SCENE_SETTINGS_FIREWALL;
    case SETTINGS_BLUETOOTH: return NOVA_WM_SCENE_SETTINGS_BLUETOOTH;
    case SETTINGS_ACCOUNTS: return NOVA_WM_SCENE_SETTINGS_ACCOUNTS;
    default: return 0;
    }
}

static bool system_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_SYSTEM && !st->check;
}

static int describe_page_scroll(UiScroll *bar, GdiRect c, const SettingsFrame *f, int body_height, NovaWmScrollPaint *out)
{
    UiScrollSet(bar, bar->max, f->view.h);
    int pos = bar->pos;
    int height = f->py - f->view.y + body_height + 24;
    UiScrollSet(bar, height, f->view.h);
    UiScrollDescribe(bar, RECT(c.w - UI_SB_W, f->view.y, UI_SB_W, f->view.h), out);
    return pos;
}

bool SettingsDescribeSystemPaint(const WND *w, uint64_t generation, uint32_t scale, NovaWmSettingsSystemPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!system_paint_allowed(w, c)) return false;

    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    *out = (NovaWmSettingsSystemPaint){ .generation = generation, .width = c.w, .height = c.h, .scale = scale };
    describe_navigation(st, c, &f, &nav, &out->navigation);
    out->recovery_confirm = st->rec_ask;
    strncpy(out->recovery_note, st->rec_note, sizeof(out->recovery_note) - 1);
    out->content_pos = describe_page_scroll(&content, c, &f, SettingsSystemBodyHeight(st->rec_note[0] != 0),
                                            &out->content_bar);
    describe_system_info(&out->system);
    return true;
}

bool SettingsCommitSystemPaint(WND *w)
{
    if (!w) return false;
    GdiRect c = WmClientRect(w);
    if (!system_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsSystemBodyHeight(st->rec_note[0] != 0), NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

_Static_assert(DISPLAY_MAX_MODES <= NOVA_WM_SETTINGS_DISPLAY_MAX_MODES, "Settings display mode capacity");
_Static_assert(GDI_MAX_MONITORS <= NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS, "Settings display head capacity");

static bool display_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    int heads = GdiMonitorCount();
    return st->page == SETTINGS_DISPLAY && !st->check &&
           heads > 0 && heads <= NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS && heads == DisplayHeadCount() &&
           (heads > 1 || GdiMonitorScale(0) == GdiScale());
}

static bool describe_display(const Settings *st, GdiRect client, const SettingsFrame *f, NovaWmSettingsDisplayInfo *out)
{
    int mon = chosen(st), count = DisplayHeadModeCount(mon), heads = GdiMonitorCount();
    const char *driver = DisplayDriverName(), *adapter = DisplayAdapterName();
    if (count < 0 || count > NOVA_WM_SETTINGS_DISPLAY_MAX_MODES || !driver ||
        strlen(driver) >= sizeof(out->driver) || (adapter && strlen(adapter) >= sizeof(out->adapter)))
        return false;

    int scale = GdiMonitorScale(mon);
    DisplayMode current = DisplayHeadMode(mon);
    memset(out, 0, sizeof(*out));
    out->mode_count = (uint32_t)count;
    out->dpi = scale == 2 ? (uint32_t)GdiMonitorDpi(mon) : 0;
    if (scale == 2 && out->dpi != 96 && out->dpi != 192) return false;
    out->flags = DisplayCanFlip() ? NOVA_WM_SETTINGS_DISPLAY_PAGE_FLIP : 0;
    strcpy(out->driver, driver);
    if (adapter) {
        out->flags |= NOVA_WM_SETTINGS_DISPLAY_ADAPTER;
        strcpy(out->adapter, adapter);
    }
    if (heads > 1) {
        out->head_count = (uint32_t)heads;
        out->selected_head = (uint32_t)mon;
        Arr a = arr_of(0, SETTINGS_DISPLAY_ARRANGE_Y, f->pw);
        if (st->drag && mon > 0) out->flags |= NOVA_WM_SETTINGS_DISPLAY_DRAG;
        for (int i = 0; i < heads; ++i) {
            GdiRect r = arr_rect(&a, GdiMonitorRect(i));
            if ((out->flags & NOVA_WM_SETTINGS_DISPLAY_DRAG) && i == mon) {
                r.x = st->drag_x - client.x - f->px;
                r.y = st->drag_y - client.y - f->py;
            }
            out->heads[i] = (NovaWmSettingsDisplayHead){ r.x, r.y, r.w, r.h };
        }
        GdiRect r = GdiMonitorRect(mon);
        const char *name = DisplayHeadName(mon);
        ksnprintf(out->selected_label, sizeof(out->selected_label), "Display %d%s",
                  mon + 1, mon == 0 ? " (main display)" : "");
        ksnprintf(out->resolution, sizeof(out->resolution), "%d x %d, %d%%, at (%d, %d) - %s",
                  current.w, current.h, scale * 100, r.x, r.y, name ? name : "");
    } else {
        ksnprintf(out->resolution, sizeof(out->resolution), "%d x %d", current.w, current.h);
        ksnprintf(out->scale, sizeof(out->scale), "%d%% (desktop %d x %d)", scale * 100, GdiScreenW(), GdiScreenH());
    }
    for (int i = 0; i < count; i++) {
        DisplayMode mode;
        if (!DisplayHeadModeAt(mon, i, &mode)) return false;
        NovaWmSettingsResolution *chip = &out->modes[i];
        chip->active = mode.w == current.w && mode.h == current.h;
        ksnprintf(chip->text, sizeof(chip->text), "%d x %d", mode.w, mode.h);
    }
    return true;
}

bool SettingsDescribeDisplayPaint(const WND *w, uint64_t generation, uint32_t scale, NovaWmSettingsDisplayPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!display_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    memset(out, 0, sizeof(*out));
    if (!describe_display(st, c, &f, &out->display)) return false;
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsDisplayBodyHeight(&out->display, f.pw);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    return true;
}

bool SettingsCommitDisplayPaint(WND *w)
{
    if (!w) return false;
    GdiRect c = WmClientRect(w);
    if (!display_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    NovaWmSettingsDisplayInfo display;
    if (!describe_display(st, c, &f, &display)) return false;
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsDisplayBodyHeight(&display, f.pw), NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool sound_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_SOUND && !st->check;
}

bool SettingsDescribeSoundPaint(const WND *w, uint64_t generation, uint32_t scale,
                                NovaWmSettingsSoundPaint *out, uint32_t *device_signature)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!sound_paint_allowed(w, c)) return false;

    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    SoundDevs devices;
    sound_devs(&devices);
    *out = (NovaWmSettingsSoundPaint){ .generation = generation, .width = c.w, .height = c.h, .scale = scale };
    describe_sound(&devices, &out->sound);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsSoundBodyHeight(&out->sound);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    if (device_signature) *device_signature = sound_sig(&devices);
    return true;
}

bool SettingsCommitSoundPaint(WND *w, const NovaWmSettingsSoundPaint *p, uint32_t device_signature)
{
    if (!w || !p || !p->generation) return false;
    GdiRect c = WmClientRect(w);
    if (!sound_paint_allowed(w, c) || p->width != c.w || p->height != c.h ||
        p->scale != (uint32_t)GdiScale() ||
        p->sound.output_count > NOVA_WM_SETTINGS_SOUND_DEVICES ||
        p->sound.input_count > NOVA_WM_SETTINGS_SOUND_DEVICES)
        return false;

    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsSoundBodyHeight(&p->sound), NULL);
    st->sound_sig = device_signature;
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool storage_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_STORAGE && !st->check;
}

bool SettingsDescribeStoragePaint(const WND *w, uint64_t generation, uint32_t scale, NovaWmSettingsStoragePaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!storage_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    describe_navigation(st, c, &f, &nav, &out->navigation);
    out->content_pos = describe_page_scroll(&content, c, &f, SETTINGS_STORAGE_BODY_H, &out->content_bar);
    describe_storage(&out->storage, f.pw);
    return out->storage.disk_fill <= (uint32_t)(f.pw - 32) &&
           out->storage.memory.fill <= (uint32_t)(f.pw - 32);
}

bool SettingsStoragePaintMatches(const NovaWmSettingsStoragePaint *sealed, const NovaWmSettingsStoragePaint *live)
{
    if (!sealed || !live) return false;
    size_t bytes = offsetof(NovaWmSettingsStoragePaint, storage) + offsetof(NovaWmSettingsStorageInfo, memory);
    return !memcmp(sealed, live, bytes) && sealed->storage.memory.reserved == live->storage.memory.reserved;
}

bool SettingsCommitStoragePaint(WND *w)
{
    if (!w) return false;
    GdiRect c = WmClientRect(w);
    if (!storage_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SETTINGS_STORAGE_BODY_H, NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

_Static_assert(RAMFS_NAME_MAX == NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP, "Settings Background name capacity");
_Static_assert(RAMFS_PATH_MAX == NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP, "Settings Background path capacity");

static bool background_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_PERSONALIZE && !st->ptab && !st->check;
}

bool SettingsDescribeBackgroundPaint(const WND *w, uint64_t generation, uint32_t scale,
                                     NovaWmSettingsBackgroundPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!background_paint_allowed(w, c) || WallpaperAdoptionPending()) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    out->theme = (uint32_t)DesktopTheme();
    if (out->theme >= NOVA_WM_WALLPAPER_THEME_COUNT) return false;
    if (WallpaperDescribeAdopted(&out->aurora) && !SettingsBackgroundAssetBytes(out, 0))
        return false;

    RamNode *pics[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES];
    RamNode *cand[NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES];
    out->pictures = (uint32_t)WallpaperList(pics, NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES);
    out->candidates = (uint32_t)WallpaperCandidates(cand, NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES);
    const char *cur = WallpaperCurrent();
    for (unsigned i = 0; i < out->pictures; i++) {
        NovaWmSettingsBackgroundPicture *pic = &out->picture[i];
        char path[RAMFS_PATH_MAX];
        RamfsPath(pics[i], path, sizeof(path));
        strcpy(pic->name, pics[i]->name);
        pic->active = DesktopAurora() && !strcmp(path + 2, cur);
        pic->thumbnail = WallpaperThumb(pics[i]) != NULL;
    }
    for (unsigned i = 0; i < out->candidates; i++) {
        strcpy(out->candidate[i].name, cand[i]->name);
        RamfsPath(cand[i]->parent, out->candidate[i].folder, sizeof(out->candidate[i].folder));
    }
    SettingsBackgroundLayout a = SettingsBackgroundLayoutOf(0, 0, f.pw, out->pictures, out->candidates);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    out->content_pos = describe_page_scroll(&content, c, &f, a.bottom, &out->content_bar);
    return !WallpaperAdoptionPending();
}

bool SettingsCopyBackgroundAsset(const WND *w, const NovaWmSettingsBackgroundPaint *p,
                                  unsigned slot, size_t offset, void *out, size_t bytes)
{
    if (!w || !p || !p->generation || !out || !bytes || bytes > NOVA_WM_WALLPAPER_SLICE_MAX ||
        ((offset | bytes) % sizeof(UINT32)))
        return false;
    size_t total = SettingsBackgroundAssetBytes(p, slot);
    GdiRect c = WmClientRect(w);
    if (offset >= total || bytes > total - offset || !background_paint_allowed(w, c) ||
        c.w != p->width || c.h != p->height || p->scale != (uint32_t)GdiScale() || WallpaperAdoptionPending())
        return false;
    if (!slot) return WallpaperCopyAdopted(&p->aurora, offset, out, bytes);

    RamNode *pics[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES];
    unsigned count = (unsigned)WallpaperList(pics, NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES);
    if (slot > count || strncmp(pics[slot - 1]->name, p->picture[slot - 1].name, sizeof(p->picture[0].name)))
        return false;
    const UINT32 *pixels = WallpaperThumb(pics[slot - 1]);
    if (!pixels) return false;
    memcpy(out, (const UINT8 *)pixels + offset, bytes);
    return true;
}

bool SettingsCommitBackgroundPaint(WND *w, const NovaWmSettingsBackgroundPaint *p)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!background_paint_allowed(w, c) || c.w != p->width || c.h != p->height ||
        p->scale != (uint32_t)GdiScale())
        return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    RamNode *pics[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES];
    RamNode *cand[NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES];
    unsigned np = (unsigned)WallpaperList(pics, NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES);
    unsigned nc = (unsigned)WallpaperCandidates(cand, NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES);
    if (np != p->pictures || nc != p->candidates) return false;

    int x = c.x + f.px, y = c.y + f.py - p->content_pos;
    SettingsBackgroundLayout a = SettingsBackgroundLayoutOf(x, y, f.pw, np, nc);
    UiScroll content = st->sb;
    int pos = describe_page_scroll(&content, c, &f, a.bottom - y, NULL);
    if (pos != p->content_pos) return false;

    GdiRect saved = GdiClipRect(), view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    GdiResetClip();
    if (GdiInClip(view)) {
        GdiSetClip(view);
        st->nhits = 0;
        for (int i = 0; i < 2; i++)
            hit(st, SettingsPersonalizationTabRect(x, y, (unsigned)i), c, PH_TAB, i, NULL);
        for (int i = 0; i < DesktopThemeCount(); i++)
            hit(st, SettingsBackgroundThemeRect(&a, (unsigned)i), c, PH_THEME, i, NULL);
        for (unsigned i = 0; i < np; i++)
            hit(st, SettingsBackgroundPictureRect(&a, i), c, PH_PICTURE, 0, pics[i]);
        for (unsigned i = 0; i < nc; i++)
            hit(st, SettingsBackgroundAddButton(x, a.add_y + 26 + (int)i * ADD_ROW_H, f.pw),
                c, PH_ADD_PICTURE, 0, cand[i]);
    }
    GdiSetClip(saved);
    describe_navigation(st, c, &f, &st->nb, NULL);
    st->sb = content;
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool icons_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_PERSONALIZE && st->ptab == 1 && !st->check;
}

bool SettingsDescribeIconsPaint(const WND *w, uint64_t generation, uint32_t scale, NovaWmSettingsIconsPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!icons_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;

    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    RamNode *sets[ICONSET_MAX], *cand[NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES];
    out->sets = (unsigned)IconSetList(sets, ICONSET_MAX) + 1;
    out->candidates = (unsigned)IconSetCandidates(cand, NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES);
    const char *current = IconSetCurrent();
    for (unsigned i = 0; i < out->sets; ++i) {
        RamNode *d = i ? sets[i - 1] : NULL;
        NovaWmSettingsIconSet *set = &out->set[i];
        strcpy(set->name, d ? d->name : "Built-in");
        set->active = d ? !strcmp(current, d->name) : !current[0];
        for (unsigned k = 0; k < NOVA_WM_SETTINGS_ICONS_PREVIEWS; ++k)
            IconSetDescribePreview(d, g_preview_apps[k], NOVA_WM_SETTINGS_ICONS_SIDE, (int)scale, &set->preview[k], NULL);
    }
    for (unsigned i = 0; i < out->candidates; ++i) {
        strcpy(out->candidate[i].name, cand[i]->name);
        RamfsPath(cand[i]->parent, out->candidate[i].folder, sizeof(out->candidate[i].folder));
    }
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsIconsBodyHeight(out->sets, out->candidates);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    return true;
}

bool SettingsCopyIconsAsset(const WND *w, const NovaWmSettingsIconsPaint *p,
                            unsigned slot, UINT32 *pixels, size_t bytes)
{
    if (!w || !p || !p->generation || !pixels || !bytes || bytes != SettingsIconsAssetBytes(p, slot))
        return false;
    GdiRect c = WmClientRect(w);
    if (!icons_paint_allowed(w, c) || p->width != c.w || p->height != c.h || p->scale != (uint32_t)GdiScale())
        return false;

    unsigned set = slot / NOVA_WM_SETTINGS_ICONS_PREVIEWS, k = slot % NOVA_WM_SETTINGS_ICONS_PREVIEWS;
    RamNode *sets[ICONSET_MAX];
    unsigned count = (unsigned)IconSetList(sets, ICONSET_MAX);
    if (!set || set > count || strcmp(sets[set - 1]->name, p->set[set].name)) return false;
    NovaWmIconPaint current;
    IconSetDescribePreview(sets[set - 1], g_preview_apps[k], NOVA_WM_SETTINGS_ICONS_SIDE, (int)p->scale,
                           &current, pixels);
    return !memcmp(&current, &p->set[set].preview[k], sizeof(current));
}

bool SettingsCommitIconsPaint(WND *w, const NovaWmSettingsIconsPaint *p)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!icons_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    RamNode *sets[ICONSET_MAX], *cand[NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES];
    unsigned ns = (unsigned)IconSetList(sets, ICONSET_MAX) + 1;
    unsigned nc = (unsigned)IconSetCandidates(cand, NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES);
    if (ns != p->sets || nc != p->candidates) return false;
    UiScroll content = st->sb;
    int pos = describe_page_scroll(&content, c, &f, SettingsIconsBodyHeight(ns, nc), NULL);
    if (pos != p->content_pos) return false;

    GdiRect saved = GdiClipRect(), view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    GdiResetClip();
    if (GdiInClip(view)) {
        int x = c.x + f.px, y = c.y + f.py - pos;
        GdiSetClip(view);
        st->nhits = 0;
        for (unsigned i = 0; i < 2; ++i)
            hit(st, SettingsPersonalizationTabRect(x, y, i), c, PH_TAB, (int)i, NULL);
        y += CHIP_H + 16;
        for (unsigned i = 0; i < ns; ++i)
            hit(st, SettingsIconsCardRect(x, y, f.pw, i), c, PH_ICONSET, 0, i ? sets[i - 1] : NULL);
        int add_y = SettingsIconsAddY(y, ns);
        for (unsigned i = 0; i < nc; ++i)
            hit(st, SettingsBackgroundAddButton(x, add_y + (int)i * ADD_ROW_H, f.pw), c,
                PH_ADD_ICONSET, 0, cand[i]);
    }
    GdiSetClip(saved);
    describe_navigation(st, c, &f, &st->nb, NULL);
    st->sb = content;
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool about_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_ABOUT && !st->check;
}

bool SettingsDescribeAboutPaint(const WND *w, uint64_t generation, uint32_t scale, NovaWmSettingsAboutPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!about_paint_allowed(w, c)) return false;

    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    *out = (NovaWmSettingsAboutPaint){ .generation = generation, .width = c.w, .height = c.h, .scale = scale };
    describe_navigation(st, c, &f, &nav, &out->navigation);
    out->content_pos = describe_page_scroll(&content, c, &f, SETTINGS_ABOUT_BODY_H, &out->content_bar);
    describe_about_version(out->version);
    return true;
}

bool SettingsCommitAboutPaint(WND *w)
{
    if (!w) return false;
    GdiRect c = WmClientRect(w);
    if (!about_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SETTINGS_ABOUT_BODY_H, NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool time_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_TIME_LANGUAGE && !st->check;
}

bool SettingsDescribeTimePaint(const WND *w, uint64_t generation, uint32_t scale, NovaWmSettingsTimePaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!time_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;

    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    describe_time(&out->time);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    out->content_pos = describe_page_scroll(&content, c, &f, SettingsTimeBodyHeight(f.pw), &out->content_bar);
    return true;
}

bool SettingsCommitTimePaint(WND *w)
{
    if (!w) return false;
    GdiRect c = WmClientRect(w);
    if (!time_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsTimeBodyHeight(f.pw), NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool printers_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_PRINTERS && !st->check;
}

bool SettingsDescribePrintersPaint(const WND *w, uint64_t generation, uint32_t scale,
                                   NovaWmSettingsPrinterPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!printers_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    *out = (NovaWmSettingsPrinterPaint){ .generation = generation, .width = c.w, .height = c.h, .scale = scale };
    describe_printers(st, &out->printers);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsPrinterBodyHeight(&out->printers);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    return true;
}

bool SettingsCommitPrintersPaint(WND *w, const NovaWmSettingsPrinterPaint *p)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!printers_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsPrinterBodyHeight(&p->printers), NULL);
    st->prn_gen = um_registry_generation();
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool network_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_NETWORK && !st->check;
}

bool SettingsDescribeNetworkPaint(const WND *w, uint64_t generation, uint32_t scale,
                                   NovaWmSettingsNetworkPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!network_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    *out = (NovaWmSettingsNetworkPaint){ .generation = generation, .width = c.w, .height = c.h, .scale = scale };
    describe_network(st, &out->network);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsNetworkBodyHeight(&out->network);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    return true;
}

bool SettingsCommitNetworkPaint(WND *w, const NovaWmSettingsNetworkPaint *p)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!network_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsNetworkBodyHeight(&p->network), NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool apps_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_APPS && !st->check;
}

bool SettingsDescribeAppsPaint(const WND *w, uint64_t generation, uint32_t scale,
                               NovaWmSettingsAppsPaint *out,
                               uint32_t icons[][NOVA_WM_SETTINGS_APPS_ICON_PIXELS])
{
    if (!w || !generation || !out || !icons || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!apps_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;

    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    if (!AppsPageDescribe(&out->apps)) return false;
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsAppsBodyHeight(out->apps.total, out->apps.note_present);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    int top = f.view.y - f.py + out->content_pos, bottom = top + f.view.h;
    SettingsAppsVisibleRows(out->apps.total, top, bottom, &out->apps.first, &out->apps.count);
    if (!SettingsAppsNoteVisible(out->apps.total, top, bottom))
        memset(out->apps.note, 0, sizeof(out->apps.note));
    return AppsPageDescribeRows(&out->apps, scale, icons);
}

bool SettingsCommitAppsPaint(WND *w, const NovaWmSettingsAppsPaint *p)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!apps_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int height = SettingsAppsBodyHeight(p->apps.total, p->apps.note_present);
    int pos = describe_page_scroll(&st->sb, c, &f, height, NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool bluetooth_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_BLUETOOTH && !st->check;
}

bool SettingsDescribeBluetoothPaint(const WND *w, uint64_t generation, uint32_t scale,
                                    NovaWmSettingsBluetoothPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!bluetooth_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;

    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    BluetoothPageDescribe(&out->bluetooth);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsBluetoothBodyHeight(&out->bluetooth);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    return true;
}

bool SettingsCommitBluetoothPaint(WND *w, const NovaWmSettingsBluetoothPaint *p)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!bluetooth_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    BluetoothPageCommit(&p->bluetooth);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int height = SettingsBluetoothBodyHeight(&p->bluetooth);
    int pos = describe_page_scroll(&st->sb, c, &f, height, NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool firewall_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_FIREWALL && !st->check;
}

bool SettingsDescribeFirewallPaint(const WND *w, uint64_t generation, uint32_t scale,
                                    NovaWmSettingsFirewallPaint *out, SettingsFirewallIds ids)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!firewall_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    *out = (NovaWmSettingsFirewallPaint){ .generation = generation, .width = c.w, .height = c.h, .scale = scale };
    FirewallPageDescribe(&out->firewall, ids);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    int height = SettingsFirewallBodyHeight(&out->firewall);
    out->content_pos = describe_page_scroll(&content, c, &f, height, &out->content_bar);
    return true;
}

bool SettingsCommitFirewallPaint(WND *w, const NovaWmSettingsFirewallPaint *p, const SettingsFirewallIds ids)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!firewall_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsFirewallBodyHeight(&p->firewall), NULL);
    FirewallPageCommit(p->firewall.count, ids);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool wifi_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_WIFI && !st->check;
}

bool SettingsDescribeWifiPaint(const WND *w, uint64_t generation, uint32_t scale,
                               NovaWmSettingsWifiPaint *out)
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!wifi_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;

    memset(out, 0, sizeof(*out));
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    WlanInfo info = st->wifi_info;
    bool have = WlanCount() > 0;
    if (have) WlanPeekInfo(0, &info);
    describe_wifi(st, have, &info, &out->wifi);
    describe_navigation(st, c, &f, &nav, &out->navigation);
    out->content_pos = describe_page_scroll(&content, c, &f, SettingsWifiBodyHeight(&out->wifi), &out->content_bar);
    return true;
}

bool SettingsCommitWifiPaint(WND *w, const NovaWmSettingsWifiPaint *p)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!wifi_paint_allowed(w, c)) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    if (p->wifi.flags & NOVA_WM_WIFI_HAVE) WlanPeekInfo(0, &st->wifi_info);
    describe_navigation(st, c, &f, &st->nb, NULL);
    int pos = describe_page_scroll(&st->sb, c, &f, SettingsWifiBodyHeight(&p->wifi), NULL);
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static bool accounts_paint_allowed(const WND *w, GdiRect client)
{
    if (!SettingsIsWindow(w) || w->popup || w->owner || w->disabled || !SettingsClientPaintFits(client))
        return false;
    const Settings *st = w->user;
    return st->page == SETTINGS_ACCOUNTS && !st->check;
}

bool SettingsDescribeAccountsPaint(const WND *w, uint64_t generation, uint32_t scale,
                                    NovaWmSettingsAccountsPaint *out, SettingsAccountIds ids, SettingsAccountPaths paths,
                                    const UINT32 *pictures[NOVA_WM_SETTINGS_ACCOUNT_ASSETS])
{
    if (!w || !generation || !out || (scale != 1 && scale != 2) || scale != (uint32_t)GdiScale())
        return false;
    GdiRect c = WmClientRect(w);
    if (!accounts_paint_allowed(w, c)) return false;
    const Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll nav = st->nb, content = st->sb;
    memset(out, 0, sizeof(*out));
    RamNode *nodes[NOVA_WM_SETTINGS_ACCOUNT_ASSETS];
    if (!describe_accounts(st, &out->accounts, ids, nodes)) return false;
    out->generation = generation;
    out->width = c.w;
    out->height = c.h;
    out->scale = scale;
    describe_navigation(st, c, &f, &nav, &out->navigation);
    out->content_pos = describe_page_scroll(&content, c, &f, SettingsAccountsBodyHeight(&out->accounts, f.pw),
                                           &out->content_bar);
    memset(paths, 0, sizeof(SettingsAccountPaths));
    memset(pictures, 0, sizeof(*pictures) * NOVA_WM_SETTINGS_ACCOUNT_ASSETS);
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    GdiRect screen = GdiVirtualRect();
    for (unsigned i = 0; i < NOVA_WM_SETTINGS_ACCOUNT_ASSETS; i++) {
        if (!nodes[i]) continue;
        if (out->accounts.page == NOVA_WM_ACCOUNTS_PICTURES) RamfsPath(nodes[i], paths[i], sizeof(paths[i]));
        GdiRect r = SettingsAccountsImageRect(&out->accounts, i, c.x + f.px, c.y + f.py - out->content_pos, f.pw);
        if (r.x >= view.x + view.w || r.x + r.w <= view.x || r.y >= view.y + view.h || r.y + r.h <= view.y ||
            r.x >= screen.x + screen.w || r.x + r.w <= screen.x || r.y >= screen.y + screen.h ||
            r.y + r.h <= screen.y) continue;
        pictures[i] = WallpaperThumb(nodes[i]);
        if (pictures[i]) out->accounts.images |= UINT32_C(1) << i;
    }
    return true;
}

bool SettingsCommitAccountsPaint(WND *w, const NovaWmSettingsAccountsPaint *p, const SettingsAccountIds ids)
{
    if (!w || !p) return false;
    GdiRect c = WmClientRect(w);
    if (!accounts_paint_allowed(w, c) || c.w != p->width || c.h != p->height ||
        p->scale != (uint32_t)GdiScale()) return false;
    Settings *st = w->user;
    SettingsFrame f = SettingsFrameOf(c);
    UiScroll content = st->sb;
    int pos = describe_page_scroll(&content, c, &f, SettingsAccountsBodyHeight(&p->accounts, f.pw), NULL);
    if (pos != p->content_pos) return false;
    RamNode *nodes[NOVA_WM_SETTINGS_ACCOUNT_ASSETS] = {0};
    if (p->accounts.page == NOVA_WM_ACCOUNTS_PICTURES &&
        (unsigned)WallpaperList(nodes, NOVA_WM_SETTINGS_ACCOUNT_ASSETS) != p->accounts.count) return false;
    AccountsHitContext ctx = {st, c, ids, nodes};
    GdiRect saved = GdiClipRect();
    GdiRect view = RECT(c.x + f.view.x, c.y + f.view.y, f.view.w, f.view.h);
    st->nhits = 0;
    GdiResetClip();
    if (GdiInClip(view)) {
        GdiSetClip(view);
        SettingsAccountsBody(&p->accounts, c.x + f.px, c.y + f.py - pos, f.pw, false, accounts_hit, &ctx, NULL, 0);
    }
    GdiSetClip(saved);
    describe_navigation(st, c, &f, &st->nb, NULL);
    st->sb = content;
    if (st->sb.pos != pos) WmInvalidate();
    return true;
}

static void set_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Settings *st = w->user;
    if (st->check) return;
    GdiRect c = WmClientRect(w);
    SettingsFrame f = SettingsFrameOf(c);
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
    if (!f.slim && UiHit(RECT(12, SETTINGS_FIND_Y, f.side - 24, SETTINGS_FIND_H), x, y)) { st->find = true; return; }
    st->find = false;
    int vis[N_PAGES], n = nav_list(st, vis), top = SettingsNavTop(&f);
    int i = (y - top + st->nb.pos) / SETTINGS_ITEM_H;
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
    SettingsFrame f = SettingsFrameOf(WmClientRect(w));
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
    bool moved = UiScrollTick(&st->sb);
    moved |= UiScrollTick(&st->nb);
    if (st->check) return check_step(w, st) || moved;
    if (st->wifi_job && wifi_poll(st)) return true;           /* (a Wi-Fi scan or connection finished, on any page) */
    const SetPage *pg = &g_pages[st->page];
    return (pg->tick && pg->tick(st)) || moved;
}

static int g_check_state, g_check_pass, g_check_fail;     /* SettingsCheck: 0 none, 1 running, 2 done */

static void set_close(WND *w)
{
    Settings *st = w->user;
    if (st && st->check) {                    /* (closed half-way through "settings check") */
        kprintf("[SETTINGS] check: FAILED: the window was closed\n");
        g_check_pass = st->check_pass;
        g_check_fail = st->check_fail + 1;
        g_check_state = 2;
    }
    if (st) acc_wipe(st);                     /* (passwords typed) */
    if (st) memset(st->wifi_key, 0, sizeof(st->wifi_key));
    if (st) memset(st->wifi_user, 0, sizeof(st->wifi_user));
    kfree(w->user);
    w->user = NULL;
}

void SettingsOpen(void)
{
    if (WmFindApp(APP_SETTINGS)) { WmSetActive(WmFindApp(APP_SETTINGS)); return; }
    Settings *st = kzalloc(sizeof(Settings));
    if (!st) return;
    WND *w = AppCreateWindow(APP_SETTINGS, "Settings", 860, 580, UI_BG);
    if (!w) { kfree(st); return; }
    st->wifi_sel = -1;
    st->sb.vert = st->nb.vert = true;
    st->sb.line = st->nb.line = 48;
    w->user     = st;
    w->on_paint = set_paint;
    w->on_mouse = set_mouse;
    w->on_key   = set_key;
    w->on_close = set_close;
    w->on_tick  = set_tick;
    w->rbutton  = true;                       /* (the wheel scrolls the page and the sidebar) */
}

static Settings *settings_window(WND **out)
{
    WND *w = WmFindApp(APP_SETTINGS);
    if (!w) {
        SettingsOpen();
        w = WmFindApp(APP_SETTINGS);
        if (!w) return NULL;
    }
    if (out) *out = w;
    return w->user;
}

void SettingsOpenPage(int page)
{
    WND *w;
    Settings *st = settings_window(&w);
    if (!st) return;
    if (page == SETTINGS_ACCOUNTS_ADD) {                     /* (Start's "Add an account") */
        go(st, SETTINGS_ACCOUNTS, true);
        if (acc_can_manage()) acc_open(st, ACC_ADD, 0);
    } else if (page >= 0 && page < N_PAGES) {
        go(st, page, true);
    }
    WmSetActive(w);
    WmInvalidate();
}

bool SettingsOpenUri(const char *uri)
{
    int page = page_by_uri(uri ? uri : "");
    if (page < 0) kprintf("[SETTINGS] No page \"%s\": opened System\n", uri);
    SettingsOpenPage(page < 0 ? SETTINGS_SYSTEM : page);
    return page >= 0;
}

/* -----------------------------------------------------------------------
 * SettingsCheck ("settings check" in the Terminal): every page drawn at
 * three window sizes (the narrowest and shortest a window gets, with the
 * slim sidebar; the default; a wide one), at its top and scrolled to its
 * end, through the real on_paint.  Each must draw something, and its
 * end must come into view; every page must be found by its ms-settings:
 * name and by searching for its name.  One step per tick; the summary is
 * "[SETTINGS] check: N passed, M failed".
 * ----------------------------------------------------------------------- */
static const struct { int w, h; } g_check_sizes[] = { { 400, 300 }, { 860, 580 }, { 1200, 720 } };
#define CHECK_SIZES ((int)(sizeof(g_check_sizes) / sizeof(g_check_sizes[0])))
#define CHECK_STEPS (CHECK_SIZES * N_PAGES * 2)

static void check_result(Settings *st, bool ok, const char *what, int step)
{
    if (ok) { st->check_pass++; return; }
    st->check_fail++;
    int s = (step - 1) / (N_PAGES * 2), p = (step - 1) / 2 % N_PAGES;
    kprintf("[SETTINGS] check: FAILED %s at %d x %d: %s\n", g_pages[p].name, g_check_sizes[s].w, g_check_sizes[s].h, what);
}

/* Set up step @k (1..CHECK_STEPS): its window size, page and scroll */
static void check_setup(WND *w, Settings *st, int k)
{
    int s = (k - 1) / (N_PAGES * 2), p = (k - 1) / 2 % N_PAGES;
    bool end = (k - 1) % 2;
    if ((k - 1) % (N_PAGES * 2) == 0) {                       /* a new size */
        GdiRect fr = w->frame, c = WmClientRect(w);
        WmSetFrame(w, RECT(fr.x, fr.y, g_check_sizes[s].w + fr.w - c.w, g_check_sizes[s].h + fr.h - c.h));
    }
    if (end) UiScrollTo(&st->sb, st->sb.max);
    else { go(st, p, false); st->sb.max = 0; UiScrollTo(&st->sb, 0); }
    st->check = k;
}

static bool check_step(WND *w, Settings *st)
{
    int k = st->check;
    if (st->check_drawn != k) return true;                    /* (not drawn yet) */
    GdiRect c = WmClientRect(w);
    SettingsFrame f = SettingsFrameOf(c);
    bool end = (k - 1) % 2;
    if (!end) {
        check_result(st, st->check_bottom > GDI_FONT_H, "nothing drawn", k);
        check_result(st, f.slim == (c.w < SETTINGS_SLIM_BELOW), "wrong sidebar", k);
    } else {
        /* scrolled to the end: the content's bottom is in view */
        int seen = st->sb.pos + st->sb.page;
        check_result(st, !UiScrollNeeded(&st->sb) || seen >= st->sb.max, "its end cannot be scrolled into view", k);
    }
    if (k == 1)                                               /* (once: names and searches) */
        for (int i = 0; i < N_PAGES; i++) {
            char uri[64];
            const char *u = g_pages[i].uri;
            size_t n = 0;
            while (u[n] && u[n] != ' ' && n < 40) n++;
            strcpy(uri, "ms-settings:");
            memcpy(uri + 12, u, n);                           /* (its first name) */
            uri[12 + n] = '\0';
            check_result(st, page_by_uri(uri) == i, "not found by its ms-settings: name", 1 + i * 2);
            check_result(st, page_matches(i, g_pages[i].name), "not found by searching for its name", 1 + i * 2);
        }
    if (k < CHECK_STEPS) { check_setup(w, st, k + 1); return true; }
    WmSetFrame(w, st->check_frame);
    kprintf("[SETTINGS] check: %d pages at %d window sizes\n", N_PAGES, CHECK_SIZES);
    kprintf("[SETTINGS] check: %d passed, %d failed\n", st->check_pass, st->check_fail);
    g_check_pass = st->check_pass;
    g_check_fail = st->check_fail;
    g_check_state = 2;
    st->check = 0;
    go(st, SETTINGS_SYSTEM, false);
    if (st->check_close) WmRequestClose(w);
    return true;
}

bool SettingsCheck(void)
{
    bool open = WmFindApp(APP_SETTINGS) != NULL;
    WND *w;
    Settings *st = settings_window(&w);
    if (!st || st->check) return false;
    st->check_close = !open;
    WmSetActive(w);
    if (w->maximized) WmSnap(w, WM_SNAP_RESTORE);
    st->check_frame = w->frame;
    st->check_pass = st->check_fail = 0;
    st->check_drawn = 0;
    st->query[0] = '\0';
    st->find = false;
    check_setup(w, st, 1);
    g_check_state = 1;
    WmInvalidate();
    return true;
}

bool SettingsCheckDone(int *pass, int *fail)
{
    if (g_check_state != 2) return false;
    *pass = g_check_pass;
    *fail = g_check_fail;
    g_check_state = 0;
    return true;
}
