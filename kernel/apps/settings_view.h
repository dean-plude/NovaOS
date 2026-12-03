/* Shared Settings geometry and stock page paint. */
#pragma once

#ifndef SETTINGS_RECT
#include "../gdi/gdi.h"
#define SETTINGS_RECT RECT
#endif
#include "../../include/nova_wm_settings.h"

#define SETTINGS_SIDE_W     200
#define SETTINGS_SIDE_SLIM  56
#define SETTINGS_SLIM_BELOW 680
#define SETTINGS_ITEM_H     36
#define SETTINGS_HEAD_H     72
#define SETTINGS_FIND_Y     58
#define SETTINGS_FIND_H     32

#define SETTINGS_DISPLAY_CHIP_W 116
#define SETTINGS_DISPLAY_CHIP_H 32
#define SETTINGS_DISPLAY_CHIP_GAP 8
#define SETTINGS_DISPLAY_MODE_Y (26 + 50 + 50 + 26)
#define SETTINGS_DISPLAY_ARRANGE_H 150
#define SETTINGS_DISPLAY_ARRANGE_Y 26
#define SETTINGS_DISPLAY_SELECTED_Y (SETTINGS_DISPLAY_ARRANGE_Y + SETTINGS_DISPLAY_ARRANGE_H + 16)

enum {
    SETTINGS_SOUND_ROW = 50, SETTINGS_SOUND_HEAD = 26, SETTINGS_SOUND_GAP = 16,
    SETTINGS_SOUND_SLIDER = 160, SETTINGS_SOUND_CARD = 44,
};

#define SETTINGS_REC_DY 324
#define SETTINGS_REC_BTN_W 120
#define SETTINGS_STORAGE_BODY_H (108 + 92)
static inline int SettingsSystemBodyHeight(bool recovery_note)
{
    return SETTINGS_REC_DY + 28 + 50 + (recovery_note ? 54 + GDI_FONT_H : 44);
}

typedef struct { int side, px, py, pw; GdiRect view; bool slim; } SettingsFrame;

static inline SettingsFrame SettingsFrameOf(GdiRect c)
{
    SettingsFrame f;
    f.slim = c.w < SETTINGS_SLIM_BELOW;
    f.side = f.slim ? SETTINGS_SIDE_SLIM : SETTINGS_SIDE_W;
    f.px = f.side + 28;
    f.py = SETTINGS_HEAD_H;
    f.pw = c.w - f.side - 56;
    if (f.pw < 160) f.pw = 160;
    f.view = SETTINGS_RECT(f.side, SETTINGS_HEAD_H - 8, c.w - f.side, c.h > SETTINGS_HEAD_H - 8 ? c.h - (SETTINGS_HEAD_H - 8) : 0);
    return f;
}

static inline int SettingsNavTop(const SettingsFrame *f)
{
    return f->slim ? 12 : SETTINGS_FIND_Y + SETTINGS_FIND_H + 14;
}

static inline bool SettingsClientPaintFits(GdiRect c)
{
    return c.x >= -32768 && c.x <= 32768 && c.y >= -32768 && c.y <= 32768 &&
           c.w >= 220 && c.w <= 32768 && c.h > SETTINGS_FIND_Y + SETTINGS_FIND_H + 14 && c.h <= 32768;
}

static inline int SettingsSoundSliderX(int x, int width)
{
    return x + width - 72 - SETTINGS_SOUND_SLIDER;
}

static inline int SettingsSoundInputY(int outputs)
{
    return SETTINGS_SOUND_HEAD + (outputs ? outputs : 1) * SETTINGS_SOUND_ROW + SETTINGS_SOUND_GAP;
}

static inline int SettingsDisplayModesY(bool arranged)
{
    return arranged ? SETTINGS_DISPLAY_SELECTED_Y + 26 + 50 + 26 : SETTINGS_DISPLAY_MODE_Y;
}

static inline int SettingsDisplayColumns(int width)
{
    int n = (width + SETTINGS_DISPLAY_CHIP_GAP) / (SETTINGS_DISPLAY_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP);
    return n < 1 ? 1 : n;
}

static inline int SettingsDisplayModeHeight(int count, int columns)
{
    return ((count + columns - 1) / columns) * (SETTINGS_DISPLAY_CHIP_H + SETTINGS_DISPLAY_CHIP_GAP) + 18;
}

static inline GdiRect r_rec_reset(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 8 - SETTINGS_REC_BTN_W, y + SETTINGS_REC_DY + 28 + 6, SETTINGS_REC_BTN_W, 32);
}

static inline GdiRect r_rec_cancel(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 16 - 2 * SETTINGS_REC_BTN_W, y + SETTINGS_REC_DY + 28 + 6, SETTINGS_REC_BTN_W, 32);
}

static inline GdiRect r_rec_restart(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 8 - SETTINGS_REC_BTN_W, y + SETTINGS_REC_DY + 28 + 50 + 6, SETTINGS_REC_BTN_W, 32);
}

void SettingsPaintValueRow(int x, int y, int w, const char *label, const char *value);
void SettingsPaintSystemInfo(const NovaWmSettingsSystemInfo *info, int x, int y, int w);
int SettingsPaintRecovery(int x, int y, int w, bool confirm, const char *note);
void SettingsPaintSidebar(const NovaWmSettingsNavigation *nav, GdiRect client, const SettingsFrame *frame);
bool SettingsPaintSystemSnapshot(const NovaWmSettingsSystemPaint *snapshot, uint64_t generation, GdiRect client);

void SettingsPaintDisplayOverview(int x, int y, int w, const char *resolution, const char *scale);
void SettingsPaintDisplayChip(int x, int y, const char *text, bool active);
void SettingsPaintDisplayArrangeCard(int x, int y, int w);
void SettingsPaintDisplayHead(GdiRect rect, unsigned number, bool active);
void SettingsPaintDisplaySelected(int x, int y, int w, const char *label, const char *resolution);
int SettingsPaintDisplayFooter(int x, int y, int w, int dpi, const char *driver, const char *adapter, bool flip);
int SettingsDisplayBodyHeight(const NovaWmSettingsDisplayInfo *display, int width);
bool SettingsPaintDisplaySnapshot(const NovaWmSettingsDisplayPaint *snapshot, uint64_t generation, GdiRect client);
int SettingsSoundBodyHeight(const NovaWmSettingsSoundInfo *sound);
int SettingsPaintSoundInfo(const NovaWmSettingsSoundInfo *sound, int x, int y, int width);
bool SettingsPaintSoundSnapshot(const NovaWmSettingsSoundPaint *snapshot, uint64_t generation, GdiRect client);


int SettingsStorageFill(int width, UINT64 used, UINT64 total);
int SettingsPaintStorage(const NovaWmSettingsStorageInfo *storage, int x, int y, int width);
bool SettingsPaintStorageSnapshot(const NovaWmSettingsStoragePaint *snapshot, uint64_t generation, GdiRect client);

#define SETTINGS_THEME_CARD_H 96
#define SETTINGS_BACKGROUND_ADD_ROW_H 44
#define SETTINGS_VISUAL_STYLE_BROWSE_W 126
#define SETTINGS_VISUAL_STYLE_TOGGLE_W 96
#define SETTINGS_VISUAL_STYLE_BUTTON_H 32

typedef struct SettingsBackgroundLayout {
    int x, w, visual_style_y, theme_y, picture_y, add_y, bottom, cols, picture_w, picture_h;
} SettingsBackgroundLayout;

typedef const UINT32 *(*SettingsGetBackgroundPixels)(void *context, unsigned slot);

static inline SettingsBackgroundLayout SettingsBackgroundLayoutOf(int x, int y, int w, unsigned pictures, unsigned candidates)
{
    int cols = w / 180 > 4 ? w / 180 : 4;
    int pw = (w - (cols - 1) * 12) / cols;
    int ph = pw * 9 / 16;
    int visual_style_y = y + SETTINGS_DISPLAY_CHIP_H + 16;
    int theme_y = visual_style_y + 100;
    int picture_y = theme_y + 26 + SETTINGS_THEME_CARD_H + 30 + 22 + 26;
    int rows = ((int)pictures + cols - 1) / cols;
    int add_y = picture_y + rows * (ph + 42) + (pictures ? 0 : 26) + 10;
    int bottom = add_y + 26 + (candidates ? (int)candidates * SETTINGS_BACKGROUND_ADD_ROW_H : 26);
    return (SettingsBackgroundLayout){x, w, visual_style_y, theme_y, picture_y, add_y, bottom,
                                     cols, pw, ph};
}

static inline GdiRect SettingsVisualStyleToggleButton(const SettingsBackgroundLayout *a)
{
    return SETTINGS_RECT(a->x + a->w - SETTINGS_VISUAL_STYLE_TOGGLE_W,
                         a->visual_style_y + 52,
                         SETTINGS_VISUAL_STYLE_TOGGLE_W, SETTINGS_VISUAL_STYLE_BUTTON_H);
}

static inline GdiRect SettingsVisualStyleBrowseButton(const SettingsBackgroundLayout *a)
{
    return SETTINGS_RECT(a->x + a->w - SETTINGS_VISUAL_STYLE_TOGGLE_W - 8 -
                         SETTINGS_VISUAL_STYLE_BROWSE_W,
                         a->visual_style_y + 52,
                         SETTINGS_VISUAL_STYLE_BROWSE_W, SETTINGS_VISUAL_STYLE_BUTTON_H);
}

static inline GdiRect SettingsPersonalizationTabRect(int x, int y, unsigned tab)
{
    return SETTINGS_RECT(x + (int)tab * 128, y, 120, SETTINGS_DISPLAY_CHIP_H);
}

static inline GdiRect SettingsBackgroundThemeRect(const SettingsBackgroundLayout *a, unsigned theme)
{
    int cw = (a->w - (NOVA_WM_WALLPAPER_THEME_COUNT - 1) * 12) / NOVA_WM_WALLPAPER_THEME_COUNT;
    return SETTINGS_RECT(a->x + (int)theme * (cw + 12), a->theme_y + 26, cw, SETTINGS_THEME_CARD_H + 30);
}

static inline GdiRect SettingsBackgroundPictureRect(const SettingsBackgroundLayout *a, unsigned index)
{
    return SETTINGS_RECT(a->x + ((int)index % a->cols) * (a->picture_w + 12),
                a->picture_y + ((int)index / a->cols) * (a->picture_h + 42),
                a->picture_w, a->picture_h + 30);
}

static inline GdiRect SettingsBackgroundAddButton(int x, int y, int w)
{
    return SETTINGS_RECT(x + w - 8 - 80, y + 4, 80, SETTINGS_BACKGROUND_ADD_ROW_H - 14);
}

void SettingsPaintPersonalizationTab(GdiRect tab, unsigned index, bool active);
void SettingsPaintPersonalizationCard(GdiRect card, bool active);
void SettingsPaintBackgroundPicture(GdiRect card, const char *name, unsigned active, const UINT32 *thumbnail);
void SettingsPaintBackgroundAddRow(int x, int y, int w, const char *name, const char *where);
void SettingsPaintBackgroundPictureHeading(const SettingsBackgroundLayout *layout, bool empty);
void SettingsPaintBackgroundAddHeading(const SettingsBackgroundLayout *layout, bool empty);

/* Slot 0 is the adopted Aurora image. Slots 1..pictures are thumbnails. */
size_t SettingsBackgroundAssetBytes(const NovaWmSettingsBackgroundPaint *snapshot, unsigned slot);
bool SettingsPaintBackgroundSnapshot(const NovaWmSettingsBackgroundPaint *snapshot, uint64_t generation, GdiRect client,
                                      SettingsGetBackgroundPixels pixels, void *context);

#define SETTINGS_ABOUT_BODY_H (40 + 34 + 3 * 50 + 44)
int SettingsPaintAbout(const char *version, int x, int y, int width);
bool SettingsPaintAboutSnapshot(const NovaWmSettingsAboutPaint *snapshot, uint64_t generation, GdiRect client);

enum {
    SETTINGS_TIME_CHIP_W = 184,
    SETTINGS_TIME_ZONE_Y = 26 + 50 + 34,
    SETTINGS_TIME_KEYBOARD_Y = SETTINGS_TIME_ZONE_Y + 52,
    SETTINGS_TIME_FORMATS_Y = SETTINGS_TIME_KEYBOARD_Y + 54 + 26,
};

typedef struct { const char *name, *label; } SettingsTimeFormat;
const SettingsTimeFormat *SettingsTimeFormatAt(unsigned index);
int SettingsTimeColumns(int width);
GdiRect SettingsTimeChangeButton(int x, int y, int width);
int SettingsTimeBodyHeight(int width);
int SettingsPaintTimeInfo(const NovaWmSettingsTimeInfo *time, int x, int y, int width);
bool SettingsPaintTimeSnapshot(const NovaWmSettingsTimePaint *snapshot, uint64_t generation, GdiRect client);

#define SETTINGS_PRINTER_ROW_H 60
GdiRect SettingsPrinterRemove(int x, int y, int w, int row);
GdiRect SettingsPrinterDefault(int x, int y, int w, int row);
int SettingsPrinterFormY(int y, int count);
GdiRect SettingsPrinterAddress(int x, int form_y, int w);
GdiRect SettingsPrinterAdd(int x, int form_y, int w);
int SettingsPrinterBodyHeight(const NovaWmSettingsPrinterInfo *printers);
int SettingsPaintPrinters(const NovaWmSettingsPrinterInfo *printers, int x, int y, int w);
bool SettingsPaintPrintersSnapshot(const NovaWmSettingsPrinterPaint *snapshot, uint64_t generation, GdiRect client);

#define SETTINGS_NET_FIELDS  NOVA_WM_SETTINGS_NETWORK_FIELDS
#define SETTINGS_NET_CHIP_W  168
#define SETTINGS_NET_BOX_W   200
static inline GdiRect SettingsNetworkEdit(int x, int y, int w) { return SETTINGS_RECT(x + w - 16 - 96, y + 20, 96, 32); }
static inline GdiRect SettingsNetworkChip(int x, int y, int i) { return SETTINGS_RECT(x + i * (SETTINGS_NET_CHIP_W + SETTINGS_DISPLAY_CHIP_GAP), y + 88 + 26, SETTINGS_NET_CHIP_W, SETTINGS_DISPLAY_CHIP_H); }
/* field @f's row (manual: all five; automatic: the two DNS servers only) */
static inline bool SettingsNetworkFieldShown(bool manual, int f) { return manual || f >= 3; }
static inline int SettingsNetworkRowY(bool manual, int y, int f)
{
    int r = 0;
    for (int i = 0; i < f; i++) r += SettingsNetworkFieldShown(manual, i);
    return y + 88 + 26 + SETTINGS_DISPLAY_CHIP_H + 16 + r * 50;
}
static inline GdiRect SettingsNetworkBox(bool manual, int x, int y, int w, int f)
{
    return SETTINGS_RECT(x + w - 16 - SETTINGS_NET_BOX_W, SettingsNetworkRowY(manual, y, f) + 6, SETTINGS_NET_BOX_W, 32);
}
static inline int SettingsNetworkEndY(bool manual, int y) { return SettingsNetworkRowY(manual, y, SETTINGS_NET_FIELDS); }
static inline GdiRect SettingsNetworkSave(bool manual, int x, int y)   { return SETTINGS_RECT(x, SettingsNetworkEndY(manual, y) + 28, 100, 32); }
static inline GdiRect SettingsNetworkCancel(bool manual, int x, int y) { return SETTINGS_RECT(x + 112, SettingsNetworkEndY(manual, y) + 28, 100, 32); }

static inline const char *SettingsNetworkFieldLabel(int field)
{
    static const char *const labels[SETTINGS_NET_FIELDS] = {
        "IP address", "Subnet mask", "Gateway", "Preferred DNS", "Alternate DNS"
    };
    return labels[field];
}

int SettingsNetworkBodyHeight(const NovaWmSettingsNetworkInfo *network);
int SettingsPaintNetwork(const NovaWmSettingsNetworkInfo *network, int x, int y, int w);
bool SettingsPaintNetworkSnapshot(const NovaWmSettingsNetworkPaint *snapshot, uint64_t generation, GdiRect client);

/* Settings Apps body uses the existing list, which starts 32 points down. */
enum { SETTINGS_APPS_INTRO_H = 32, SETTINGS_APPS_ROW_H = 64, SETTINGS_APPS_NOTE_H = 40 };

GdiRect SettingsAppsUninstallButton(int x, int y, int w, int row);
GdiRect SettingsAppsCancelButton(int x, int y, int w, int row);
int SettingsAppsBodyHeight(unsigned total, bool note);
void SettingsAppsVisibleRows(unsigned total, int top, int bottom, UINT32 *first, UINT32 *count);
bool SettingsAppsNoteVisible(unsigned total, int top, int bottom);
void SettingsPaintAppsIntro(int x, int y);
void SettingsPaintAppsRow(const NovaWmSettingsAppsRow *row, int x, int y, int w, int index,
                          void (*icon)(void *, int, int), void *context);
int SettingsPaintAppsFooter(unsigned total, const char *note, int x, int y);
size_t SettingsAppsAssetBytes(const NovaWmSettingsAppsPaint *snapshot, unsigned slot);
bool SettingsPaintAppsSnapshot(const NovaWmSettingsAppsPaint *snapshot, uint64_t generation, GdiRect client,
                               const UINT32 *(*pixels)(void *, unsigned), void *context);

enum { SETTINGS_BLUETOOTH_ROW_H = 56, SETTINGS_BLUETOOTH_BUTTON_Y = 8 };
GdiRect SettingsBluetoothAdd(int x, int y, int w);
GdiRect SettingsBluetoothButton(int x, int y, int w);
int SettingsBluetoothRowY(unsigned paired, unsigned index);
int SettingsBluetoothBodyHeight(const NovaWmSettingsBluetoothInfo *bluetooth);
int SettingsPaintBluetooth(const NovaWmSettingsBluetoothInfo *bluetooth, int x, int y, int w);
bool SettingsPaintBluetoothSnapshot(const NovaWmSettingsBluetoothPaint *snapshot, uint64_t generation, GdiRect client);

GdiRect SettingsFirewallCategory(int x, int y, int w, int category);
GdiRect SettingsFirewallProfileToggle(int x, int y, int w, int profile);
GdiRect SettingsFirewallRuleToggle(int x, int y, int w, int rule);
GdiRect SettingsFirewallRestore(int x, int y, int w);
int SettingsFirewallBodyHeight(const NovaWmSettingsFirewallInfo *firewall);
int SettingsPaintFirewall(const NovaWmSettingsFirewallInfo *firewall, int x, int y, int w);
bool SettingsPaintFirewallSnapshot(const NovaWmSettingsFirewallPaint *snapshot, uint64_t generation, GdiRect client);

enum {
    SETTINGS_WIFI_ROW_H = 56,
    SETTINGS_WIFI_FORM_H = 52,
    SETTINGS_WIFI_FIELD_H = 40,
};
GdiRect SettingsWifiRefresh(int x, int y, int w);
GdiRect SettingsWifiDisconnect(int x, int y, int w);
int SettingsWifiRowY(int y, int row, int selected, bool enterprise);
GdiRect SettingsWifiUser(int x, int row_y, int w);
GdiRect SettingsWifiKey(int x, int row_y, int w, bool enterprise);
GdiRect SettingsWifiConnect(int x, int row_y, int w, bool enterprise);
int SettingsWifiBodyHeight(const NovaWmSettingsWifiInfo *wifi);
int SettingsPaintWifi(const NovaWmSettingsWifiInfo *wifi, int x, int y, int w);
bool SettingsPaintWifiSnapshot(const NovaWmSettingsWifiPaint *snapshot, uint64_t generation, GdiRect client);

enum SettingsAccountAction {
    SETTINGS_ACCOUNT_ADD, SETTINGS_ACCOUNT_PASSWORD, SETTINGS_ACCOUNT_PICTURE,
    SETTINGS_ACCOUNT_TYPE, SETTINGS_ACCOUNT_REMOVE, SETTINGS_ACCOUNT_FIELD,
    SETTINGS_ACCOUNT_CHIP, SETTINGS_ACCOUNT_OK, SETTINGS_ACCOUNT_CANCEL,
    SETTINGS_ACCOUNT_PICTURE_NONE, SETTINGS_ACCOUNT_PICTURE_CHOICE,
};
typedef void (*SettingsAccountHit)(void *context, GdiRect box, enum SettingsAccountAction action, unsigned index);
int SettingsAccountsBody(const NovaWmSettingsAccountsInfo *info, int x, int y, int width,
                         bool paint, SettingsAccountHit hit, void *context, const UINT32 *const *pictures, int source_width);
int SettingsAccountsBodyHeight(const NovaWmSettingsAccountsInfo *info, int width);
GdiRect SettingsAccountsImageRect(const NovaWmSettingsAccountsInfo *info, unsigned slot, int x, int y, int width);
bool SettingsPaintAccountsSnapshot(const NovaWmSettingsAccountsPaint *snapshot, uint64_t generation, GdiRect client,
                                   const UINT32 *const *pictures);

GdiRect SettingsIconsCardRect(int x, int y, int w, unsigned index);
GdiRect SettingsIconsPreviewRect(GdiRect card, unsigned index);
int SettingsIconsAddY(int y, unsigned sets);
int SettingsIconsBodyHeight(unsigned sets, unsigned candidates);
void SettingsPaintIconsHeader(int x, int y);
void SettingsPaintIconsCard(GdiRect card, const char *name, bool active);
void SettingsPaintIconsAddHeading(int x, int y, bool empty);
size_t SettingsIconsAssetBytes(const NovaWmSettingsIconsPaint *snapshot, unsigned slot);
bool SettingsPaintIconsSnapshot(const NovaWmSettingsIconsPaint *snapshot, uint64_t generation, GdiRect client,
                                const UINT32 *(*pixels)(void *, unsigned), void *context);
