/* Private Terminal viewport packet for one compositor scene generation. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define NOVA_WM_TERMINAL_MAX_BYTES (256u * 1024u)
#define NOVA_WM_TERMINAL_MAX_RUN 256
#define NOVA_WM_TERMINAL_COORD_LIMIT 32768

enum {
    NOVA_WM_TERMINAL_MONO = 1,
    NOVA_WM_TERMINAL_BACKGROUND = 2,
    NOVA_WM_TERMINAL_SELECTION = 3,
    NOVA_WM_TERMINAL_CURSOR = 4,
    NOVA_WM_TERMINAL_SCROLLBACK = 5,
};

typedef struct NovaWmTerminalPaint {
    uint64_t generation;
    uint32_t bytes, count;
    int32_t width, height;
    uint32_t scale, reserved;
} NovaWmTerminalPaint;

/* Operations are stored in draw order with no inter-record padding. Only
 * MONO operations have trailing bytes: exactly text_bytes for one GDI run. */
typedef struct NovaWmTerminalOp {
    int32_t x, y, width, height;  /* client-relative logical pixels */
    uint32_t color;               /* 0x00BBGGRR */
    uint16_t kind, text_bytes;
} NovaWmTerminalOp;

_Static_assert(sizeof(NovaWmTerminalPaint) == 32, "WM Terminal paint ABI");
_Static_assert(offsetof(NovaWmTerminalPaint, scale) == 24, "WM Terminal scale layout");
_Static_assert(sizeof(NovaWmTerminalOp) == 24, "WM Terminal op ABI");
_Static_assert(offsetof(NovaWmTerminalOp, kind) == 20, "WM Terminal op layout");
