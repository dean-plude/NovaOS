/*
 * appinfo.c — which apps there are, and their icons (see appinfo.h)
 */

#include "appinfo.h"
#include "shapes.h"

static const AppInfo g_apps[APP_COUNT] = {
    [APP_TERMINAL]    = { "Terminal",               ">_", GDI_C(0x1E,0x1E,0x1E), true,  true  },
    [APP_EXPLORER]    = { "File Explorer",          "",   GDI_C(0xF6,0xCE,0x52), true,  true  },
    [APP_NOTEPAD]     = { "Notepad",                "",   GDI_C(0x4A,0x7B,0xD0), true,  true  },
    [APP_SETTINGS]    = { "Settings",               "",   GDI_C(0x5A,0x5A,0x64), true,  false },
    [APP_CALENDAR]    = { "Calendar",               "",   GDI_C(0xD0,0x40,0x40), true,  false },
    [APP_FIREFOX]     = { "Firefox",                "Fx", GDI_C(0xE6,0x5A,0x1C), true, true },
    [APP_NETSURF]     = { "NetSurf",                "",   GDI_C(0x3A,0x6E,0xF0), true,  true  },
    [APP_STORE]       = { "App Store",              "",   GDI_C(0x18,0x6A,0xD8), true,  false },
    [APP_PHOTOS]      = { "Photos",                 "",   GDI_C(0x2E,0xA0,0x8A), true,  true  },
    [APP_SETUP]       = { "Install NovaOS",         "",   GDI_C(0x1C,0x6E,0xC8), true,  false },
    [APP_WELCOME]     = { "Welcome to NovaOS",      "",   GDI_C(0x2A,0x9A,0x7A), true,  false },
    [APP_XBOX]        = { "Xbox",                   "X",  GDI_C(0x10,0x7C,0x10), false, false },
    [APP_SKYPE]       = { "Skype",                  "S",  GDI_C(0x1E,0x9A,0xE0), false, false },
    [APP_PHOTOSHOP]   = { "Adobe Photoshop 2025",   "Ps", GDI_C(0x05,0x1A,0x2E), false, false },
    [APP_ILLUSTRATOR] = { "Adobe Illustrator 2025", "Ai", GDI_C(0x2A,0x12,0x00), false, false },
    [APP_CLIPCHAMP]   = { "Clipchamp",              "C",  GDI_C(0x7A,0x3C,0xE0), false, false },
    [APP_VSTUDIO]     = { "Visual Studio",          "VS", GDI_C(0x6A,0x2A,0xC8), false, false },
    [APP_PAINT]       = { "Paint",                  "",   GDI_C(0xF2,0xC8,0x3A), false, false },
    [APP_TIPS]        = { "Microsoft Tips",         "",   GDI_C(0xF2,0xD0,0x3A), false, false },
    [APP_POWERPOINT]  = { "PowerPoint",             "P",  GDI_C(0xD0,0x4A,0x28), false, false },
    [APP_BLENDER]     = { "Blender",                "",   GDI_C(0xE8,0x7A,0x22), false, false },
    [APP_BING]        = { "Bing Search",            "b",  GDI_C(0x10,0xA0,0x88), false, false },
    [APP_SOLITAIRE]   = { "Solitaire",              "Sol",GDI_C(0x12,0x6A,0x3A), false, false },
    [APP_TODO]        = { "Microsoft To Do",        "",   GDI_C(0x2A,0x6A,0xE0), false, false },
    [APP_TASKMGR]     = { "Task Manager",           "",   GDI_C(0x1C,0x8C,0x5A), true,  false },
};

const AppInfo *AppGetInfo(AppId id)
{
    return (id >= 0 && id < APP_COUNT) ? &g_apps[id] : &g_apps[APP_TERMINAL];
}

bool AppByName(const char *name, AppId *out)
{
    static const struct { const char *cmd; AppId id; } names[] = {
        { "terminal", APP_TERMINAL },            /* "cmd" runs cmd.exe */
        { "explorer", APP_EXPLORER }, { "files", APP_EXPLORER },
        { "notepad",  APP_NOTEPAD  },
        { "settings", APP_SETTINGS }, { "control", APP_SETTINGS },
        { "calendar", APP_CALENDAR }, { "clock", APP_CALENDAR },
        { "browser",  APP_FIREFOX  },    /* "netsurf" itself runs the program */
        { "photos",   APP_PHOTOS   }, { "pictures", APP_PHOTOS },
        { "store",    APP_STORE    }, { "appstore", APP_STORE },
        { "setup",    APP_SETUP    }, { "installer", APP_SETUP },
        { "welcome",  APP_WELCOME  }, { "oobe", APP_WELCOME },
        { "taskmgr",  APP_TASKMGR  }, { "taskmanager", APP_TASKMGR },
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const char *a = names[i].cmd, *b = name;
        while (*a && (*b | 0x20) == *a) { a++; b++; }
        if (!*a && !*b) { *out = names[i].id; return true; }
    }
    return false;
}

static const char *const g_names[K_COUNT] = {
    "terminal", "file-explorer", "notepad", "settings", "calendar", "web", "app-store", "photos",
    "install-novaos", "welcome", "folder", "folder-documents", "folder-downloads",
    "folder-pictures", "folder-projects", "file", "this-pc",
};

const char *IconKeyName(IconKey k) { return (int)k >= 0 && k < K_COUNT ? g_names[k] : NULL; }

int AppIconKey(AppId id)
{
    switch (id) {
    case APP_TERMINAL: return K_TERMINAL;
    case APP_EXPLORER: return K_EXPLORER;
    case APP_NOTEPAD:  return K_NOTEPAD;
    case APP_SETTINGS: return K_SETTINGS;
    case APP_CALENDAR: return K_CALENDAR;
    case APP_NETSURF: case APP_FIREFOX: return K_WEB;
    case APP_STORE:    return K_STORE;
    case APP_PHOTOS:   return K_PHOTOS;
    case APP_SETUP:    return K_SETUP;
    case APP_WELCOME:  return K_WELCOME;
    default:           return -1;
    }
}

static void letter_tile(const AppInfo *a, int x, int y, int s)
{
    tile(x, y, s, lighten(a->color, 40), a->color);
    if (a->label[0]) {
        GdiColor fg = (a->color == GDI_WHITE) ? GDI_BLACK : GDI_WHITE;
        GdiTextCenter(x, y + (s - GDI_FONT_H) / 2, s, a->label, fg);
    }
}

void AppDrawIcon(AppId id, int x, int y, int s)
{
    if (!IconDraw(IconSetApp(id), x, y, s)) AppDrawBuiltinIcon(id, x, y, s);   /* the chosen icon set's (shell.c) */
}

void AppDrawBuiltinIcon(AppId id, int x, int y, int s)
{
    GdiColor w = GDI_WHITE;
    switch (id) {
    case APP_TERMINAL: {
        static const P chev[] = { {28,34}, {44,50}, {28,66} }, cur[] = { {52,68}, {72,68} };
        tile(x, y, s, GDI_C(0x4A, 0x50, 0x5E), GDI_C(0x1E, 0x21, 0x28));
        poly(chev, 3, false, x, y, s, w);
        poly(cur, 2, false, x, y, s, GDI_C(0x5C, 0xC8, 0xFF));
        break; }
    case APP_EXPLORER:
        tile(x, y, s, GDI_C(0xFF, 0xCF, 0x4D), GDI_C(0xF0, 0x98, 0x1C));
        poly(G_FOLDER, 6, true, x, y, s, w);
        break;
    case APP_NOTEPAD: {
        static const P l1[] = { {40,52}, {60,52} }, l2[] = { {40,66}, {60,66} };
        tile(x, y, s, GDI_C(0x62, 0xA4, 0xFF), GDI_C(0x2A, 0x64, 0xE0));
        poly(G_PAGE, 5, true, x, y, s, w); poly(G_FOLD, 3, false, x, y, s, w);
        poly(l1, 2, false, x, y, s, w); poly(l2, 2, false, x, y, s, w);
        break; }
    case APP_SETTINGS: {
        GdiColor top = GDI_C(0x8A, 0x93, 0xA4), bot = GDI_C(0x4A, 0x52, 0x62);
        tile(x, y, s, top, bot);
        int cx = x + s / 2, cy = y + s / 2;
        static const signed char dir[8][2] = { {0,-30},{21,-21},{30,0},{21,21},{0,30},{-21,21},{-30,0},{-21,-21} };
        for (int i = 0; i < 8; i++)
            GdiLine(pt(cx, cy, s, 0, 0), pt(cx, cy, s, dir[i][0], dir[i][1]), s * 16 * 14 / 100, w);
        GdiFillCircle(cx, cy, s * 24 / 100, w);
        GdiFillCircle(cx, cy, s * 10 / 100, GdiLerp(top, bot, 128));
        break; }
    case APP_CALENDAR: {
        static const P body[] = { {20,26}, {80,26}, {80,80}, {20,80} }, hdr[] = { {20,42}, {80,42} };
        static const P r1[] = { {36,18}, {36,32} }, r2[] = { {64,18}, {64,32} };
        tile(x, y, s, GDI_C(0xFF, 0x7A, 0x6E), GDI_C(0xE0, 0x3C, 0x3C));
        poly(body, 4, true, x, y, s, w); poly(hdr, 2, false, x, y, s, w);
        poly(r1, 2, false, x, y, s, w); poly(r2, 2, false, x, y, s, w);
        if (s >= 36) GdiTextCenter(x, y + s * 61 / 100 - GDI_FONT_H / 2, s, "31", w);
        else {
            for (int i = 0; i < 3; i++)
                GdiFillCircle(x + s * (34 + 16 * i) / 100, y + s * 62 / 100, s > 20 ? 2 : 1, w);
        }
        break; }
    case APP_FIREFOX:
    case APP_NETSURF: {
        static const P eq[] = { {18,50}, {82,50} };
        tile(x, y, s, GDI_C(0x5E, 0x8E, 0xFF), GDI_C(0x2A, 0x4C, 0xD6));
        ring(x, y, s, 50, 50, 32, 32, w); ring(x, y, s, 50, 50, 14, 32, w);
        poly(eq, 2, false, x, y, s, w);
        break; }
    case APP_PHOTOS: {
        static const P mt[] = { {18,74}, {40,48}, {56,64}, {66,55}, {82,74} };
        static const P base[] = { {18,74}, {82,74} };
        tile(x, y, s, GDI_C(0x4F, 0xDB, 0xC8), GDI_C(0x16, 0x94, 0xA8));
        poly(mt, 5, false, x, y, s, w); poly(base, 2, false, x, y, s, w);
        GdiFillCircle(x + s * 66 / 100, y + s * 32 / 100, s * 8 / 100 + 1, w);
        break; }
    case APP_SETUP: {
        /* a disc over a drive: installing */
        tile(x, y, s, GDI_C(0x5A, 0xA8, 0xF0), GDI_C(0x1C, 0x5E, 0xB8));
        static const P drive[] = { {20,60}, {80,60}, {80,82}, {20,82} };
        poly(drive, 4, true, x, y, s, w);
        GdiFillCircle(x + s * 70 / 100, y + s * 71 / 100, s * 4 / 100 + 1, w);
        static const P arrow[] = { {50,16}, {50,48} }, head[] = { {38,36}, {50,48}, {62,36} };
        poly(arrow, 2, false, x, y, s, w);
        poly(head, 3, false, x, y, s, w);
        break; }
    case APP_WELCOME: {
        /* a person: setting up who uses this PC */
        static const P shoulders[] = { {24,82}, {28,66}, {40,58}, {60,58}, {72,66}, {76,82} };
        tile(x, y, s, GDI_C(0x5C, 0xD6, 0xA8), GDI_C(0x1E, 0x8A, 0x6A));
        ring(x, y, s, 50, 34, 13, 13, w);
        poly(shoulders, 6, false, x, y, s, w);
        break; }
    case APP_TASKMGR: {
        /* a performance graph in a window */
        static const P frame[] = { {18,24}, {82,24}, {82,76}, {18,76} };
        static const P line[] = { {24,62}, {36,62}, {44,40}, {54,58}, {62,34}, {70,52}, {76,52} };
        tile(x, y, s, GDI_C(0x4E, 0xD0, 0x8E), GDI_C(0x16, 0x84, 0x52));
        poly(frame, 4, true, x, y, s, w);
        poly(line, 7, false, x, y, s, w);
        break; }
    case APP_STORE: {
        /* a shopping bag */
        static const P bag[] = { {24,40}, {76,40}, {80,82}, {20,82} };
        static const P handle[] = { {38,40}, {38,32}, {44,22}, {56,22}, {62,32}, {62,40} };
        tile(x, y, s, GDI_C(0x4A, 0xA8, 0xFF), GDI_C(0x18, 0x6A, 0xD8));
        poly(handle, 6, false, x, y, s, w);
        poly(bag, 4, true, x, y, s, w);
        break; }
    default:
        letter_tile(AppGetInfo(id), x, y, s);
        break;
    }
}
