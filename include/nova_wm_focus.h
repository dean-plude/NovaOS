/* Private caption-minimize focus transaction. */
#pragma once

#include "nova_wm.h"

#define NOVA_WM_FOCUS_MAX_SLOTS 64

enum { NOVA_WM_FOCUS_GET = 24, NOVA_WM_FOCUS_APPLY = 25 };
enum { NOVA_WM_EVENT_FOCUS_PENDING = 10, NOVA_WM_EVENT_FOCUS_INTENT = 11 };

enum {
    WM_STACK_USED        = 1u << 0,
    WM_STACK_VISIBLE     = 1u << 1,
    WM_STACK_MINIMIZED   = 1u << 2,
    WM_STACK_POPUP       = 1u << 3,
    WM_STACK_NO_ACTIVATE = 1u << 4,
    WM_STACK_DISABLED    = 1u << 5,
};

typedef struct {
    int32_t id, owner, z;
    uint32_t flags;
} NovaWmFocusSlot;

typedef struct {
    uint32_t source, count;
    NovaWmFocusSlot slots[NOVA_WM_FOCUS_MAX_SLOTS];
} NovaWmFocusState;

typedef struct {
    uint32_t source, target;          /* target 0 when none takes focus */
} NovaWmFocusDecision;

typedef struct {
    NovaWmReply header;
    NovaWmFocusState state;
} NovaWmFocusIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmFocusDecision decision;
} NovaWmFocusApplyRequest;

_Static_assert(sizeof(NovaWmFocusSlot) == 16, "WM focus slot ABI");
_Static_assert(sizeof(NovaWmFocusState) == 1032, "WM focus state ABI");
_Static_assert(sizeof(NovaWmFocusIntent) == 1064, "WM focus intent ABI");
_Static_assert(sizeof(NovaWmFocusApplyRequest) == 40, "WM focus decision ABI");
