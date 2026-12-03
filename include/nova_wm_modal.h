/* Private ownership-tree decision for a press on a disabled window. */
#pragma once

#include "nova_wm_focus.h"

enum { NOVA_WM_MODAL_GET = 48, NOVA_WM_MODAL_APPLY = 49 };
enum { NOVA_WM_EVENT_MODAL_PENDING = 18, NOVA_WM_EVENT_MODAL_INTENT = 19 };

typedef struct {
    uint32_t source, count;
    NovaWmFocusSlot slots[NOVA_WM_FOCUS_MAX_SLOTS];
} NovaWmModalState;

typedef struct {
    uint32_t source, target;          /* target 0 when no window takes focus */
} NovaWmModalDecision;

typedef struct {
    NovaWmReply header;
    NovaWmModalState state;
} NovaWmModalIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmModalDecision decision;
} NovaWmModalApplyRequest;

_Static_assert(sizeof(NovaWmModalState) == 1032, "WM modal state ABI");
_Static_assert(sizeof(NovaWmModalIntent) == 1064, "WM modal intent ABI");
_Static_assert(sizeof(NovaWmModalApplyRequest) == 40, "WM modal decision ABI");
