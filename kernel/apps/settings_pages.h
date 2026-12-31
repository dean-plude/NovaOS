/*
 * settings_pages.h — Settings' pages: their names, ms-settings: names and
 *                    search words
 *
 * Settings is a program (userland/programs/novasettings.c); the shell
 * includes this too, so that Start's search lists the pages and an
 * ms-settings: link names one (docs/design/small-kernel.md).  They are in
 * the order its sidebar shows them.
 */
#pragma once

#include "../include/types.h"

enum {
    SETTINGS_SYSTEM,
    SETTINGS_BLUETOOTH,
    SETTINGS_DISPLAY,
    SETTINGS_SOUND,
    SETTINGS_PERSONALIZE,
    SETTINGS_APPS,
    SETTINGS_STORAGE,
    SETTINGS_NETWORK,
    SETTINGS_WIFI,
    SETTINGS_FIREWALL,
    SETTINGS_ACCOUNTS,
    SETTINGS_TIME_LANGUAGE,
    SETTINGS_PRINTERS,
    SETTINGS_UPDATE,
    SETTINGS_ABOUT,
    SETTINGS_PAGES
};

typedef struct {
    const char *name;
    const char *uri;                 /* its ms-settings: names (space separated) */
    const char *keys;                /* what the search box and Start's search find it by */
} SettingsPage;

static const SettingsPage g_settings_pages[SETTINGS_PAGES] = {
    [SETTINGS_SYSTEM] = { "System", "system recovery",
        "system about pc processor memory uptime recovery reset advanced startup safe mode" },
    [SETTINGS_BLUETOOTH] = { "Bluetooth & devices", "bluetooth connecteddevices devices",
        "bluetooth devices device pair pairing mouse keyboard headset headphones wireless add remove" },
    [SETTINGS_DISPLAY] = { "Display", "display screenrotation",
        "display screen resolution scale monitor dpi arrange multiple displays adapter" },
    [SETTINGS_SOUND] = { "Sound", "sound sound-devices apps-volume",
        "sound audio speakers headphones headset microphone output input device usb volume" },
    [SETTINGS_PERSONALIZE] = { "Personalization", "personalization personalization-background personalization-colors themes",
        "personalization wallpaper background theme colors icons icon set picture" },
    [SETTINGS_APPS] = { "Apps", "appsfeatures installed-apps appsforwebsites",
        "apps installed uninstall remove programs packages msix appx store features" },
    [SETTINGS_STORAGE] = { "Storage", "storagesense savelocations",
        "storage disk drive space memory ram" },
    [SETTINGS_NETWORK] = { "Network", "network network-status network-ethernet network-advancedsettings",
        "network ethernet internet ip dns certificates dhcp gateway adapter" },
    [SETTINGS_WIFI] = { "Wi-Fi", "network-wifi network-wifisettings availablenetworks",
        "wi-fi wifi wireless wlan networks ssid connect join" },
    [SETTINGS_FIREWALL] = { "Firewall", "windowsdefender network-firewall",
        "firewall network security protection public private profile allow app port rule" },
    [SETTINGS_ACCOUNTS] = { "Accounts", "accounts yourinfo otherusers signinoptions",
        "accounts users user add other family password sign in picture administrator switch" },
    [SETTINGS_TIME_LANGUAGE] = { "Time & language", "dateandtime regionformatting regionlanguage keyboard",
        "time language region regional format locale date number currency zone keyboard layout" },
    [SETTINGS_PRINTERS] = { "Printers", "printers",
        "printers printing printer scanner ipp default add network" },
    [SETTINGS_UPDATE] = { "NovaOS Update", "windowsupdate windowsupdate-action windowsupdate-history windowsupdate-options",
        "update updates windows update novaos upgrade version check download install restart channel" },
    [SETTINGS_ABOUT] = { "About", "about",
        "about version fonts licence" },
};

/* The page named by @uri ("ms-settings:display", "display", "Wi-Fi"), or -1 */
static inline int SettingsPageByUri(const char *uri)
{
    static const char scheme[] = "ms-settings:";
    int s = 0;
    while (scheme[s] && (uri[s] | 0x20) == (scheme[s] | 0x20)) s++;
    if (!scheme[s]) uri += s;
    int n = 0;
    while (uri[n] && uri[n] != '?' && uri[n] != '#' && uri[n] != ' ') n++;
    if (!n) return SETTINGS_SYSTEM;                           /* (ms-settings: alone: Windows' home page) */
    for (int i = 0; i < SETTINGS_PAGES; i++) {
        const char *u = g_settings_pages[i].uri;
        while (*u) {                                          /* one of its ms-settings: names */
            int k = 0;
            while (u[k] && u[k] != ' ') k++;
            bool same = k == n;
            for (int j = 0; same && j < n; j++) same = (u[j] | 0x20) == (uri[j] | 0x20);
            if (same) return i;
            u += k;
            while (*u == ' ') u++;
        }
        const char *nm = g_settings_pages[i].name;            /* its name */
        bool same = true;
        for (int j = 0; same && j < n; j++) same = (nm[j] | 0x20) == (uri[j] | 0x20);
        if (same && !nm[n]) return i;
    }
    return -1;
}
