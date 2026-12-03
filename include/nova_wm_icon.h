/* Artwork identifiers and resolved icons for the private compositor protocol. */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Persisted in ordinary shell paint data. */
typedef enum {
    APP_TERMINAL = 0, APP_EXPLORER = 1, APP_NOTEPAD = 2, APP_SETTINGS = 3,
    APP_CALENDAR = 4, APP_NETSURF = 5, APP_STORE = 6, APP_PHOTOS = 7,
    APP_SETUP = 8, APP_WELCOME = 9, APP_XBOX = 10, APP_SKYPE = 11,
    APP_PHOTOSHOP = 12, APP_ILLUSTRATOR = 13, APP_CLIPCHAMP = 14, APP_VSTUDIO = 15,
    APP_PAINT = 16, APP_TIPS = 17, APP_POWERPOINT = 18, APP_BLENDER = 19,
    APP_BING = 20, APP_SOLITAIRE = 21, APP_TODO = 22, APP_FIREFOX = 23,
    APP_TASKMGR = 24, APP_COUNT = 25,
} AppId;

typedef enum {
    GL_PC = 0, GL_DOCUMENTS = 1, GL_DOWNLOADS = 2, GL_PICTURES = 3,
    GL_PERSON = 4, GL_CODE = 5, GL_WINDOWS = 6, GL_FOLDER = 7, GL_FILE = 8,
    GL_PLUS = 9, GL_SEARCH = 10, GL_NETWORK = 11, GL_NETWORK_OFF = 12,
    GL_CHEVRON = 13, GL_BACK = 14, GL_UP = 15, GL_NOVA = 16, GL_GEAR = 17,
    GL_POWER = 18, GL_SPEAKER = 19, GL_PRINTER = 20, GL_SHIELD = 21, GL_BLUETOOTH = 22,
} Glyph;

typedef enum {
    FOLDER_PLAIN = 0, FOLDER_DOCUMENTS = 1, FOLDER_DOWNLOADS = 2,
    FOLDER_PICTURES = 3, FOLDER_PROJECTS = 4,
} FolderKind;

enum {
    NOVA_WM_ICON_NONE = 0,
    NOVA_WM_ICON_ARGB = 1,
    NOVA_WM_ICON_APP = 2,
    NOVA_WM_ICON_PROGRAM = 3,
    NOVA_WM_ICON_FOLDER = 4,
    NOVA_WM_ICON_FILE = 5,
    NOVA_WM_ICON_PC = 6,
};

typedef struct NovaWmIconPaint {
    uint32_t kind;
    uint32_t app_id;      /* AppId or FolderKind, according to kind */
    uint32_t color;       /* fallback tile color, 0x00BBGGRR */
    char label[4];        /* fallback app label or program initial, NUL-terminated */
} NovaWmIconPaint;

_Static_assert(offsetof(NovaWmIconPaint, label) == 12, "WM icon label layout");
_Static_assert(sizeof(NovaWmIconPaint) == 16, "WM icon paint ABI");
