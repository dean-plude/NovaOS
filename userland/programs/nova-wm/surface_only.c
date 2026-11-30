/* Scene entry points for a compositor built without painter replay. */
#include "scene.h"
#include "surface_scene.h"

#define ST_ACCESS_DENIED ((long)0xC0000022u)
#define ST_NOT_SUPPORTED ((long)0xC00000BBu)

static NovaWmSceneOutput output;
static NovaWmSceneFrames frames;
static bool disabled;

int NovaWmSceneEnabled(void) { return !disabled; }

int NovaWmSceneRejectOrdinary(void)
{
    NovaWmSceneGrant grant = {0};
    return NovaWmSceneQuery(1, 0, &grant) == ST_ACCESS_DENIED && !grant.header.size;
}

void NovaWmSceneStep(uint64_t epoch, uint32_t session)
{
    if (disabled) return;
    NovaWmSceneGrant grant;
    long status = NovaWmSceneQuery(epoch, session, &grant);
    if (status == ST_NOT_SUPPORTED) disabled = true;
    if (status) return;
    if (grant.flags == NOVA_WM_SCENE_SURFACES_ONLY)
        NovaWmComposeSurfaceScene(&output, &frames, &grant);
    else
        NovaWmSceneDefer(&grant);
}
