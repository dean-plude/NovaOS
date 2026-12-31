/*
 * appinfo.h — which apps there are, and their icons
 *
 * Part of novaui.dll (novaui.h includes this).
 */

#pragma once

#include "../../kernel/include/types.h"
#include "../../kernel/gdi/gdi.h"
#include "icon.h"

typedef enum {
    /* Built in */
    APP_TERMINAL,
    /* Programs of their own: C:\Windows\System32\explorer.exe and notepad.exe */
    APP_EXPLORER, APP_NOTEPAD,
    APP_SETTINGS,
    /* The same: calendar.exe */
    APP_CALENDAR,
    /* A Windows program: C:\Programs\NetSurf\netsurf.exe */
    APP_NETSURF,
    /* The App Store (downloads open-source Windows programs), and Photos: photos.exe */
    APP_STORE, APP_PHOTOS,
    /* The installer: puts NovaOS on a disk */
    APP_SETUP,
    /* The first-boot setup of an installed system: name, display */
    APP_WELCOME,
    /* Placeholders for apps NovaOS cannot run yet */ APP_XBOX, APP_SKYPE, APP_PHOTOSHOP,
    APP_ILLUSTRATOR, APP_CLIPCHAMP, APP_VSTUDIO, APP_PAINT, APP_TIPS,
    APP_POWERPOINT, APP_BLENDER, APP_BING, APP_SOLITAIRE, APP_TODO,
    APP_FIREFOX,
    /* A Windows program: C:\Windows\System32\taskmgr.exe (Ctrl+Shift+Esc) */
    APP_TASKMGR,
    APP_COUNT
} AppId;

typedef struct {
    const char *name;        /* display name */
    const char *label;       /* 1-2 letter tile label (placeholders) */
    GdiColor    color;       /* tile / accent colour */
    bool        builtin;
    bool        multi;       /* may have several windows */
} AppInfo;

const AppInfo *AppGetInfo(AppId id);
/* The app a command calls @name ("nova-app:calendar", the Terminal's
 * "start files"), any case */
bool AppByName(const char *name, AppId *out);

/* The app's icon: the chosen icon set's, or the built-in drawing */
void AppDrawIcon(AppId id, int x, int y, int size);
void AppDrawBuiltinIcon(AppId id, int x, int y, int size);   /* ... always the drawing */

/* The icons a set may have, and their files' names without .ico or .png
 * (NULL past the end) */
typedef enum {
    K_TERMINAL, K_EXPLORER, K_NOTEPAD, K_SETTINGS, K_CALENDAR, K_WEB, K_STORE, K_PHOTOS,
    K_SETUP, K_WELCOME, K_FOLDER, K_DOCUMENTS, K_DOWNLOADS, K_PICTURES, K_PROJECTS,
    K_FILE, K_PC, K_COUNT
} IconKey;
const char *IconKeyName(IconKey k);
int AppIconKey(AppId id);                            /* -1: the app has none */

/* The icon set's image for an app, or NULL to draw the built-in one
 * (shell.c) */
GdiIcon *IconSetApp(AppId id);
