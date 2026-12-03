/* Kernel-side stock Settings capture and accepted paint state. */
#pragma once

#include <stdbool.h>
#include "../../include/nova_wm_settings.h"
#include "../fs/ramfs.h"

struct WND;

/* The broker checks the same live session/paint lease under the desktop and
 * big kernel locks. Full viewport only: native scrollbar bookkeeping can
 * legitimately change when the page falls outside a partial draw. */
bool SettingsIsWindow(const struct WND *window);
uint32_t SettingsScenePaintOperation(const struct WND *window);
bool SettingsDescribeSystemPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                 NovaWmSettingsSystemPaint *out);
bool SettingsCommitSystemPaint(struct WND *window);

/* Ordinary single-head Display is sealed as a complete page. Its hardware
 * modes and labels are all stable observations to revalidate before ACK. */
bool SettingsDescribeDisplayPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                  NovaWmSettingsDisplayPaint *out);
bool SettingsCommitDisplayPaint(struct WND *window);

/* The optional private signature covers the sampled native device identities.
 * Only visible names and slider state appear in the compositor packet. */
bool SettingsDescribeSoundPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                NovaWmSettingsSoundPaint *out, uint32_t *device_signature);
bool SettingsCommitSoundPaint(struct WND *window, const NovaWmSettingsSoundPaint *paint, uint32_t device_signature);

/* Storage reads the file tree and persistence state under FsLock and BKL.
 * PMM consumption is sampled at capture; the disk and navigation stay exact. */
bool SettingsDescribeStoragePaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                  NovaWmSettingsStoragePaint *out);
bool SettingsStoragePaintMatches(const NovaWmSettingsStoragePaint *sealed,
                                  const NovaWmSettingsStoragePaint *live);
bool SettingsCommitStoragePaint(struct WND *window);

/* Capture and copy require the desktop, filesystem and big kernel locks. */
bool SettingsDescribeBackgroundPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                     NovaWmSettingsBackgroundPaint *out);
bool SettingsCopyBackgroundAsset(const struct WND *window, const NovaWmSettingsBackgroundPaint *snapshot,
                                  unsigned slot, size_t offset, void *out, size_t bytes);
bool SettingsCommitBackgroundPaint(struct WND *window, const NovaWmSettingsBackgroundPaint *snapshot);

bool SettingsDescribeAboutPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                NovaWmSettingsAboutPaint *out);
bool SettingsCommitAboutPaint(struct WND *window);

/* Time & language exports only currently visible labels and selection. */
bool SettingsDescribeTimePaint(const struct WND *window, uint64_t generation, uint32_t scale,
                               NovaWmSettingsTimePaint *out);
bool SettingsCommitTimePaint(struct WND *window);

bool SettingsDescribePrintersPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                   NovaWmSettingsPrinterPaint *out);
bool SettingsCommitPrintersPaint(struct WND *window, const NovaWmSettingsPrinterPaint *snapshot);

bool SettingsDescribeNetworkPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                   NovaWmSettingsNetworkPaint *out);
bool SettingsCommitNetworkPaint(struct WND *window, const NovaWmSettingsNetworkPaint *snapshot);

/* The active window and its account are checked in the scene broker. Capture under FS and BKL. */
bool SettingsDescribeAppsPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                               NovaWmSettingsAppsPaint *out,
                               uint32_t icons[][NOVA_WM_SETTINGS_APPS_ICON_PIXELS]);
bool SettingsCommitAppsPaint(struct WND *window, const NovaWmSettingsAppsPaint *paint);
bool AppsPageDescribe(NovaWmSettingsAppsBody *out);
bool AppsPageDescribeRows(NovaWmSettingsAppsBody *out, uint32_t scale,
                          uint32_t icons[][NOVA_WM_SETTINGS_APPS_ICON_PIXELS]);

void BluetoothPageDescribe(NovaWmSettingsBluetoothInfo *out);
void BluetoothPageCommit(const NovaWmSettingsBluetoothInfo *paint);
bool SettingsDescribeBluetoothPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                    NovaWmSettingsBluetoothPaint *out);
bool SettingsCommitBluetoothPaint(struct WND *window, const NovaWmSettingsBluetoothPaint *paint);

typedef char SettingsFirewallIds[NOVA_WM_SETTINGS_FIREWALL_RULES][NOVA_WM_SETTINGS_FIREWALL_ID_BYTES];
void FirewallPageDescribe(NovaWmSettingsFirewallInfo *info, SettingsFirewallIds ids);
void FirewallPageCommit(unsigned count, const SettingsFirewallIds ids);
bool SettingsDescribeFirewallPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                    NovaWmSettingsFirewallPaint *out, SettingsFirewallIds ids);
bool SettingsCommitFirewallPaint(struct WND *window, const NovaWmSettingsFirewallPaint *snapshot,
                                  const SettingsFirewallIds ids);

bool SettingsDescribeWifiPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                               NovaWmSettingsWifiPaint *out);
bool SettingsCommitWifiPaint(struct WND *window, const NovaWmSettingsWifiPaint *paint);

/* Native hit targets are checked separately and never enter the compositor packet. */
typedef uint32_t SettingsAccountIds[NOVA_WM_SETTINGS_ACCOUNT_ROWS + 1];
typedef char SettingsAccountPaths[NOVA_WM_SETTINGS_ACCOUNT_ASSETS][RAMFS_PATH_MAX];
bool SettingsDescribeAccountsPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                    NovaWmSettingsAccountsPaint *out, SettingsAccountIds ids, SettingsAccountPaths paths,
                                    const uint32_t *pictures[NOVA_WM_SETTINGS_ACCOUNT_ASSETS]);
bool SettingsCommitAccountsPaint(struct WND *window, const NovaWmSettingsAccountsPaint *snapshot,
                                  const SettingsAccountIds ids);

/* Hold Desktop, FS then BKL for capture and asset revalidation. */
bool SettingsDescribeIconsPaint(const struct WND *window, uint64_t generation, uint32_t scale,
                                NovaWmSettingsIconsPaint *out);
bool SettingsCopyIconsAsset(const struct WND *window, const NovaWmSettingsIconsPaint *paint,
                            unsigned slot, uint32_t *pixels, size_t bytes);
bool SettingsCommitIconsPaint(struct WND *window, const NovaWmSettingsIconsPaint *paint);
