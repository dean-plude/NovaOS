#pragma once

#include "../../../include/nova_wm_scene.h"
#include "../../../kernel/wm/frame.h"

typedef struct {
    uint8_t *image;
    size_t bytes;
    uint64_t sequence;
    uint32_t presented_count;
    uint64_t presented_generation;
} NovaWmSceneOutput;

long NovaWmSceneQuery(uint64_t epoch, uint32_t session, NovaWmSceneGrant *grant);
long NovaWmSceneReadFrames(const NovaWmSceneGrant *grant, NovaWmSceneFrames *frames);
bool NovaWmSceneAllocateOutput(NovaWmSceneOutput *output, const NovaWmSceneGrant *grant);
bool NovaWmSceneSetTarget(NovaWmSceneOutput *output, const NovaWmSceneGrant *grant, GdiRect damage);
long NovaWmSceneSubmit(NovaWmSceneOutput *output, const NovaWmSceneGrant *grant, uint32_t flags);
void NovaWmSceneDefer(const NovaWmSceneGrant *grant);
WmFrame NovaWmFrameFromScene(const NovaWmSceneFrame *snapshot);
long NovaWmPaintSceneSurface(uint64_t epoch, const NovaWmSceneFrame *snapshot);
void NovaWmComposeSurfaceScene(NovaWmSceneOutput *output, NovaWmSceneFrames *frames,
                               const NovaWmSceneGrant *grant);
