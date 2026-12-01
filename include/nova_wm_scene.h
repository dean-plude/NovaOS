/* Private protocol for the experimental software desktop presenter. */
#pragma once

#include "nova_wm.h"
#include "nova_wm_target.h"
#include "nova_wm_scene_frames.h"

#define NOVA_WM_SCENE_MAX_FRAMES 64

typedef struct {
    NovaWmReply header;
    uint32_t count, reserved;
    NovaWmSceneRect snap_preview;
    NovaWmSceneFrame frames[NOVA_WM_SCENE_MAX_FRAMES];
} NovaWmSceneFrames;

_Static_assert(sizeof(NovaWmSceneFrames) == 13880, "WM scene list ABI");

enum {
    NOVA_WM_SCENE_BACKDROP_REPLAY = 1u << 0, /* transitional painted snapshots */
    NOVA_WM_SCENE_SURFACES_ONLY = 1u << 1,   /* USER surfaces and system decorations */
};

typedef struct {
    NovaWmReply header;
    uint64_t generation;
    uint64_t background;
    NovaWmTargetMode mode;
    uint32_t scene;
    NovaWmTargetDamage damage;
    uint32_t flags;
    uint16_t primary_width, primary_height; /* logical pixels at primary origin (0, 0) */
} NovaWmSceneGrant;

typedef struct {
    NovaWmRequest header;
    uint64_t generation;
    uint64_t background;
    uint32_t scene;
    uint32_t bytes;
    uint64_t offset;
} NovaWmSceneReadRequest;

/* NOVA_WM_SCENE_DOCK metadata uses these offsets only for paired replay. */
#define NOVA_WM_SCENE_DOCK_AFTER_START 1u
#define NOVA_WM_SCENE_DOCK_BEFORE_SWITCHER 2u
#define NOVA_WM_SCENE_DOCK_BEFORE_CONTEXT_MENU 3u

enum {
    NOVA_WM_SCENE_PRESENT_DOCK = 1u << 1,
    NOVA_WM_SCENE_PRESENT_START_SEARCH = 1u << 2,
    NOVA_WM_SCENE_PRESENT_SWITCHER = 1u << 3,
    NOVA_WM_SCENE_PRESENT_START_HOME = 1u << 4,
    NOVA_WM_SCENE_PRESENT_CONTEXT_MENU = 1u << 5,
};

typedef struct {
    NovaWmRequest header;
    uint64_t generation;
    uint64_t background;
    uint32_t scene;
    uint32_t flags;
    uint64_t address;
    uint64_t bytes;
    NovaWmTargetDamage damage;
} NovaWmScenePresentRequest;

_Static_assert(sizeof(NovaWmSceneGrant) == 112, "WM scene grant ABI");
_Static_assert(sizeof(NovaWmSceneReadRequest) == 64, "WM scene read ABI");
_Static_assert(sizeof(NovaWmScenePresentRequest) == 88, "WM scene present ABI");
_Static_assert(offsetof(NovaWmScenePresentRequest, address) == 56, "WM scene source ABI");
