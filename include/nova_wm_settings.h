/* Private stock Settings paint state for one compositor scene. */
#pragma once

#include <stddef.h>
#include "nova_wm.h"
#include "nova_wm_icon.h"
#include "nova_wm_scroll.h"
#include "nova_wm_wallpaper.h"

#define NOVA_WM_SETTINGS_MAX_NAV 16
#define NOVA_WM_SETTINGS_RECOVERY_NOTE_MAX 96

typedef struct NovaWmSettingsNavRow {
    uint32_t glyph, current;
    char label[32];
} NovaWmSettingsNavRow;

typedef struct NovaWmSettingsNavigation {
    uint32_t count, find;
    char query[32];
    NovaWmScrollPaint bar;
    NovaWmSettingsNavRow rows[NOVA_WM_SETTINGS_MAX_NAV];
} NovaWmSettingsNavigation;

typedef struct NovaWmSettingsSystemInfo {
    char cpu[64], memory[48], uptime[32], version[64];
} NovaWmSettingsSystemInfo;

typedef struct NovaWmSettingsSystemPaint {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;      /* position that painted the content before end-of-paint clamping */
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    uint32_t recovery_confirm;
    char recovery_note[NOVA_WM_SETTINGS_RECOVERY_NOTE_MAX];
    NovaWmSettingsSystemInfo system;
} NovaWmSettingsSystemPaint;

#define NOVA_WM_SETTINGS_DISPLAY_MAX_MODES 32
#define NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS 4

enum {
    NOVA_WM_SETTINGS_DISPLAY_ADAPTER = 1u << 0,
    NOVA_WM_SETTINGS_DISPLAY_PAGE_FLIP = 1u << 1,
    NOVA_WM_SETTINGS_DISPLAY_DRAG = 1u << 2,
};

typedef struct NovaWmSettingsResolution {
    uint32_t active;
    char text[32];
} NovaWmSettingsResolution;

typedef struct NovaWmSettingsDisplayHead {
    int32_t x, y, width, height;
} NovaWmSettingsDisplayHead;

typedef struct NovaWmSettingsDisplayInfo {
    uint32_t mode_count, dpi, flags, reserved;   /* dpi is 0 when there are no DPI chips */
    char resolution[96], scale[48], driver[64], adapter[96];
    NovaWmSettingsResolution modes[NOVA_WM_SETTINGS_DISPLAY_MAX_MODES];
    uint32_t head_count, selected_head;
    char selected_label[32];
    NovaWmSettingsDisplayHead heads[NOVA_WM_SETTINGS_DISPLAY_MAX_HEADS];
} NovaWmSettingsDisplayInfo;

typedef struct NovaWmSettingsDisplayPaint {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsDisplayInfo display;
} NovaWmSettingsDisplayPaint;

#define NOVA_WM_SETTINGS_SOUND_DEVICES 8
enum {
    NOVA_WM_SETTINGS_SOUND_DEFAULT = 1u << 0,
    NOVA_WM_SETTINGS_SOUND_MUTED = 1u << 1,
};

typedef struct {
    uint32_t volume, flags;
    char name[96];
} NovaWmSettingsSoundDevice;

typedef struct {
    uint32_t output_count, input_count;
    NovaWmSettingsSoundDevice output[NOVA_WM_SETTINGS_SOUND_DEVICES];
    NovaWmSettingsSoundDevice input[NOVA_WM_SETTINGS_SOUND_DEVICES];
} NovaWmSettingsSoundInfo;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsSoundInfo sound;
} NovaWmSettingsSoundPaint;

_Static_assert(sizeof(NovaWmSettingsSoundDevice) == 104, "WM Sound device ABI");
_Static_assert(offsetof(NovaWmSettingsSoundPaint, sound) == 776, "WM Settings Sound layout");
_Static_assert(sizeof(NovaWmSettingsSoundPaint) == 2448, "WM Settings Sound ABI");

_Static_assert(sizeof(NovaWmSettingsResolution) == 36, "WM Settings resolution ABI");
_Static_assert(offsetof(NovaWmSettingsDisplayPaint, display) == 776, "WM Settings Display layout");
_Static_assert(sizeof(NovaWmSettingsDisplayPaint) == 2352, "WM Settings Display ABI");

typedef struct NovaWmSettingsMemoryReading {
    uint32_t fill, reserved;
    char text[64];
} NovaWmSettingsMemoryReading;

typedef struct NovaWmSettingsStorageInfo {
    uint64_t memory_total_pages;
    uint32_t disk_fill, reserved;
    char disk_text[64];
    NovaWmSettingsMemoryReading memory;
} NovaWmSettingsStorageInfo;

typedef struct NovaWmSettingsStoragePaint {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsStorageInfo storage;
} NovaWmSettingsStoragePaint;

_Static_assert(offsetof(NovaWmSettingsStoragePaint, storage) == 776, "WM Settings Storage layout");
_Static_assert(offsetof(NovaWmSettingsStorageInfo, memory) == 80, "WM Settings Storage PMM observation");
_Static_assert(sizeof(NovaWmSettingsStoragePaint) == 928, "WM Settings Storage ABI");

#define NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES 64
#define NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES 16
#define NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP 256
#define NOVA_WM_SETTINGS_BACKGROUND_MAX_ASSET_BYTES \
    (NOVA_WM_WALLPAPER_MAX_BYTES + 4u * NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES * NOVA_WM_WALLPAPER_THUMB_PIXELS)

typedef struct NovaWmSettingsBackgroundPicture {
    uint32_t active, thumbnail;
    char name[NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP];
} NovaWmSettingsBackgroundPicture;

typedef struct NovaWmSettingsBackgroundCandidate {
    char name[NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP];
    char folder[NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP];
} NovaWmSettingsBackgroundCandidate;

typedef struct NovaWmSettingsBackgroundPaint {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    uint32_t theme, pictures, candidates, reserved;
    NovaWmWallpaperImage aurora;
    NovaWmSettingsBackgroundPicture picture[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES];
    NovaWmSettingsBackgroundCandidate candidate[NOVA_WM_SETTINGS_BACKGROUND_MAX_CANDIDATES];
} NovaWmSettingsBackgroundPaint;

_Static_assert(offsetof(NovaWmSettingsBackgroundPaint, theme) == 776, "WM Settings Background layout");
_Static_assert(sizeof(NovaWmSettingsBackgroundPaint) == 25904, "WM Settings Background ABI");

typedef struct NovaWmSettingsAboutPaint {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    char version[96];
} NovaWmSettingsAboutPaint;

_Static_assert(offsetof(NovaWmSettingsAboutPaint, version) == 776, "WM Settings About layout");
_Static_assert(sizeof(NovaWmSettingsAboutPaint) == 872, "WM Settings About ABI");

#define NOVA_WM_SETTINGS_TIME_FORMATS 15

typedef struct NovaWmSettingsTimeInfo {
    uint32_t active_format, reserved;  /* Index plus one. Zero for a format outside the list. */
    char regional[64], zone[64], keyboard[64];
} NovaWmSettingsTimeInfo;

typedef struct NovaWmSettingsTimePaint {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsTimeInfo time;
} NovaWmSettingsTimePaint;

_Static_assert(offsetof(NovaWmSettingsTimePaint, time) == 776, "WM Settings Time & language layout");
_Static_assert(sizeof(NovaWmSettingsTimePaint) == 976, "WM Settings Time & language ABI");

#define NOVA_WM_SETTINGS_APPS_MAX_ROWS 32
#define NOVA_WM_SETTINGS_APPS_ICON_SIDE 32
#define NOVA_WM_SETTINGS_APPS_ICON_PIXELS (4 * NOVA_WM_SETTINGS_APPS_ICON_SIDE * NOVA_WM_SETTINGS_APPS_ICON_SIDE)

enum {
    NOVA_WM_SETTINGS_APP_SELECTED = 1,
    NOVA_WM_SETTINGS_APP_CONFIRM = 2,
    NOVA_WM_SETTINGS_APP_RUNNING = 4,
};

typedef struct {
    uint32_t flags;
    NovaWmIconPaint icon;
    char name[64], detail[120];
} NovaWmSettingsAppsRow;

typedef struct {
    uint32_t total, first, count, note_present;
    char note[160];
    NovaWmSettingsAppsRow rows[NOVA_WM_SETTINGS_APPS_MAX_ROWS];
} NovaWmSettingsAppsBody;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsAppsBody apps;
} NovaWmSettingsAppsPaint;

_Static_assert(sizeof(NovaWmSettingsAppsRow) == 204, "WM Apps row ABI");
_Static_assert(offsetof(NovaWmSettingsAppsPaint, apps) == 776, "WM Settings Apps layout");
_Static_assert(sizeof(NovaWmSettingsAppsPaint) == 7480, "WM Settings Apps ABI");

#define NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS 16

enum {
    NOVA_WM_BLUETOOTH_RADIO = 1,
    NOVA_WM_BLUETOOTH_SCANNED = 2,
    NOVA_WM_BLUETOOTH_SEARCHING = 4,
    NOVA_WM_BLUETOOTH_ROW_SELECTED = 1,
    NOVA_WM_BLUETOOTH_ROW_CONNECTED = 2,
    NOVA_WM_BLUETOOTH_BUTTON_NONE = 0,
    NOVA_WM_BLUETOOTH_BUTTON_PAIR = 1,
    NOVA_WM_BLUETOOTH_BUTTON_REMOVE = 2,
};

typedef struct {
    uint32_t flags, button;
    char name[64], detail[128];
} NovaWmSettingsBluetoothRow;

typedef struct {
    uint32_t flags, count, paired, reserved;
    char state[128], note[160];
    NovaWmSettingsBluetoothRow rows[NOVA_WM_SETTINGS_BLUETOOTH_MAX_ROWS];
} NovaWmSettingsBluetoothInfo;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsBluetoothInfo bluetooth;
} NovaWmSettingsBluetoothPaint;

_Static_assert(sizeof(NovaWmSettingsBluetoothRow) == 200, "WM Bluetooth row ABI");
_Static_assert(offsetof(NovaWmSettingsBluetoothPaint, bluetooth) == 776, "WM Settings Bluetooth layout");
_Static_assert(sizeof(NovaWmSettingsBluetoothPaint) == 4280, "WM Settings Bluetooth ABI");

#define NOVA_WM_SETTINGS_WIFI_MAX_ROWS 6

enum {
    NOVA_WM_WIFI_HAVE = 1,
    NOVA_WM_WIFI_CONNECTED = 2,
    NOVA_WM_WIFI_SCANNED = 4,
    NOVA_WM_WIFI_USER_FOCUS = 8,
    NOVA_WM_WIFI_CERTIFICATE = 16,
    NOVA_WM_WIFI_ROW_SECURE = 1,
    NOVA_WM_WIFI_ROW_ENTERPRISE = 2,
    NOVA_WM_WIFI_ROW_CONNECTED = 4,
};

typedef struct {
    uint32_t flags, quality;
    char name[40], detail[128];
} NovaWmSettingsWifiRow;

typedef struct {
    uint32_t flags, count, masked_length;
    int32_t selected;
    char adapter[128], state[96], user[64], more[32], note[160];
    NovaWmSettingsWifiRow rows[NOVA_WM_SETTINGS_WIFI_MAX_ROWS];
} NovaWmSettingsWifiInfo;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsWifiInfo wifi;
} NovaWmSettingsWifiPaint;

_Static_assert(sizeof(NovaWmSettingsWifiRow) == 176, "WM Wi-Fi row ABI");
_Static_assert(offsetof(NovaWmSettingsWifiPaint, wifi) == 776, "WM Settings Wi-Fi layout");
_Static_assert(sizeof(NovaWmSettingsWifiPaint) == 2328, "WM Settings Wi-Fi ABI");

#define NOVA_WM_SETTINGS_ICONS_MAX_SETS 17
#define NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES 12
#define NOVA_WM_SETTINGS_ICONS_PREVIEWS 6
#define NOVA_WM_SETTINGS_ICONS_SIDE 48
#define NOVA_WM_SETTINGS_ICONS_MAX_ASSETS (NOVA_WM_SETTINGS_ICONS_MAX_SETS * NOVA_WM_SETTINGS_ICONS_PREVIEWS)
#define NOVA_WM_SETTINGS_ICONS_MAX_BYTES (4u * 4u * NOVA_WM_SETTINGS_ICONS_SIDE * NOVA_WM_SETTINGS_ICONS_SIDE)

typedef struct {
    uint32_t active, reserved;
    char name[NOVA_WM_SETTINGS_BACKGROUND_NAME_CAP];
    NovaWmIconPaint preview[NOVA_WM_SETTINGS_ICONS_PREVIEWS];
} NovaWmSettingsIconSet;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    uint32_t sets, candidates;
    NovaWmSettingsIconSet set[NOVA_WM_SETTINGS_ICONS_MAX_SETS];
    NovaWmSettingsBackgroundCandidate candidate[NOVA_WM_SETTINGS_ICONS_MAX_CANDIDATES];
} NovaWmSettingsIconsPaint;

_Static_assert(sizeof(NovaWmSettingsIconSet) == 360, "WM Settings icon set ABI");
_Static_assert(offsetof(NovaWmSettingsIconsPaint, set) == 784, "WM Settings Icons layout");
_Static_assert(sizeof(NovaWmSettingsIconsPaint) == 13048, "WM Settings Icons ABI");

_Static_assert(sizeof(NovaWmSettingsNavRow) == 40, "WM Settings nav row ABI");
_Static_assert(sizeof(NovaWmSettingsNavigation) == 716, "WM Settings navigation ABI");
_Static_assert(offsetof(NovaWmSettingsSystemPaint, navigation) == 60, "WM Settings navigation layout");
_Static_assert(sizeof(NovaWmSettingsSystemPaint) == 1088, "WM Settings System ABI");

#define NOVA_WM_SETTINGS_PRINTER_ROWS 5
#define NOVA_WM_SETTINGS_PRINTER_MAX 32

typedef struct {
    uint32_t primary;
    char name[128], status[300];
} NovaWmSettingsPrinterRow;

typedef struct {
    uint32_t count, focused;
    char address[160], error[96], more[64];
    NovaWmSettingsPrinterRow rows[NOVA_WM_SETTINGS_PRINTER_ROWS];
} NovaWmSettingsPrinterInfo;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsPrinterInfo printers;
} NovaWmSettingsPrinterPaint;

_Static_assert(offsetof(NovaWmSettingsPrinterPaint, printers) == 776, "WM Settings Printers layout");
_Static_assert(sizeof(NovaWmSettingsPrinterPaint) == 3264, "WM Settings Printers ABI");

#define NOVA_WM_SETTINGS_NETWORK_FIELDS 5
#define NOVA_WM_SETTINGS_NETWORK_ROWS 20

enum {
    NOVA_WM_NET_ABSENT, NOVA_WM_NET_DOWN, NOVA_WM_NET_WAITING, NOVA_WM_NET_IPV6, NOVA_WM_NET_READY,
};

typedef struct {
    char label[40], value[128];
} NovaWmSettingsNetworkRow;

typedef struct {
    uint32_t state, dot, editing, manual, focus, count;
    char fields[NOVA_WM_SETTINGS_NETWORK_FIELDS][16], error[96];
    NovaWmSettingsNetworkRow rows[NOVA_WM_SETTINGS_NETWORK_ROWS];
} NovaWmSettingsNetworkInfo;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsNetworkInfo network;
} NovaWmSettingsNetworkPaint;

_Static_assert(offsetof(NovaWmSettingsNetworkPaint, network) == 776, "WM Settings Network layout");
_Static_assert(sizeof(NovaWmSettingsNetworkPaint) == 4336, "WM Settings Network ABI");

#define NOVA_WM_SETTINGS_FIREWALL_RULES 6
#define NOVA_WM_SETTINGS_FIREWALL_ID_BYTES 48

typedef struct {
    uint32_t enabled;
    char name[128], detail[128];
} NovaWmSettingsFirewallRule;

enum {
    NOVA_WM_FIREWALL_ENABLED = 1u << 0,
    NOVA_WM_FIREWALL_BLOCK_ALL = 1u << 1,
    NOVA_WM_FIREWALL_DEFAULT_IN = 1u << 2,
};

typedef struct {
    uint32_t connected, category, active_profiles, count;
    uint32_t profile[3];
    char network[64], header[48], footer[96], note[96];
    NovaWmSettingsFirewallRule rules[NOVA_WM_SETTINGS_FIREWALL_RULES];
} NovaWmSettingsFirewallInfo;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsFirewallInfo firewall;
} NovaWmSettingsFirewallPaint;

_Static_assert(offsetof(NovaWmSettingsFirewallPaint, firewall) == 776, "WM Settings Firewall layout");
_Static_assert(sizeof(NovaWmSettingsFirewallPaint) == 2672, "WM Settings Firewall ABI");

#define NOVA_WM_SETTINGS_ACCOUNT_ROWS 16
#define NOVA_WM_SETTINGS_ACCOUNT_ASSETS 24
#define NOVA_WM_SETTINGS_ACCOUNT_ASSET_BYTES (NOVA_WM_WALLPAPER_THUMB_HEIGHT * NOVA_WM_WALLPAPER_THUMB_HEIGHT * sizeof(uint32_t))
#define NOVA_WM_SETTINGS_PASSWORD_DOTS 28

enum {
    NOVA_WM_ACCOUNTS_OVERVIEW, NOVA_WM_ACCOUNTS_ADD, NOVA_WM_ACCOUNTS_PASSWORD,
    NOVA_WM_ACCOUNTS_TYPE, NOVA_WM_ACCOUNTS_REMOVE, NOVA_WM_ACCOUNTS_PICTURES,
};

typedef struct {
    uint32_t initial;
    char name[64], status[96];
} NovaWmSettingsAccountRow;

typedef struct {
    uint32_t page, count, admin, password, fields, focus, dots[3];
    uint32_t images, picture_selection;
    char note[96], user_name[24], explanation[160];
    NovaWmSettingsAccountRow current, others[NOVA_WM_SETTINGS_ACCOUNT_ROWS];
} NovaWmSettingsAccountsInfo;

typedef struct {
    uint64_t generation;
    int32_t width, height;
    uint32_t scale;
    int32_t content_pos;
    NovaWmScrollPaint content_bar;
    NovaWmSettingsNavigation navigation;
    NovaWmSettingsAccountsInfo accounts;
    uint32_t reserved[2];
} NovaWmSettingsAccountsPaint;

_Static_assert(offsetof(NovaWmSettingsAccountsPaint, accounts) == 776, "WM Settings Accounts layout");
_Static_assert(sizeof(NovaWmSettingsAccountsPaint) == 3896, "WM Settings Accounts ABI");

static inline size_t NovaWmSettingsPaintBytes(uint32_t operation)
{
    switch (operation) {
    case NOVA_WM_SCENE_SETTINGS_SYSTEM: return sizeof(NovaWmSettingsSystemPaint);
    case NOVA_WM_SCENE_SETTINGS_DISPLAY: return sizeof(NovaWmSettingsDisplayPaint);
    case NOVA_WM_SCENE_SETTINGS_SOUND: return sizeof(NovaWmSettingsSoundPaint);
    case NOVA_WM_SCENE_SETTINGS_STORAGE: return sizeof(NovaWmSettingsStoragePaint);
    case NOVA_WM_SCENE_SETTINGS_BACKGROUND: return sizeof(NovaWmSettingsBackgroundPaint);
    case NOVA_WM_SCENE_SETTINGS_ICONS: return sizeof(NovaWmSettingsIconsPaint);
    case NOVA_WM_SCENE_SETTINGS_TIME_LANGUAGE: return sizeof(NovaWmSettingsTimePaint);
    case NOVA_WM_SCENE_SETTINGS_ABOUT: return sizeof(NovaWmSettingsAboutPaint);
    case NOVA_WM_SCENE_SETTINGS_APPS: return sizeof(NovaWmSettingsAppsPaint);
    case NOVA_WM_SCENE_SETTINGS_PRINTERS: return sizeof(NovaWmSettingsPrinterPaint);
    case NOVA_WM_SCENE_SETTINGS_NETWORK: return sizeof(NovaWmSettingsNetworkPaint);
    case NOVA_WM_SCENE_SETTINGS_WIFI: return sizeof(NovaWmSettingsWifiPaint);
    case NOVA_WM_SCENE_SETTINGS_FIREWALL: return sizeof(NovaWmSettingsFirewallPaint);
    case NOVA_WM_SCENE_SETTINGS_BLUETOOTH: return sizeof(NovaWmSettingsBluetoothPaint);
    case NOVA_WM_SCENE_SETTINGS_ACCOUNTS: return sizeof(NovaWmSettingsAccountsPaint);
    default: return 0;
    }
}
