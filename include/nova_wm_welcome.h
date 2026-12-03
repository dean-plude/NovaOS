/* Private ordinary Welcome client snapshot followed by optional icon pixels. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "nova_wm_icon.h"

#define NOVA_WM_WELCOME_NAME_MAX 20u
#define NOVA_WM_WELCOME_ICON_SIDE 48u
#define NOVA_WM_WELCOME_ICON_MAX_PIXELS (4u * NOVA_WM_WELCOME_ICON_SIDE * NOVA_WM_WELCOME_ICON_SIDE)
#define NOVA_WM_WELCOME_TZ_ROWS 16u
#define NOVA_WM_WELCOME_TZ_FIND 24u
#define NOVA_WM_WELCOME_KBD_ROWS 16u
#define NOVA_WM_WELCOME_KBD_TEST 40u
#define NOVA_WM_WELCOME_MODE_COUNT 20u
#define NOVA_WM_WELCOME_MAX_BYTES (sizeof(NovaWmWelcomePaint) + sizeof(NovaWmWelcomeTimezone) + \
                                   NOVA_WM_WELCOME_ICON_MAX_PIXELS * sizeof(uint32_t))

enum {
    NOVA_WM_WELCOME_INTRO,
    NOVA_WM_WELCOME_NAME,
    NOVA_WM_WELCOME_TIMEZONE,
    NOVA_WM_WELCOME_KEYBOARD,
    NOVA_WM_WELCOME_DISPLAY,
    NOVA_WM_WELCOME_FINISH,
};

typedef struct {
    uint64_t generation;
    uint32_t width, height, scale, page, name_bytes, shortcut;
    NovaWmIconPaint icon;       /* ARGB tail is (48 * scale) square */
    char name[NOVA_WM_WELCOME_NAME_MAX + 1];
    uint8_t reserved_tail[3];
} NovaWmWelcomePaint;

typedef struct {
    uint32_t count, selected;
    char headline[100], find[NOVA_WM_WELCOME_TZ_FIND + 1], reserved[3];
    char rows[NOVA_WM_WELCOME_TZ_ROWS][128];
} NovaWmWelcomeTimezone;

typedef struct {
    uint16_t base, accent;    /* ASCII base, or zero for the unsupported-glyph box */
} NovaWmWelcomeGlyph;

typedef struct {
    uint32_t count, selected, test_count;   /* selected is a one-based visible row, or zero */
    NovaWmWelcomeGlyph test[NOVA_WM_WELCOME_KBD_TEST];
    char rows[NOVA_WM_WELCOME_KBD_ROWS][48];
} NovaWmWelcomeKeyboard;

typedef struct {
    uint32_t count, selected;  /* selected is a one-based slot, or zero */
    char headline[112];
    char modes[NOVA_WM_WELCOME_MODE_COUNT][28];  /* empty slots have no mode */
} NovaWmWelcomeDisplay;

typedef struct {
    char headline[40];
} NovaWmWelcomeFinish;

_Static_assert(sizeof(NovaWmWelcomeGlyph) == 4, "Welcome keyboard glyph ABI");
_Static_assert(sizeof(NovaWmWelcomeKeyboard) == 940, "Welcome keyboard paint ABI");
_Static_assert(sizeof(NovaWmWelcomeDisplay) == 680, "Welcome display paint ABI");
_Static_assert(sizeof(NovaWmWelcomeFinish) == 40, "Welcome finish paint ABI");
_Static_assert(sizeof(NovaWmWelcomeKeyboard) <= sizeof(NovaWmWelcomeTimezone) &&
               sizeof(NovaWmWelcomeDisplay) <= sizeof(NovaWmWelcomeTimezone) &&
               sizeof(NovaWmWelcomeFinish) <= sizeof(NovaWmWelcomeTimezone), "Welcome packet capacity");

_Static_assert(sizeof(NovaWmWelcomeTimezone) == 2184, "Welcome time zone paint ABI");

_Static_assert(offsetof(NovaWmWelcomePaint, icon) == 32, "Welcome icon layout");
_Static_assert(offsetof(NovaWmWelcomePaint, name) == 48, "Welcome name layout");
_Static_assert(sizeof(NovaWmWelcomePaint) == 72, "Welcome paint ABI");
