/* Private Win+D intent, ordered hide and restore for the ordinary desktop. */
#pragma once

#include <stdbool.h>
#include "nova_wm_focus.h"

enum { NOVA_WM_SHOW_DESKTOP_GET = 85, NOVA_WM_SHOW_DESKTOP_APPLY = 86 };
enum { NOVA_WM_EVENT_SHOW_DESKTOP_PENDING = 25, NOVA_WM_EVENT_SHOW_DESKTOP_INTENT = 26 };
enum { NOVA_WM_SHOW_DESKTOP_HIDE = 1, NOVA_WM_SHOW_DESKTOP_RESTORE = 2 };

typedef struct {
    uint32_t id;
    int32_t z;
} NovaWmDesktopWindow;

typedef struct {
    uint32_t shown_count, saved_count;
    uint64_t live_saved;     /* bit i iff saved[i] still has a live window */
    NovaWmDesktopWindow shown[NOVA_WM_FOCUS_MAX_SLOTS]; /* native slot order */
    uint32_t saved[NOVA_WM_FOCUS_MAX_SLOTS];             /* prior hide order */
} NovaWmShowDesktopState;

typedef struct {
    uint32_t action, count;
    uint32_t ids[NOVA_WM_FOCUS_MAX_SLOTS];  /* bottom to top */
} NovaWmShowDesktopDecision;

typedef struct {
    NovaWmReply header;
    NovaWmShowDesktopState state;
} NovaWmShowDesktopIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmShowDesktopDecision decision;
} NovaWmShowDesktopApplyRequest;

_Static_assert(sizeof(NovaWmShowDesktopIntent) == 816, "Show desktop intent ABI");
_Static_assert(sizeof(NovaWmShowDesktopApplyRequest) == 296, "Show desktop decision ABI");

bool WmShowDesktopDecide(const NovaWmShowDesktopState *state, NovaWmShowDesktopDecision *decision);
