/* Compose USER surfaces, system decorations and the snap preview. */
#include "surface_scene.h"
#include "surface_frame.h"
#include "theme_frame_dc.h"
#include "../../../kernel/gdi/raster.h"

#include <stdio.h>
#include <stdlib.h>

__declspec(dllimport) long __stdcall NtNovaWmCtl(const NovaWmRequest *, unsigned long,
                                                void *, unsigned long);

#define ST_INVALID_DEVICE_STATE ((long)0xC0000184u)
#define ST_NOT_SUPPORTED        ((long)0xC00000BBu)
#define ST_RETRY                ((long)0xC000022Du)

static NovaWmRequest header(unsigned operation, uint64_t epoch, unsigned size)
{
    return (NovaWmRequest){
        .size = size, .operation = operation, .version = NOVA_WM_PROTOCOL_VERSION, .epoch = epoch,
    };
}

static bool valid_reply(const NovaWmReply *reply, unsigned event, unsigned size,
                        uint64_t epoch, uint32_t session)
{
    return reply->size == size && reply->version == NOVA_WM_PROTOCOL_VERSION &&
           reply->event == event && reply->epoch == epoch &&
           reply->session == session && !reply->reserved;
}

static NovaWmSceneReadRequest read_request(const NovaWmSceneGrant *grant, unsigned operation)
{
    return (NovaWmSceneReadRequest){
        .header = header(operation, grant->header.epoch, sizeof(NovaWmSceneReadRequest)),
        .generation = grant->generation, .background = grant->background, .scene = grant->scene,
    };
}

long NovaWmSceneQuery(uint64_t epoch, uint32_t session, NovaWmSceneGrant *grant)
{
    static uint64_t generation, last_epoch;
    NovaWmSyncFrameMetrics(epoch, 96 * GdiScale());
    if (session) {
        uint64_t current = NovaWmThemeGeneration();
        if (last_epoch != epoch || generation != current) {
            NovaWmSceneReadRequest redraw = {
                .header = header(NOVA_WM_SCENE_REDRAW, epoch, sizeof(redraw)),
            };
            if (!NtNovaWmCtl(&redraw.header, sizeof(redraw), NULL, 0)) {
                generation = current;
                last_epoch = epoch;
            }
        }
    }
    NovaWmRequest query = header(NOVA_WM_SCENE_QUERY, epoch, sizeof(query));
    long status = NtNovaWmCtl(&query, sizeof(query), grant, sizeof(*grant));
    if (status) return status;
    const NovaWmTargetMode *mode = &grant->mode;
    if (!valid_reply(&grant->header, NOVA_WM_EVENT_SCENE_GRANT, sizeof(*grant), epoch, session) ||
        !grant->primary_width || !grant->primary_height ||
        (mode->scale != 1 && mode->scale != 2) || !mode->stride_bytes ||
        mode->height > NOVA_WM_TARGET_MAX_BYTES / mode->stride_bytes ||
        (uint32_t)grant->primary_width * mode->scale > mode->width ||
        (uint32_t)grant->primary_height * mode->scale > mode->height)
        return ST_INVALID_DEVICE_STATE;
    return 0;
}

long NovaWmSceneReadFrames(const NovaWmSceneGrant *grant, NovaWmSceneFrames *frames)
{
    NovaWmSceneReadRequest request = read_request(grant, NOVA_WM_SCENE_FRAMES);
    long status = NtNovaWmCtl(&request.header, sizeof(request), frames, sizeof(*frames));
    if (status) return status;
    if (frames->count > NOVA_WM_SCENE_MAX_FRAMES || frames->reserved ||
        !valid_reply(&frames->header, NOVA_WM_EVENT_SCENE_FRAMES,
                    offsetof(NovaWmSceneFrames, frames) + frames->count * sizeof(frames->frames[0]),
                    grant->header.epoch, grant->header.session))
        return ST_INVALID_DEVICE_STATE;
    return 0;
}

static bool resize_image(NovaWmSceneOutput *output, size_t bytes)
{
    if (output->bytes == bytes && output->image) return true;
    free(output->image);
    output->bytes = 0;
    output->image = malloc(bytes);
    if (!output->image) return false;
    output->bytes = bytes;
    return true;
}

bool NovaWmSceneAllocateOutput(NovaWmSceneOutput *output, const NovaWmSceneGrant *grant)
{
    return resize_image(output, (size_t)grant->mode.stride_bytes * grant->mode.height);
}

bool NovaWmSceneSetTarget(NovaWmSceneOutput *output, const NovaWmSceneGrant *grant, GdiRect damage)
{
    const NovaWmTargetMode *mode = &grant->mode;
    GdiRenderTarget target = {
        .base = (uint32_t *)output->image, .stride = mode->stride_bytes / sizeof(uint32_t),
        .x0 = mode->x, .y0 = mode->y, .x1 = mode->x + (int)mode->width, .y1 = mode->y + (int)mode->height,
        .scale = mode->scale, .screen_w = mode->screen_width, .screen_h = mode->screen_height,
        .bgr = mode->format == NOVA_WM_TARGET_BGRX32,
    };
    GdiRasterSetTarget(&target);
    return GdiSetBounds(&damage);
}

long NovaWmSceneSubmit(NovaWmSceneOutput *output, const NovaWmSceneGrant *grant, uint32_t flags)
{
    NovaWmScenePresentRequest request = {
        .header = header(NOVA_WM_SCENE_PRESENT, grant->header.epoch, sizeof(request)),
        .generation = grant->generation, .background = grant->background, .scene = grant->scene,
        .flags = flags,
        .address = (uint64_t)(uintptr_t)output->image, .bytes = output->bytes, .damage = grant->damage,
    };
    request.header.sequence = ++output->sequence;
    NovaWmReply ack;
    long status = NtNovaWmCtl(&request.header, sizeof(request), &ack, sizeof(ack));
    if (status) return status;
    if (!valid_reply(&ack, NOVA_WM_EVENT_SCENE_ACK, sizeof(ack), grant->header.epoch, grant->header.session) ||
        ack.sequence != request.header.sequence)
        return ST_RETRY;
    return 0;
}

void NovaWmSceneDefer(const NovaWmSceneGrant *grant)
{
    NovaWmSceneReadRequest request = read_request(grant, NOVA_WM_SCENE_DEFER);
    NtNovaWmCtl(&request.header, sizeof(request), NULL, 0);
}

WmFrame NovaWmFrameFromScene(const NovaWmSceneFrame *snapshot)
{
    return (WmFrame){
        .rect = RECT(snapshot->frame.x, snapshot->frame.y, snapshot->frame.w, snapshot->frame.h), .title = snapshot->title, .style = snapshot->style,
        .accent = snapshot->accent, .client_bg = snapshot->client_bg,
        .active = (snapshot->flags & NOVA_WM_SCENE_FRAME_ACTIVE) != 0,
        .acrylic = (snapshot->flags & NOVA_WM_SCENE_FRAME_ACRYLIC) != 0,
        .maximized = (snapshot->flags & NOVA_WM_SCENE_FRAME_MAXIMIZED) != 0,
        .fixed_size = (snapshot->flags & NOVA_WM_SCENE_FRAME_FIXED_SIZE) != 0,
        .popup = (snapshot->flags & NOVA_WM_SCENE_FRAME_POPUP) != 0,
        .hover = snapshot->hover,
        .caption_pressed = (snapshot->flags & NOVA_WM_SCENE_FRAME_CAPTION_PRESSED) != 0,
        .metrics = {
            snapshot->caption_height, snapshot->button_width, snapshot->close_button_width,
            snapshot->button_height,
            snapshot->button_gap, snapshot->button_inset, snapshot->button_side,
            snapshot->title_alignment, snapshot->corner_radius,
        },
    };

}

long NovaWmPaintSceneSurface(uint64_t epoch, const NovaWmSceneFrame *snapshot)
{
    WmFrame frame = NovaWmFrameFromScene(snapshot);
    GdiRect client = RECT(snapshot->client.x, snapshot->client.y, snapshot->client.w, snapshot->client.h);
    NovaWmFrameIcon icon = {snapshot->icon_kind, snapshot->icon_scale, snapshot->icon_tint};
    return NovaWmPaintSurfaceFrame(epoch, &frame, client, &snapshot->surface, icon);
}

void NovaWmComposeSurfaceScene(NovaWmSceneOutput *output, NovaWmSceneFrames *frames,
                               const NovaWmSceneGrant *grant)
{
    if (NovaWmSceneReadFrames(grant, frames) || !NovaWmSceneAllocateOutput(output, grant)) return;
    const NovaWmTargetMode *mode = &grant->mode;
    NovaWmTargetDamage d = grant->damage;
    GdiRect damage = RECT(d.x, d.y, d.width, d.height);
    if (!NovaWmSceneSetTarget(output, grant, damage)) return;
    GdiFillRect(damage, 0);
    for (unsigned i = 0; i < frames->count; ++i) {
        const NovaWmSceneFrame *frame = &frames->frames[i];
        if (frame->flags & NOVA_WM_SCENE_FRAME_NATIVE_MASK) {
            NovaWmSceneDefer(grant);
            return;
        }
        if (NovaWmPaintSceneSurface(grant->header.epoch, frame)) return;
    }

    const NovaWmSceneRect *snap = &frames->snap_preview;
    if (snap->w > 0 && snap->h > 0 &&
        (int64_t)snap->x * mode->scale >= mode->x &&
        (int64_t)snap->y * mode->scale >= mode->y &&
        ((int64_t)snap->x + snap->w) * mode->scale <= (int64_t)mode->x + mode->width &&
        ((int64_t)snap->y + snap->h) * mode->scale <= (int64_t)mode->y + mode->height)
        WmDrawSnapPreview(RECT(snap->x, snap->y, snap->w, snap->h));

    bool partial = (uint64_t)d.width * mode->scale != mode->width ||
                   (uint64_t)d.height * mode->scale != mode->height;
    if (partial && GdiBoundsSpoiled()) {
        NovaWmSceneReadRequest request = read_request(grant, NOVA_WM_SCENE_REDRAW);
        NtNovaWmCtl(&request.header, sizeof(request), NULL, 0);
        return;
    }
    long status = NovaWmSceneSubmit(output, grant, 0);
    if (status == ST_NOT_SUPPORTED) NovaWmSceneDefer(grant);
    if (status) return;
    if (frames->count != output->presented_count ||
        grant->generation != output->presented_generation) {
        printf("nova-wm: composed %u USER surfaces in Ring 3, scene %u\n", frames->count, grant->scene);
        fflush(stdout);
        output->presented_count = frames->count;
        output->presented_generation = grant->generation;
    }
}
