/* Private visibility and successor focus for Win32 ShowWindow and DestroyWindow. */
#pragma once

#include "nova_wm_focus.h"

enum { NOVA_WM_VISIBILITY_GET = 44, NOVA_WM_VISIBILITY_APPLY = 45 };
enum { NOVA_WM_EVENT_VISIBILITY_PENDING = 16, NOVA_WM_EVENT_VISIBILITY_INTENT = 17 };

enum {
    NOVA_WM_VISIBILITY_HIDE = 1,
    NOVA_WM_VISIBILITY_MINIMIZE = 2,
    NOVA_WM_VISIBILITY_DESTROY_HIDE = 3,
};

typedef struct {
    NovaWmFocusState focus;
    uint32_t action, reserved;
} NovaWmVisibilityState;

typedef struct {
    uint32_t source, target, action, reserved;
} NovaWmVisibilityDecision;

typedef struct {
    NovaWmReply header;
    NovaWmVisibilityState state;
} NovaWmVisibilityIntent;

typedef struct {
    NovaWmRequest header;
    NovaWmVisibilityDecision decision;
} NovaWmVisibilityApplyRequest;

_Static_assert(sizeof(NovaWmVisibilityIntent) == 1072, "WM visibility intent ABI");
_Static_assert(sizeof(NovaWmVisibilityApplyRequest) == 48, "WM visibility request ABI");
