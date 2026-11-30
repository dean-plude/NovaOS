#pragma once

#include <stdint.h>

#define NOVA_GUI_CTL_APPBAR 65
#define WM_NOVA_APPBAR 0x03F9u

/* WM_NOVA_APPBAR carries ABN_* in wParam and the callback and Boolean
 * argument in the low and high words of lParam, respectively. */
enum {
    NOVA_APPBAR_NOTIFY_POSCHANGED = 1,
    NOVA_APPBAR_NOTIFY_FULLSCREENAPP = 2,
};

enum {
    NOVA_APPBAR_NEW,
    NOVA_APPBAR_REMOVE,
    NOVA_APPBAR_QUERYPOS,
    NOVA_APPBAR_SETPOS,
};

enum {
    NOVA_APPBAR_LEFT,
    NOVA_APPBAR_TOP,
    NOVA_APPBAR_RIGHT,
    NOVA_APPBAR_BOTTOM,
};

typedef struct {
    int32_t left, top, right, bottom;
    uint32_t edge;
    uint32_t callback;
} NovaGuiAppBar;
