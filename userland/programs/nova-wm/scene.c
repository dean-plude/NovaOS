/* Software composition in the kernel-authorized desktop process. */
#include "scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../include/nova_wm_scene.h"
#include "../../../include/nova_wm_backdrop.h"
#include "../../../include/nova_wm_simple_native.h"
#include "../../../kernel/gdi/raster.h"
#include "../../../kernel/wm/frame.h"
#include "../../../kernel/wm/menu_view.h"
#include "../../../kernel/wm/wallpaper_view.h"
#include "../../../kernel/wm/workspace_view.h"
#include "../../../kernel/wm/dock_view.h"
#include "../../../kernel/wm/start_search_view.h"
#include "../../../kernel/wm/start_home_view.h"
#include "../../../kernel/wm/switcher_view.h"
#include "../../../kernel/apps/calendar_view.h"
#include "../../../kernel/apps/notepad_view.h"
#include "../../../kernel/apps/terminal_view.h"
#include "../../../kernel/apps/explorer_view.h"
#include "../../../kernel/apps/settings_view.h"
#include "../../../kernel/apps/photos_view.h"
#include "../../../kernel/apps/welcome_view.h"
#include "../../../kernel/apps/store_view.h"
#include "../../../kernel/apps/icon_view.h"
#include "../../../kernel/apps/simple_native_view.h"

__declspec(dllimport) long __stdcall NtNovaWmCtl(const NovaWmRequest *, unsigned long,
                                                void *, unsigned long);

#define ST_ACCESS_DENIED         ((long)0xC0000022u)
#define ST_INVALID_DEVICE_STATE  ((long)0xC0000184u)
#define ST_DEVICE_NOT_READY      ((long)0xC00000A3u)
#define ST_NOT_SUPPORTED         ((long)0xC00000BBu)
#define ST_RETRY                 ((long)0xC000022Du)
#define ST_REVISION_MISMATCH     ((long)0xC0000059u)
#define ST_NO_MEMORY             ((long)0xC0000017u)

#define WM_DOCK_ICON_PIXELS (4 * NOVA_WM_DOCK_ICON_SIDE * NOVA_WM_DOCK_ICON_SIDE)
#define WM_DRIVE_PREVIEW_PIXELS (4 * NOVA_WM_EXPLORER_DRIVE_ICON_SIDE * NOVA_WM_EXPLORER_DRIVE_ICON_SIDE)
#define WM_WORKSPACE_ICON_PIXELS (4 * 48 * 48)
#define WM_HOME_ICON_PIXELS (4 * NOVA_WM_START_HOME_MAX_ICON * NOVA_WM_START_HOME_MAX_ICON)
#define WM_START_ICON_PIXELS (4 * NOVA_WM_START_RESULT_ICON_SIDE * NOVA_WM_START_RESULT_ICON_SIDE)

static struct {
    NovaWmSceneFrames frames;
    NovaWmPlaceholderPaint placeholder;
    UINT32 dock_pixels[NOVA_WM_DOCK_MAX_ITEMS][WM_DOCK_ICON_PIXELS];
    UINT32 start_pixels[NOVA_WM_START_MAX_RESULTS][WM_START_ICON_PIXELS];
    UINT32 home_pixels[NOVA_WM_START_HOME_MAX_ARGB][WM_HOME_ICON_PIXELS];
    UINT8 home_slots[NOVA_WM_START_HOME_MAX_ITEMS];
    UINT32 workspace_pixels[NOVA_WM_WORKSPACE_MAX_ASSETS][WM_WORKSPACE_ICON_PIXELS];
    UINT32 avatar[NOVA_WM_WALLPAPER_THUMB_PIXELS];
    UINT32 switcher_pixels[NOVA_WM_SWITCHER_MAX_BITMAPS][NOVA_WM_SWITCHER_BITMAP_PIXELS];
    UINT8 switcher_slots[NOVA_WM_SWITCHER_MAX_CARDS];
    _Alignas(NovaWmNotepadPaint) UINT32 pixels[NOVA_WM_SURFACE_COPY_MAX / sizeof(UINT32)];
    UINT8 terminal_packet[NOVA_WM_TERMINAL_MAX_BYTES];
    _Alignas(UINT32) UINT8 welcome_packet[NOVA_WM_WELCOME_MAX_BYTES];
    NovaWmExplorerPaint explorer;
    NovaWmExplorerDrivePreview drive_preview;
    NovaWmExplorerItemPreview item_preview;
    UINT32 drive_pixels[WM_DRIVE_PREVIEW_PIXELS];
    NovaWmPhotosPaint photos;
    NovaWmSettingsBackgroundPaint settings_background;
    NovaWmSettingsIconsPaint settings_icons;
    NovaWmSettingsAppsPaint settings_apps;
    UINT32 settings_apps_icons[NOVA_WM_SETTINGS_APPS_MAX_ROWS][NOVA_WM_SETTINGS_APPS_ICON_PIXELS];
    NovaWmStoreScenePaint store;
    UINT32 explorer_pixels[NOVA_WM_EXPLORER_MAX_ARGB][NOVA_WM_EXPLORER_MAX_ICON_PIXELS];
    UINT8 explorer_slots[NOVA_WM_EXPLORER_MAX_ROWS];
    UINT8 *background, *image;
    size_t bytes;
    UINT32 *wallpaper_pixels;
    size_t wallpaper_capacity;
    UINT64 cached, cached_generation, backdrop_generation, sequence;
    UINT64 presented_generation, dock_generation, start_generation;
    UINT64 terminal_generation, switcher_generation, home_generation, explorer_generation, settings_generation;
    UINT64 context_menu_generation, photos_generation, portrait_generation, welcome_generation;
    UINT64 store_generation, settings_background_adoption;
    UINT32 settings_background_theme, settings_background_picture;
    UINT32 store_category, store_rows, display_heads, display_selected;
    INT32 store_position;
    UINT32 welcome_page, welcome_name_bytes, explorer_count, photos_count;
    bool welcome_enabled;
    UINT32 presented_count, terminal_bytes, photos_mode, explorer_preview_mode, settings_operation;
    int calendar_year, calendar_month;
    bool disabled, portrait_present, snap_preview;
} scene;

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

int NovaWmSceneEnabled(void) { return !scene.disabled; }

int NovaWmSceneRejectOrdinary(void)
{
    NovaWmRequest r = header(NOVA_WM_SCENE_QUERY, 1, sizeof(r));
    NovaWmSceneGrant reply = {0};
    long status = NtNovaWmCtl(&r, sizeof(r), &reply, sizeof(reply));
    if (status != ST_ACCESS_DENIED || reply.header.size) return 0;

    NovaWmSceneReadRequest welcome = {
        .header = header(NOVA_WM_SCENE_WELCOME, 1, sizeof(welcome)),
        .generation = 1, .background = 1, .scene = 1, .offset = 1,
    };
    memset(scene.welcome_packet, 0xa5, sizeof(scene.welcome_packet));
    status = NtNovaWmCtl(&welcome.header, sizeof(welcome), scene.welcome_packet, sizeof(scene.welcome_packet));
    if (status != ST_ACCESS_DENIED) return 0;
    for (size_t i = 0; i < sizeof(scene.welcome_packet); i++)
        if (scene.welcome_packet[i] != 0xa5) return 0;
    welcome.header.operation = NOVA_WM_SCENE_STORE;
    UINT8 *store = (UINT8 *)&scene.store;
    memset(store, 0xa5, sizeof(scene.store));
    status = NtNovaWmCtl(&welcome.header, sizeof(welcome), store, sizeof(scene.store));
    if (status != ST_ACCESS_DENIED) return 0;
    for (size_t i = 0; i < sizeof(scene.store); i++)
        if (store[i] != 0xa5) return 0;
    welcome.header.operation = NOVA_WM_SCENE_SETTINGS_SOUND;
    UINT8 sound[sizeof(NovaWmSettingsSoundPaint)];
    memset(sound, 0xa5, sizeof(sound));
    status = NtNovaWmCtl(&welcome.header, sizeof(welcome), sound, sizeof(sound));
    if (status != ST_ACCESS_DENIED) return 0;
    for (size_t i = 0; i < sizeof(sound); i++)
        if (sound[i] != 0xa5) return 0;
    welcome.header.operation = NOVA_WM_SCENE_SETTINGS_TIME_LANGUAGE;
    UINT8 time[sizeof(NovaWmSettingsTimePaint)];
    memset(time, 0xa5, sizeof(time));
    status = NtNovaWmCtl(&welcome.header, sizeof(welcome), time, sizeof(time));
    if (status != ST_ACCESS_DENIED) return 0;
    for (size_t i = 0; i < sizeof(time); i++)
        if (time[i] != 0xa5) return 0;
    welcome.header.operation = NOVA_WM_SCENE_SETTINGS_ACCOUNTS;
    UINT8 accounts[sizeof(NovaWmSettingsAccountsPaint)];
    memset(accounts, 0xa5, sizeof(accounts));
    status = NtNovaWmCtl(&welcome.header, sizeof(welcome), accounts, sizeof(accounts));
    if (status != ST_ACCESS_DENIED) return 0;
    for (size_t i = 0; i < sizeof(accounts); i++)
        if (accounts[i] != 0xa5) return 0;
    welcome.header.operation = NOVA_WM_SCENE_SETTINGS_ACCOUNTS_ASSET;
    welcome.offset = 0;
    welcome.bytes = sizeof(UINT32);
    UINT32 account_pixel = UINT32_C(0xa5a5a5a5);
    status = NtNovaWmCtl(&welcome.header, sizeof(welcome), &account_pixel, sizeof(account_pixel));
    return status == ST_ACCESS_DENIED && account_pixel == UINT32_C(0xa5a5a5a5);
}

static NovaWmSceneReadRequest read_request(const NovaWmSceneGrant *grant, unsigned operation)
{
    return (NovaWmSceneReadRequest){
        .header = header(operation, grant->header.epoch, sizeof(NovaWmSceneReadRequest)),
        .generation = grant->generation, .background = grant->background, .scene = grant->scene,
    };
}

static const UINT32 *workspace_pixels(void *context, unsigned slot)
{
    (void)context;
    return scene.workspace_pixels[slot];
}

static long paint_backdrop(const NovaWmSceneGrant *grant)
{
    NovaWmBackdropPaint backdrop;
    NovaWmWorkspacePaint workspace;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_BACKDROP);
    long status = NtNovaWmCtl(&r.header, sizeof(r), &backdrop, sizeof(backdrop));
    if (status) return status;
    if (!NovaWmBackdropFits(&backdrop, &grant->mode) ||
        backdrop.heads[0].w != grant->primary_width || backdrop.heads[0].h != grant->primary_height ||
        backdrop.wallpaper.image.bytes > NOVA_WM_WALLPAPER_MAX_BYTES)
        return ST_NOT_SUPPORTED;

    size_t bytes = backdrop.wallpaper.image.bytes;
    if (!bytes) {
        free(scene.wallpaper_pixels);
        scene.wallpaper_pixels = NULL;
        scene.wallpaper_capacity = 0;
    } else if (bytes > scene.wallpaper_capacity) {
        UINT32 *pixels = realloc(scene.wallpaper_pixels, bytes);
        if (!pixels) return ST_NO_MEMORY;
        scene.wallpaper_pixels = pixels;
        scene.wallpaper_capacity = bytes;
    }
    UINT32 *pixels = scene.wallpaper_pixels;
    r.header.operation = NOVA_WM_SCENE_WALLPAPER_PIXELS;
    for (size_t offset = 0; offset < bytes; offset += r.bytes) {
        size_t left = bytes - offset;
        r.offset = offset;
        r.bytes = left > NOVA_WM_WALLPAPER_SLICE_MAX ? NOVA_WM_WALLPAPER_SLICE_MAX : left;
        status = NtNovaWmCtl(&r.header, sizeof(r), (UINT8 *)pixels + offset, r.bytes);
        if (status) break;
    }

    const NovaWmTargetMode *m = &grant->mode;
    GdiRenderTarget target = {
        .base = (UINT32 *)scene.background, .stride = m->stride_bytes / sizeof(UINT32),
        .x0 = m->x, .y0 = m->y, .x1 = m->x + (int)m->width, .y1 = m->y + (int)m->height,
        .scale = m->scale, .screen_w = m->screen_width, .screen_h = m->screen_height,
        .bgr = m->format == NOVA_WM_TARGET_BGRX32,
    };
    if (!status) {
        GdiRasterSetTarget(&target);
        if (!GdiSetBounds(NULL)) status = ST_NOT_SUPPORTED;
    }
    if (!status) {
        /* Match a fresh kernel back buffer, including transparent source pixels. */
        memset(scene.background, 0, scene.bytes);
        for (unsigned i = 0; i < backdrop.count; ++i) {
            NovaWmSceneRect h = backdrop.heads[i];
            if (!WallpaperPaintSnapshot(&backdrop.wallpaper, RECT(h.x, h.y, h.w, h.h), pixels, bytes)) {
                status = ST_NOT_SUPPORTED;
                break;
            }
        }
    }
    if (status) return status;

    r = read_request(grant, NOVA_WM_SCENE_WORKSPACE);
    status = NtNovaWmCtl(&r.header, sizeof(r), &workspace, sizeof(workspace));
    if (status) return status;
    r.header.operation = NOVA_WM_SCENE_WORKSPACE_ICON;
    for (unsigned i = 0; i < NOVA_WM_WORKSPACE_MAX_ASSETS; ++i) {
        const NovaWmIconPaint *icon = WorkspaceAsset(&workspace, i);
        if (!icon || icon->kind != NOVA_WM_ICON_ARGB) continue;
        unsigned side = WorkspaceAssetSide(&workspace, i) * m->scale;
        if (!side || side > 2 * 48) return ST_NOT_SUPPORTED;
        r.offset = i;
        r.bytes = side * side * sizeof(UINT32);
        status = NtNovaWmCtl(&r.header, sizeof(r), scene.workspace_pixels[i], r.bytes);
        if (status) return status;
    }
    return WorkspacePaintSnapshot(&workspace, workspace_pixels, NULL) ? 0 : ST_NOT_SUPPORTED;
}

static long capture_background(const NovaWmSceneGrant *grant, size_t bytes)
{
    if (scene.bytes != bytes) {
        free(scene.background);
        free(scene.image);
        scene.bytes = 0;
        scene.cached = 0;
        scene.background = malloc(bytes);
        scene.image = malloc(bytes);
        if (!scene.background || !scene.image) return ST_NO_MEMORY;
        scene.bytes = bytes;
    }
    if (scene.cached == grant->background && scene.cached_generation == grant->generation)
        return 0;
    scene.cached = 0;
    long status = paint_backdrop(grant);
    if (status) return status;
    scene.cached_generation = grant->generation;
    scene.cached = grant->background;
    return 0;
}

static bool draw_icon(void *context, int x, int y, int size)
{
    const NovaWmSceneFrame *frame = context;
    if (frame->icon_kind == NOVA_WM_SCENE_ICON_ARGB) {
        int side = NOVA_WM_SCENE_ICON_SIDE * frame->icon_scale;
        GdiDrawImageDevice(x, y, scene.pixels, side, side);
        return true;
    }
    if (frame->icon_kind == NOVA_WM_SCENE_ICON_TERMINAL || frame->icon_kind == NOVA_WM_SCENE_ICON_EXPLORER ||
        frame->icon_kind == NOVA_WM_SCENE_ICON_SETTINGS || frame->icon_kind == NOVA_WM_SCENE_ICON_PHOTOS ||
        frame->icon_kind == NOVA_WM_SCENE_ICON_WELCOME || frame->icon_kind == NOVA_WM_SCENE_ICON_STORE) {
        NovaWmIconPaint app = {
            .kind = NOVA_WM_ICON_APP,
            .app_id = frame->icon_kind == NOVA_WM_SCENE_ICON_EXPLORER ? APP_EXPLORER :
                      frame->icon_kind == NOVA_WM_SCENE_ICON_SETTINGS ? APP_SETTINGS :
                      frame->icon_kind == NOVA_WM_SCENE_ICON_PHOTOS ? APP_PHOTOS :
                      frame->icon_kind == NOVA_WM_SCENE_ICON_WELCOME ? APP_WELCOME :
                      frame->icon_kind == NOVA_WM_SCENE_ICON_STORE ? APP_STORE : APP_TERMINAL,
        };
        AppPaintIcon(&app, NULL, x, y, size);
        return true;
    }
    if (frame->icon_kind == NOVA_WM_SCENE_ICON_NOTEPAD) {
        NotepadDrawIcon(x, y, size);
        return true;
    }
    if (frame->icon_kind == NOVA_WM_SCENE_ICON_CALENDAR) {
        CalendarDrawIcon(x, y, size);
        return true;
    }
    if (frame->icon_kind == NOVA_WM_SCENE_ICON_TILE) {
        WmDrawProgramIconTile(x, y, size, frame->icon_tint);
        return true;
    }
    return false;
}

static long paint_client(uint64_t epoch, const NovaWmSurfaceDesc *surface)
{
    if (!surface->width || !surface->height) return 0;

    GdiRect clip = GdiClipRect();
    int left = clip.x > surface->x ? clip.x : surface->x;
    int top = clip.y > surface->y ? clip.y : surface->y;
    int right = surface->x + (int)surface->width, bottom = surface->y + (int)surface->height;
    if (right > clip.x + clip.w) right = clip.x + clip.w;
    if (bottom > clip.y + clip.h) bottom = clip.y + clip.h;
    if (left >= right || top >= bottom) return 0;

    unsigned scale = surface->scale;
    if (scale != 1 && scale != 2) return ST_INVALID_DEVICE_STATE;
    unsigned width = (right - left) * scale;
    unsigned row_bytes = width * sizeof(UINT32);
    unsigned rows = NOVA_WM_SURFACE_COPY_MAX / row_bytes / scale;
    if (!rows) return ST_INVALID_DEVICE_STATE;

    NovaWmCopySurfaceRequest r = {
        .header = header(NOVA_WM_COPY_SURFACE, epoch, sizeof(r)),
        .expected = *surface,
        .slice = {.x = (left - surface->x) * scale, .width = width},
    };
    for (int y = top; y < bottom;) {
        int count = bottom - y;
        if ((unsigned)count > rows) count = rows;
        r.slice.y = (y - surface->y) * scale;
        r.slice.height = count * scale;
        long status = NtNovaWmCtl(&r.header, sizeof(r), scene.pixels, row_bytes * r.slice.height);
        if (status) return status;
        /* Keep the kernel painter's logical-row boundaries, including
         * one-pixel rounding at a negative virtual origin. */
        for (int row = 0; row < count; ++row)
            GdiBlitBGRAScaled(RECT(left, y + row, right - left, 1),
                            scene.pixels + (size_t)row * scale * width, width, scale);
        y += count;
    }
    return 0;
}

static const UINT32 *explorer_row_pixels(void *context, unsigned index)
{
    (void)context;
    return scene.explorer_pixels[scene.explorer_slots[index]];
}

static long capture_drive_preview(const NovaWmSceneGrant *grant, UINT32 id)
{
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_EXPLORER_DRIVE);
    r.offset = NovaWmExplorerAssetOffset(id, 0);
    long status = NtNovaWmCtl(&r.header, sizeof(r), &scene.drive_preview, sizeof(scene.drive_preview));
    if (status) return status;

    size_t bytes = ExplorerDrivePreviewAssetBytes(&scene.drive_preview);
    if (bytes > sizeof(scene.drive_pixels)) return ST_NOT_SUPPORTED;
    r.header.operation = NOVA_WM_SCENE_EXPLORER_DRIVE_PIXELS;
    for (size_t offset = 0; offset < bytes; offset += r.bytes) {
        size_t left = bytes - offset;
        r.offset = NovaWmExplorerAssetOffset(id, (UINT32)offset);
        r.bytes = left > NOVA_WM_EXPLORER_DRIVE_ICON_SLICE_MAX ? NOVA_WM_EXPLORER_DRIVE_ICON_SLICE_MAX : left;
        status = NtNovaWmCtl(&r.header, sizeof(r), (UINT8 *)scene.drive_pixels + offset, r.bytes);
        if (status) return status;
    }
    return 0;
}

static long capture_explorer(const NovaWmSceneGrant *grant, UINT32 id)
{
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_EXPLORER);
    r.offset = id;
    long status = NtNovaWmCtl(&r.header, sizeof(r), &scene.explorer, sizeof(scene.explorer));
    if (status) return status;
    if (scene.explorer.row_count > NOVA_WM_EXPLORER_MAX_ROWS ||
        scene.explorer.scale < 1 || scene.explorer.scale > 2 ||
        scene.explorer.scale != grant->mode.scale)
        return ST_NOT_SUPPORTED;

    unsigned side = NOVA_WM_EXPLORER_ROW_ICON_SIDE * scene.explorer.scale;
    r.header.operation = NOVA_WM_SCENE_EXPLORER_ICON;
    r.bytes = side * side * sizeof(UINT32);
    unsigned slot = 0;
    for (unsigned i = 0; i < scene.explorer.row_count; ++i) {
        if (scene.explorer.rows[i].icon.kind != NOVA_WM_ICON_ARGB) continue;
        if (slot == NOVA_WM_EXPLORER_MAX_ARGB) return ST_NOT_SUPPORTED;
        r.offset = NovaWmExplorerAssetOffset(id, i);
        status = NtNovaWmCtl(&r.header, sizeof(r), scene.explorer_pixels[slot], r.bytes);
        if (status) return status;
        scene.explorer_slots[i] = (UINT8)slot++;
    }
    if (scene.explorer.flags & NOVA_WM_EXPLORER_PREVIEW_DRIVE) return capture_drive_preview(grant, id);
    return 0;
}

static long paint_explorer(const NovaWmSceneGrant *grant, UINT32 id, GdiRect client, bool visible)
{
    bool drive = (scene.explorer.flags & NOVA_WM_EXPLORER_PREVIEW_DRIVE) != 0;
    bool item = (scene.explorer.flags & NOVA_WM_EXPLORER_PREVIEW_ITEM) != 0;
    UINT8 *item_pixels = NULL;
    if (item) {
        NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_EXPLORER_ITEM);
        r.offset = NovaWmExplorerAssetOffset(id, 0);
        long status = NtNovaWmCtl(&r.header, sizeof(r), &scene.item_preview, sizeof(scene.item_preview));
        if (status) return status;
        if (scene.item_preview.generation != grant->scene || scene.item_preview.scale != grant->mode.scale)
            return ST_NOT_SUPPORTED;

        size_t bytes = ExplorerItemPreviewAssetBytes(&scene.item_preview);
        if (bytes) {
            item_pixels = malloc(bytes);
            if (!item_pixels) return ST_NO_MEMORY;
        }
        r.header.operation = NOVA_WM_SCENE_EXPLORER_ITEM_PIXELS;
        for (size_t offset = 0; offset < bytes; offset += r.bytes) {
            size_t left = bytes - offset;
            r.offset = NovaWmExplorerAssetOffset(id, (UINT32)offset);
            r.bytes = left > NOVA_WM_EXPLORER_ITEM_SLICE_MAX ? NOVA_WM_EXPLORER_ITEM_SLICE_MAX : left;
            status = NtNovaWmCtl(&r.header, sizeof(r), item_pixels + offset, r.bytes);
            if (status) {
                free(item_pixels);
                return status;
            }
        }
    }

    const UINT32 *drive_pixels = drive && ExplorerDrivePreviewAssetBytes(&scene.drive_preview) ? scene.drive_pixels : NULL;
    GdiRect saved = GdiClipRect();
    if (!visible) GdiSetClip(RECT(0, 0, 0, 0));
    bool valid = ExplorerPaintSnapshotWithPreviews(&scene.explorer, grant->scene, client, explorer_row_pixels, NULL,
                                                   drive ? &scene.drive_preview : NULL, drive_pixels,
                                                   item ? &scene.item_preview : NULL, (const UINT32 *)item_pixels);
    if (!visible) GdiSetClip(saved);
    free(item_pixels);
    return valid ? 0 : ST_NOT_SUPPORTED;
}

static const UINT32 *photos_asset(void *context, unsigned slot)
{
    const UINT32 *const *assets = context;
    return assets[slot];
}

static long paint_photos(const NovaWmSceneGrant *grant, UINT32 id, GdiRect client, bool visible)
{
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_PHOTOS);
    r.offset = id;
    long status = NtNovaWmCtl(&r.header, sizeof(r), &scene.photos, sizeof(scene.photos));
    if (status) return status;
    if (scene.photos.scale != grant->mode.scale) return ST_NOT_SUPPORTED;

    size_t sizes[NOVA_WM_PHOTOS_MAX_TILES], total = 0;
    const UINT32 *assets[NOVA_WM_PHOTOS_MAX_TILES] = {0};
    for (unsigned i = 0; i < NOVA_WM_PHOTOS_MAX_TILES; ++i) {
        sizes[i] = PhotosAssetBytes(&scene.photos, i);
        if (sizes[i] > NOVA_WM_PHOTOS_MAX_SOURCE_BYTES - total) return ST_NOT_SUPPORTED;
        total += sizes[i];
    }
    UINT8 *pixels = total ? malloc(total) : NULL;
    if (total && !pixels) return ST_NO_MEMORY;

    size_t start = 0;
    r.header.operation = NOVA_WM_SCENE_PHOTOS_PIXELS;
    for (unsigned i = 0; !status && i < NOVA_WM_PHOTOS_MAX_TILES; ++i) {
        if (!sizes[i]) continue;
        assets[i] = (const UINT32 *)(pixels + start);
        for (size_t offset = 0; offset < sizes[i]; offset += r.bytes) {
            size_t left = sizes[i] - offset;
            r.bytes = left > NOVA_WM_PHOTOS_SLICE_MAX ? NOVA_WM_PHOTOS_SLICE_MAX : left;
            r.offset = NovaWmPhotosAssetOffset(id, i, (UINT32)offset);
            status = NtNovaWmCtl(&r.header, sizeof(r), pixels + start + offset, r.bytes);
            if (status) break;
        }
        start += sizes[i];
    }
    if (!status && visible && !PhotosPaintSnapshot(&scene.photos, grant->scene, client, photos_asset, assets))
        status = ST_NOT_SUPPORTED;
    free(pixels);
    return status;
}

static const UINT32 *settings_asset_pixels(void *context, unsigned slot)
{
    const UINT32 *const *assets = context;
    return assets[slot];
}

static long paint_settings_background(const NovaWmSceneGrant *grant, UINT32 id, GdiRect client)
{
    NovaWmSettingsBackgroundPaint *p = &scene.settings_background;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_SETTINGS_BACKGROUND);
    r.offset = id;
    long status = NtNovaWmCtl(&r.header, sizeof(r), p, sizeof(*p));
    if (status) return status;
    if (p->scale != grant->mode.scale || p->pictures > NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES)
        return ST_NOT_SUPPORTED;

    size_t offsets[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES + 1], total = 0;
    const UINT32 *assets[NOVA_WM_SETTINGS_BACKGROUND_MAX_PICTURES + 1] = {0};
    for (unsigned i = 0; i <= p->pictures; ++i) {
        size_t bytes = SettingsBackgroundAssetBytes(p, i);
        if (bytes > NOVA_WM_SETTINGS_BACKGROUND_MAX_ASSET_BYTES - total) return ST_NOT_SUPPORTED;
        offsets[i] = total;
        total += bytes;
    }
    UINT8 *pixels = total ? malloc(total) : NULL;
    if (total && !pixels) return ST_NO_MEMORY;

    r.header.operation = NOVA_WM_SCENE_SETTINGS_BACKGROUND_PIXELS;
    for (unsigned i = 0; !status && i <= p->pictures; ++i) {
        size_t end = i == p->pictures ? total : offsets[i + 1];
        size_t bytes = end - offsets[i];
        if (!bytes) continue;
        UINT8 *dst = pixels + offsets[i];
        assets[i] = (const UINT32 *)dst;
        for (size_t offset = 0; offset < bytes; offset += r.bytes) {
            size_t left = bytes - offset;
            r.bytes = left > NOVA_WM_WALLPAPER_SLICE_MAX ? NOVA_WM_WALLPAPER_SLICE_MAX : left;
            r.offset = ((UINT64)i << 32) | offset;
            status = NtNovaWmCtl(&r.header, sizeof(r), dst + offset, r.bytes);
            if (status) break;
        }
    }
    if (!status && !SettingsPaintBackgroundSnapshot(p, grant->scene, client, settings_asset_pixels, assets))
        status = ST_NOT_SUPPORTED;
    free(pixels);
    return status;
}

static long paint_settings_accounts(const NovaWmSceneGrant *grant, UINT32 id, GdiRect client)
{
    NovaWmSettingsAccountsPaint paint;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_SETTINGS_ACCOUNTS);
    r.offset = id;
    long status = NtNovaWmCtl(&r.header, sizeof(r), &paint, sizeof(paint));
    if (status) return status;

    UINT32 mask = paint.accounts.images;
    if (mask >> NOVA_WM_SETTINGS_ACCOUNT_ASSETS) return ST_NOT_SUPPORTED;
    const size_t bytes = NOVA_WM_SETTINGS_ACCOUNT_ASSET_BYTES;
    size_t total = 0;
    for (unsigned i = 0; i < NOVA_WM_SETTINGS_ACCOUNT_ASSETS; ++i)
        if (mask & (UINT32_C(1) << i)) total += bytes;
    UINT8 *pixels = total ? malloc(total) : NULL;
    if (total && !pixels) return ST_NO_MEMORY;

    const UINT32 *assets[NOVA_WM_SETTINGS_ACCOUNT_ASSETS] = {0};
    size_t next = 0;
    r.header.operation = NOVA_WM_SCENE_SETTINGS_ACCOUNTS_ASSET;
    for (unsigned i = 0; !status && i < NOVA_WM_SETTINGS_ACCOUNT_ASSETS; ++i) {
        if (!(mask & (UINT32_C(1) << i))) continue;
        UINT8 *dst = pixels + next;
        assets[i] = (const UINT32 *)dst;
        next += bytes;
        for (size_t offset = 0; offset < bytes; offset += r.bytes) {
            size_t left = bytes - offset;
            r.bytes = left > NOVA_WM_WALLPAPER_SLICE_MAX ? NOVA_WM_WALLPAPER_SLICE_MAX : left;
            r.offset = ((UINT64)i << 32) | offset;
            status = NtNovaWmCtl(&r.header, sizeof(r), dst + offset, r.bytes);
            if (status) break;
        }
    }
    if (!status && !SettingsPaintAccountsSnapshot(&paint, grant->scene, client, assets))
        status = ST_NOT_SUPPORTED;
    free(pixels);
    return status;
}

static const UINT32 *settings_apps_icon(void *context, unsigned slot)
{
    (void)context;
    return scene.settings_apps_icons[slot];
}

static long paint_settings_apps(const NovaWmSceneGrant *grant, UINT32 id, GdiRect client)
{
    NovaWmSettingsAppsPaint *p = &scene.settings_apps;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_SETTINGS_APPS);
    r.offset = id;
    long status = NtNovaWmCtl(&r.header, sizeof(r), p, sizeof(*p));
    if (status) return status;
    if (p->scale != grant->mode.scale || p->apps.count > NOVA_WM_SETTINGS_APPS_MAX_ROWS)
        return ST_NOT_SUPPORTED;

    r.header.operation = NOVA_WM_SCENE_SETTINGS_APPS_ICON;
    for (unsigned i = 0; i < p->apps.count; ++i) {
        r.bytes = (UINT32)SettingsAppsAssetBytes(p, i);
        if (!r.bytes) continue;
        r.offset = i;
        status = NtNovaWmCtl(&r.header, sizeof(r), scene.settings_apps_icons[i], r.bytes);
        if (status) return status;
    }
    return SettingsPaintAppsSnapshot(p, grant->scene, client, settings_apps_icon, NULL) ? 0 : ST_NOT_SUPPORTED;
}

static long paint_settings_icons(const NovaWmSceneGrant *grant, UINT32 id, GdiRect client)
{
    NovaWmSettingsIconsPaint *p = &scene.settings_icons;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_SETTINGS_ICONS);
    r.offset = id;
    long status = NtNovaWmCtl(&r.header, sizeof(r), p, sizeof(*p));
    if (status) return status;
    if (p->scale != grant->mode.scale || p->sets > NOVA_WM_SETTINGS_ICONS_MAX_SETS)
        return ST_NOT_SUPPORTED;

    unsigned count = p->sets * NOVA_WM_SETTINGS_ICONS_PREVIEWS;
    size_t total = 0;
    for (unsigned i = 0; i < count; ++i) total += SettingsIconsAssetBytes(p, i);
    UINT8 *pixels = total ? malloc(total) : NULL;
    if (total && !pixels) return ST_NO_MEMORY;

    const UINT32 *assets[NOVA_WM_SETTINGS_ICONS_MAX_ASSETS] = {0};
    size_t offset = 0;
    r.header.operation = NOVA_WM_SCENE_SETTINGS_ICONS_ASSET;
    for (unsigned i = 0; i < count; ++i) {
        r.bytes = (UINT32)SettingsIconsAssetBytes(p, i);
        if (!r.bytes) continue;
        r.offset = i;
        assets[i] = (const UINT32 *)(pixels + offset);
        status = NtNovaWmCtl(&r.header, sizeof(r), pixels + offset, r.bytes);
        if (status) break;
        offset += r.bytes;
    }
    if (!status && !SettingsPaintIconsSnapshot(p, grant->scene, client, settings_asset_pixels, assets))
        status = ST_NOT_SUPPORTED;
    free(pixels);
    return status;
}

typedef struct {
    unsigned notepad_count, notepad_bytes;
    unsigned terminal_count, terminal_bytes;
    unsigned settings_operation, display_heads, display_selected, welcome_page, welcome_name_bytes;
    unsigned explorer_count, explorer_rows, explorer_preview, explorer_item;
    unsigned photos_count, photos_mode;
    bool welcome, welcome_enabled, store;
} NativePaintStats;

static void draw_store_icon(void *context, int x, int y, int size)
{
    const NovaWmStoreScenePaint *paint = context;
    AppPaintIcon(&paint->icon, paint->pixels, x, y, size);
}

static bool paint_store(const NovaWmSceneGrant *grant, GdiRect client)
{
    const NovaWmStoreScenePaint *paint = &scene.store;
    if (paint->reserved || paint->scale != grant->mode.scale ||
        (paint->icon.kind != NOVA_WM_ICON_ARGB &&
         (paint->icon.kind != NOVA_WM_ICON_APP || paint->icon.app_id != APP_STORE)))
        return false;
    return StorePaintSnapshot(&paint->viewport, grant->scene, client, draw_store_icon, &scene.store);
}

static long paint_settings(const NovaWmSceneGrant *grant, const NovaWmSceneFrame *frame, GdiRect client,
                           NativePaintStats *stats)
{
    UINT32 operation = frame->native.paint_operation;
    UINT32 window = frame->native.window;
    switch (operation) {
    case NOVA_WM_SCENE_SETTINGS_APPS: return paint_settings_apps(grant, window, client);
    case NOVA_WM_SCENE_SETTINGS_BACKGROUND: return paint_settings_background(grant, window, client);
    case NOVA_WM_SCENE_SETTINGS_ICONS: return paint_settings_icons(grant, window, client);
    case NOVA_WM_SCENE_SETTINGS_ACCOUNTS: return paint_settings_accounts(grant, window, client);
    }
    union {
        NovaWmSettingsSystemPaint system;
        NovaWmSettingsDisplayPaint display;
        NovaWmSettingsSoundPaint sound;
        NovaWmSettingsStoragePaint storage;
        NovaWmSettingsTimePaint time;
        NovaWmSettingsAboutPaint about;
        NovaWmSettingsPrinterPaint printers;
        NovaWmSettingsNetworkPaint network;
        NovaWmSettingsWifiPaint wifi;
        NovaWmSettingsFirewallPaint firewall;
        NovaWmSettingsBluetoothPaint bluetooth;
    } paint;
    size_t bytes = NovaWmSettingsPaintBytes(operation);
    if (!bytes || bytes > sizeof(paint)) return ST_NOT_SUPPORTED;
    NovaWmSceneReadRequest r = read_request(grant, operation);
    r.offset = window;
    long status = NtNovaWmCtl(&r.header, sizeof(r), &paint, (unsigned long)bytes);
    if (status) return status;

    bool rendered;
    switch (operation) {
    case NOVA_WM_SCENE_SETTINGS_SYSTEM:
        rendered = SettingsPaintSystemSnapshot(&paint.system, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_DISPLAY:
        rendered = SettingsPaintDisplaySnapshot(&paint.display, grant->scene, client);
        if (rendered) {
            stats->display_heads = paint.display.display.head_count;
            stats->display_selected = paint.display.display.selected_head;
        }
        break;
    case NOVA_WM_SCENE_SETTINGS_SOUND:
        rendered = SettingsPaintSoundSnapshot(&paint.sound, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_STORAGE:
        rendered = SettingsPaintStorageSnapshot(&paint.storage, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_TIME_LANGUAGE:
        rendered = SettingsPaintTimeSnapshot(&paint.time, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_ABOUT:
        rendered = SettingsPaintAboutSnapshot(&paint.about, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_PRINTERS:
        rendered = SettingsPaintPrintersSnapshot(&paint.printers, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_NETWORK:
        rendered = SettingsPaintNetworkSnapshot(&paint.network, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_WIFI:
        rendered = SettingsPaintWifiSnapshot(&paint.wifi, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_FIREWALL:
        rendered = SettingsPaintFirewallSnapshot(&paint.firewall, grant->scene, client);
        break;
    case NOVA_WM_SCENE_SETTINGS_BLUETOOTH:
        rendered = SettingsPaintBluetoothSnapshot(&paint.bluetooth, grant->scene, client);
        break;
    default: return ST_NOT_SUPPORTED;
    }
    return rendered ? 0 : ST_NOT_SUPPORTED;
}

static long paint_frame(const NovaWmSceneGrant *grant, NovaWmSceneFrame *snapshot, NativePaintStats *stats)
{
    GdiRect f = RECT(snapshot->frame.x, snapshot->frame.y, snapshot->frame.w, snapshot->frame.h);
    bool explorer = (snapshot->flags & NOVA_WM_SCENE_FRAME_EXPLORER) != 0;
    bool settings = (snapshot->flags & NOVA_WM_SCENE_FRAME_SETTINGS) != 0;
    bool photos = (snapshot->flags & NOVA_WM_SCENE_FRAME_PHOTOS) != 0;
    bool welcome = (snapshot->flags & NOVA_WM_SCENE_FRAME_WELCOME) != 0;
    bool store = (snapshot->flags & NOVA_WM_SCENE_FRAME_STORE) != 0;
    bool placeholder = (snapshot->flags & NOVA_WM_SCENE_FRAME_PLACEHOLDER) != 0;
    bool network_prompt = (snapshot->flags & NOVA_WM_SCENE_FRAME_NETWORK_PROMPT) != 0;
    GdiRect client = RECT(snapshot->client.x, snapshot->client.y, snapshot->client.w, snapshot->client.h);
    if (explorer) {
        long status = capture_explorer(grant, snapshot->native.window);
        if (status) return status;
    }
    if (welcome) {
        NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_WELCOME);
        r.offset = snapshot->native.window;
        long status = NtNovaWmCtl(&r.header, sizeof(r), scene.welcome_packet, sizeof(scene.welcome_packet));
        if (status) return status;
    }
    if (store) {
        NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_STORE);
        r.offset = snapshot->native.window;
        long status = NtNovaWmCtl(&r.header, sizeof(r), &scene.store, sizeof(scene.store));
        if (status) return status;
    }
    if (!GdiInClip(RECT(f.x - 24, f.y - 24, f.w + 48, f.h + 48))) {
        if (explorer) return paint_explorer(grant, snapshot->native.window, client, false);
        return photos ? paint_photos(grant, snapshot->native.window, client, false) : 0;
    }
    WmFrame frame = {
        .rect = f, .title = snapshot->title, .style = snapshot->style,
        .accent = snapshot->accent, .client_bg = snapshot->client_bg,
        .active = (snapshot->flags & NOVA_WM_SCENE_FRAME_ACTIVE) != 0,
        .acrylic = (snapshot->flags & NOVA_WM_SCENE_FRAME_ACRYLIC) != 0,
        .maximized = (snapshot->flags & NOVA_WM_SCENE_FRAME_MAXIMIZED) != 0,
        .fixed_size = (snapshot->flags & NOVA_WM_SCENE_FRAME_FIXED_SIZE) != 0,
        .popup = (snapshot->flags & NOVA_WM_SCENE_FRAME_POPUP) != 0,
        .hover = snapshot->hover,
    };
    uint64_t epoch = grant->header.epoch;
    bool calendar = (snapshot->flags & NOVA_WM_SCENE_FRAME_CALENDAR) != 0;
    bool notepad = (snapshot->flags & NOVA_WM_SCENE_FRAME_NOTEPAD) != 0;
    bool terminal = (snapshot->flags & NOVA_WM_SCENE_FRAME_TERMINAL) != 0;
    if (snapshot->icon_kind == NOVA_WM_SCENE_ICON_ARGB) {
        unsigned side = NOVA_WM_SCENE_ICON_SIDE * snapshot->icon_scale;
        NovaWmCopySurfaceRequest r = {
            .header = header(NOVA_WM_SCENE_ICON, epoch, sizeof(r)),
            .slice = {.width = side, .height = side},
        };
        if (calendar)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->calendar.window, .format = NOVA_WM_SCENE_ICON_NATIVE_CALENDAR,
            };
        else if (notepad)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_NOTEPAD,
            };
        else if (terminal)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_TERMINAL,
            };
        else if (explorer)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_EXPLORER,
            };
        else if (settings)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_SETTINGS,
            };
        else if (photos)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_PHOTOS,
            };
        else if (welcome)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_WELCOME,
            };
        else if (store)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_STORE,
            };
        else if (placeholder)
            r.expected = (NovaWmSurfaceDesc){
                .id = snapshot->native.window, .format = NOVA_WM_SCENE_ICON_NATIVE_PLACEHOLDER,
            };
        else
            r.expected = snapshot->surface;
        long status = NtNovaWmCtl(&r.header, sizeof(r), scene.pixels, side * side * sizeof(UINT32));
        if (status) return status;
    }
    WmDrawFrame(&frame, draw_icon, snapshot);

    GdiSetClip(client);
    long status = 0;
    if (calendar) {
        if (!CalendarPaintSnapshot(&snapshot->calendar.paint, client, snprintf)) status = ST_NOT_SUPPORTED;
    } else if (notepad) {
        NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_NOTEPAD);
        r.offset = snapshot->native.window;
        _Static_assert(NOVA_WM_NOTEPAD_MAX_BYTES <= sizeof(scene.pixels), "WM Notepad reply capacity");
        status = NtNovaWmCtl(&r.header, sizeof(r), scene.pixels, NOVA_WM_NOTEPAD_MAX_BYTES);
        if (!status) {
            NovaWmNotepadPaint paint;
            memcpy(&paint, scene.pixels, sizeof(paint));
            if (paint.text_bytes > NOVA_WM_NOTEPAD_MAX_BYTES - sizeof(paint) ||
                !NotepadPaintSnapshot(scene.pixels, sizeof(paint) + paint.text_bytes, grant->scene, client, snprintf)) {
                status = ST_NOT_SUPPORTED;
            } else {
                ++stats->notepad_count;
                stats->notepad_bytes += paint.text_bytes;
            }
        }
    } else if (terminal) {
        NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_TERMINAL);
        r.offset = snapshot->native.window;
        status = NtNovaWmCtl(&r.header, sizeof(r), scene.terminal_packet, sizeof(scene.terminal_packet));
        if (!status) {
            NovaWmTerminalPaint paint;
            memcpy(&paint, scene.terminal_packet, sizeof(paint));
            if (paint.bytes > sizeof(scene.terminal_packet) ||
                !TerminalPaintSnapshot(scene.terminal_packet, paint.bytes, grant->scene, client)) {
                status = ST_NOT_SUPPORTED;
            } else {
                ++stats->terminal_count;
                stats->terminal_bytes += paint.bytes;
            }
        }
    } else if (explorer) {
        status = paint_explorer(grant, snapshot->native.window, client, true);
        if (!status) {
            ++stats->explorer_count;
            stats->explorer_rows = scene.explorer.row_count;
            stats->explorer_preview = scene.explorer.flags & (NOVA_WM_EXPLORER_PREVIEW_DRIVE |
                                      NOVA_WM_EXPLORER_PREVIEW_EMPTY | NOVA_WM_EXPLORER_PREVIEW_ITEM);
            stats->explorer_item = scene.item_preview.kind;
        }
    } else if (settings) {
        status = paint_settings(grant, snapshot, client, stats);
        if (!status) stats->settings_operation = snapshot->native.paint_operation;
    } else if (welcome) {
        NovaWmWelcomePaint paint;
        memcpy(&paint, scene.welcome_packet, sizeof(paint));
        size_t bytes = WelcomePaintPacketBytes(&paint);
        if (!WelcomePaintSnapshot(scene.welcome_packet, bytes, grant->scene, client)) {
            status = ST_NOT_SUPPORTED;
        } else {
            stats->welcome = true;
            stats->welcome_page = paint.page;
            stats->welcome_name_bytes = paint.name_bytes;
            stats->welcome_enabled = paint.page != NOVA_WM_WELCOME_NAME ||
                                     WelcomeNameValid(paint.name, paint.name_bytes, NULL);
        }
    } else if (photos) {
        status = paint_photos(grant, snapshot->native.window, client, true);
        if (!status) {
            ++stats->photos_count;
            stats->photos_mode = scene.photos.mode;
        }
    } else if (store) {
        stats->store = paint_store(grant, client);
        if (!stats->store) status = ST_NOT_SUPPORTED;
    } else if (placeholder) {
        NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_PLACEHOLDER);
        r.offset = snapshot->native.window;
        NovaWmPlaceholderPaint *p = &scene.placeholder;
        status = NtNovaWmCtl(&r.header, sizeof(r), p, sizeof(*p));
        if (!status) {
            if (p->icon.kind != NOVA_WM_ICON_ARGB && p->icon.kind != NOVA_WM_ICON_APP) {
                status = ST_NOT_SUPPORTED;
            } else {
                AppPaintIcon(&p->icon, p->pixels, client.x + 24, client.y + 24, NOVA_WM_PLACEHOLDER_ICON_SIDE);
                PaintPlaceholderText(client, snapshot->title);
            }
        }
    } else if (network_prompt) {
        NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_NETWORK_PROMPT);
        r.offset = snapshot->native.window;
        NovaWmNetworkPromptPaint prompt;
        status = NtNovaWmCtl(&r.header, sizeof(r), &prompt, sizeof(prompt));
        if (!status) {
            if (!memchr(prompt.network, 0, sizeof(prompt.network)))
                status = ST_NOT_SUPPORTED;
            else
                PaintNetworkPrompt(client, prompt.network);
        }
    } else {
        status = paint_client(epoch, &snapshot->surface);
    }
    GdiResetClip();
    return status;
}

static void restore_background(const NovaWmTargetMode *mode, GdiRect damage)
{
    size_t row = ((size_t)(damage.y * (int)mode->scale - mode->y) * mode->stride_bytes) +
                 (size_t)(damage.x * (int)mode->scale - mode->x) * sizeof(UINT32);
    size_t length = (size_t)damage.w * mode->scale * sizeof(UINT32);
    for (unsigned y = 0; y < (unsigned)damage.h * mode->scale; ++y, row += mode->stride_bytes)
        memcpy(scene.image + row, scene.background + row, length);
}

static const UINT32 *start_icon_pixels(void *context, unsigned index)
{
    (void)context;
    return scene.start_pixels[index];
}

static bool valid_overlay_icon(const NovaWmIconPaint *icon)
{
    switch (icon->kind) {
    case NOVA_WM_ICON_NONE:
    case NOVA_WM_ICON_ARGB:
    case NOVA_WM_ICON_FILE:
        return true;
    case NOVA_WM_ICON_APP:
        return icon->app_id < APP_COUNT && memchr(icon->label, 0, sizeof(icon->label));
    case NOVA_WM_ICON_PROGRAM:
        return memchr(icon->label, 0, sizeof(icon->label)) != NULL;
    case NOVA_WM_ICON_FOLDER:
        return icon->app_id <= FOLDER_PROJECTS;
    default:
        return false;
    }
}

static bool valid_start_paint(const NovaWmStartSearchPaint *start, const NovaWmSceneGrant *grant)
{
    if ((grant->mode.scale != 1 && grant->mode.scale != 2) || start->count > NOVA_WM_START_MAX_RESULTS ||
        start->x < 0 || start->y < 0 || start->width <= 116 || start->height <= 154 ||
        (UINT64)start->x + start->width > grant->primary_width ||
        (UINT64)start->y + start->height > grant->primary_height ||
        (start->flags & ~NOVA_WM_START_AURORA) || start->footer.greeting > NOVA_WM_START_EVENING ||
        (start->footer.flags & ~(NOVA_WM_START_USER_HOVER | NOVA_WM_START_FILES_HOVER |
                                 NOVA_WM_START_PREFS_HOVER | NOVA_WM_START_POWER_HOVER |
                                  NOVA_WM_START_ACCOUNT_PICTURE)) ||
        !start->query[0] || !memchr(start->query, 0, sizeof(start->query)) ||
        !memchr(start->footer.user, 0, sizeof(start->footer.user)) ||
        !memchr(start->footer.initials, 0, sizeof(start->footer.initials)))
        return false;
    for (unsigned i = 0; i < start->count; i++) {
        const NovaWmStartResultPaint *result = &start->results[i];
        if ((result->flags & ~(NOVA_WM_START_RESULT_SELECTED | NOVA_WM_START_RESULT_HOVERED)) ||
            !valid_overlay_icon(&result->icon) ||
            !memchr(result->title, 0, sizeof(result->title)) ||
            !memchr(result->subtitle, 0, sizeof(result->subtitle)))
            return false;
    }
    return true;
}

static bool capture_start_avatar(const NovaWmSceneGrant *grant, const NovaWmStartFooterPaint *footer)
{
    if (!(footer->flags & NOVA_WM_START_ACCOUNT_PICTURE)) return true;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_START_AVATAR);
    for (size_t offset = 0; offset < sizeof(scene.avatar); offset += r.bytes) {
        size_t left = sizeof(scene.avatar) - offset;
        r.bytes = left > NOVA_WM_WALLPAPER_SLICE_MAX ? NOVA_WM_WALLPAPER_SLICE_MAX : left;
        r.offset = offset;
        if (NtNovaWmCtl(&r.header, sizeof(r), (UINT8 *)scene.avatar + offset, r.bytes))
            return false;
    }
    return true;
}

static bool paint_start_search(const NovaWmSceneGrant *grant)
{
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_START_SEARCH);
    NovaWmStartSearchPaint start;
    if (NtNovaWmCtl(&r.header, sizeof(r), &start, sizeof(start)) ||
        !valid_start_paint(&start, grant))
        return false;

    unsigned side = NOVA_WM_START_RESULT_ICON_SIDE * grant->mode.scale;
    r.header.operation = NOVA_WM_SCENE_START_SEARCH_ICON;
    r.bytes = side * side * sizeof(UINT32);
    for (unsigned i = 0; i < start.count; ++i) {
        if (start.results[i].icon.kind != NOVA_WM_ICON_ARGB) continue;
        r.offset = i;
        if (NtNovaWmCtl(&r.header, sizeof(r), scene.start_pixels[i], r.bytes)) return false;
    }
    if (!capture_start_avatar(grant, &start.footer)) return false;
    const UINT32 *picture = (start.footer.flags & NOVA_WM_START_ACCOUNT_PICTURE) ? scene.avatar : NULL;
    StartPaintSearchSnapshot(&start, start_icon_pixels, NULL, picture);
    scene.portrait_present = picture != NULL;
    return true;
}

static const UINT32 *home_icon_pixels(void *context, unsigned index)
{
    (void)context;
    return scene.home_pixels[scene.home_slots[index]];
}

static bool valid_home_paint(const NovaWmStartHomePaint *paint, const NovaWmSceneGrant *grant)
{
    if ((grant->mode.scale != 1 && grant->mode.scale != 2) || paint->count > NOVA_WM_START_HOME_MAX_ITEMS ||
        paint->x < 0 || paint->y < 0 || paint->width <= 116 || paint->height <= 154 ||
        (UINT64)paint->x + paint->width > grant->primary_width ||
        (UINT64)paint->y + paint->height > grant->primary_height ||
        (paint->flags & ~(NOVA_WM_START_AURORA | NOVA_WM_START_HOME_EMPTY_RECENTS)) ||
        paint->footer.greeting > NOVA_WM_START_EVENING ||
        (paint->footer.flags & ~(NOVA_WM_START_USER_HOVER | NOVA_WM_START_FILES_HOVER |
                                  NOVA_WM_START_PREFS_HOVER | NOVA_WM_START_POWER_HOVER |
                                  NOVA_WM_START_ACCOUNT_PICTURE)) ||
        !memchr(paint->footer.user, 0, sizeof(paint->footer.user)) ||
        !memchr(paint->footer.initials, 0, sizeof(paint->footer.initials)))
        return false;

    unsigned section = NOVA_WM_START_HOME_PINNED;
    for (unsigned i = 0; i < paint->count; ++i) {
        const NovaWmStartHomeItem *item = &paint->items[i];
        if (item->section < section || item->section > NOVA_WM_START_HOME_RECENT ||
            !paint->heading[item->section] || item->width <= 0 ||
            (item->flags & ~NOVA_WM_START_HOME_HOVER) || !valid_overlay_icon(&item->icon) ||
            !memchr(item->name, 0, sizeof(item->name)) ||
            !memchr(item->subtitle, 0, sizeof(item->subtitle)))
            return false;
        section = item->section;
    }
    return true;
}

static bool paint_start_home(const NovaWmSceneGrant *grant)
{
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_START_HOME);
    NovaWmStartHomePaint paint;
    if (NtNovaWmCtl(&r.header, sizeof(r), &paint, sizeof(paint)) ||
        !valid_home_paint(&paint, grant))
        return false;

    unsigned slot = 0;
    r.header.operation = NOVA_WM_SCENE_START_HOME_ICON;
    for (unsigned i = 0; i < paint.count; ++i) {
        const NovaWmStartHomeItem *item = &paint.items[i];
        if (item->icon.kind != NOVA_WM_ICON_ARGB) continue;
        if (slot == NOVA_WM_START_HOME_MAX_ARGB) return false;
        unsigned side = StartHomeIconSide(item->section) * grant->mode.scale;
        r.offset = i;
        r.bytes = side * side * sizeof(UINT32);
        if (NtNovaWmCtl(&r.header, sizeof(r), scene.home_pixels[slot], r.bytes)) return false;
        scene.home_slots[i] = (UINT8)slot++;
    }
    if (!capture_start_avatar(grant, &paint.footer)) return false;
    const UINT32 *picture = (paint.footer.flags & NOVA_WM_START_ACCOUNT_PICTURE) ? scene.avatar : NULL;
    StartPaintHomeSnapshot(&paint, home_icon_pixels, NULL, picture);
    scene.portrait_present = picture != NULL;
    return true;
}

static const UINT32 *dock_icon_pixels(void *context, unsigned index)
{
    (void)context;
    return scene.dock_pixels[index];
}

static bool paint_dock(const NovaWmSceneGrant *grant, UINT32 order)
{
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_DOCK);
    r.offset = order;
    NovaWmDockPaint dock;
    if (NtNovaWmCtl(&r.header, sizeof(r), &dock, sizeof(dock)) ||
        !dock.count || dock.count > NOVA_WM_DOCK_MAX_ITEMS || dock.tray.screen_width != grant->primary_width)
        return false;
    if (grant->mode.scale != 1 && grant->mode.scale != 2) return false;

    unsigned side = NOVA_WM_DOCK_ICON_SIDE * grant->mode.scale;
    r.header.operation = NOVA_WM_SCENE_DOCK_ICON;
    r.bytes = side * side * sizeof(UINT32);
    for (unsigned i = 0; i < dock.count; ++i) {
        if (dock.items[i].icon.kind != NOVA_WM_ICON_ARGB) continue;
        r.offset = i;
        if (NtNovaWmCtl(&r.header, sizeof(r), scene.dock_pixels[i], r.bytes)) return false;
    }
    DockPaintSnapshot(&dock, dock_icon_pixels, NULL);
    return true;
}

static bool valid_switcher_paint(const NovaWmSwitcherScenePaint *snapshot, const NovaWmSceneGrant *grant)
{
    const NovaWmSwitcherPaint *paint = &snapshot->paint;
    if ((grant->mode.scale != 1 && grant->mode.scale != 2) ||
        !paint->count || paint->count > NOVA_WM_SWITCHER_MAX_CARDS || paint->selected >= paint->count ||
        paint->screen_width <= 0 || paint->screen_height <= 0 ||
        (UINT32)paint->screen_width != grant->primary_width ||
        (UINT32)paint->screen_height != grant->primary_height)
        return false;
    unsigned bitmaps = 0;
    for (unsigned i = 0; i < paint->count; i++) {
        const NovaWmSwitcherCard *card = &paint->cards[i];
        const NovaWmIconPaint *icon = &snapshot->icons[i];
        if (!card->window_id) {
            if (card->flags || card->title[0] || icon->kind != NOVA_WM_ICON_NONE) return false;
            continue;
        }
        if ((card->flags & ~NOVA_WM_SWITCHER_MINIMIZED) ||
            !memchr(card->title, 0, sizeof(card->title)) ||
            icon->kind < NOVA_WM_ICON_ARGB || icon->kind > NOVA_WM_ICON_PROGRAM ||
            !valid_overlay_icon(icon))
            return false;
        for (unsigned j = 0; j < i; j++)
            if (paint->cards[j].window_id == card->window_id) return false;
        if (icon->kind == NOVA_WM_ICON_ARGB && ++bitmaps > NOVA_WM_SWITCHER_MAX_BITMAPS)
            return false;
    }
    return true;
}

static void paint_switcher_icon(void *context, UINT32 window_id, GdiRect rect)
{
    const NovaWmSwitcherScenePaint *snapshot = context;
    for (unsigned i = 0; i < snapshot->paint.count; i++) {
        if (snapshot->paint.cards[i].window_id != window_id) continue;
        const NovaWmIconPaint *icon = &snapshot->icons[i];
        const UINT32 *pixels = icon->kind == NOVA_WM_ICON_ARGB ?
                               scene.switcher_pixels[scene.switcher_slots[i]] : NULL;
        AppPaintIcon(icon, pixels, rect.x, rect.y, rect.w);
        return;
    }
}

static bool paint_dock_and_switcher(const NovaWmSceneGrant *grant)
{
    NovaWmSwitcherScenePaint snapshot;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_SWITCHER);
    if (NtNovaWmCtl(&r.header, sizeof(r), &snapshot, sizeof(snapshot)) ||
        !valid_switcher_paint(&snapshot, grant))
        return false;

    unsigned side = NOVA_WM_SWITCHER_ICON_SIDE * grant->mode.scale;
    r.header.operation = NOVA_WM_SCENE_SWITCHER_ICON;
    r.bytes = side * side * sizeof(UINT32);
    unsigned slot = 0;
    for (unsigned i = 0; i < snapshot.paint.count; i++) {
        if (snapshot.icons[i].kind != NOVA_WM_ICON_ARGB) continue;
        r.offset = i;
        if (NtNovaWmCtl(&r.header, sizeof(r), scene.switcher_pixels[slot], r.bytes)) return false;
        scene.switcher_slots[i] = (UINT8)slot++;
    }

    /* Native ordering is dock/tray, then Alt+Tab. Neither phase paints
     * until all the assets it needs are locally available. */
    if (!paint_dock(grant, NOVA_WM_SCENE_DOCK_BEFORE_SWITCHER)) return false;
    SwitcherPaint(&snapshot.paint, paint_switcher_icon, &snapshot);
    return true;
}

static bool paint_dock_and_context_menu(const NovaWmSceneGrant *grant)
{
    NovaWmContextMenuPaint snapshot;
    NovaWmSceneReadRequest r = read_request(grant, NOVA_WM_SCENE_CONTEXT_MENU);
    GdiRect panel, rows[NOVA_WM_CONTEXT_MENU_MAX_ROWS];
    if (NtNovaWmCtl(&r.header, sizeof(r), &snapshot, sizeof(snapshot)) ||
        snapshot.screen_w != grant->primary_width || snapshot.screen_h != grant->primary_height ||
        !ShellReplayContextMenu(&snapshot, false, &panel, rows) ||
        !paint_dock(grant, NOVA_WM_SCENE_DOCK_BEFORE_CONTEXT_MENU))
        return false;

    return ShellReplayContextMenu(&snapshot, true, &panel, rows);
}

static void change_render_state(const NovaWmSceneGrant *grant, unsigned operation)
{
    NovaWmSceneReadRequest r = read_request(grant, operation);
    NtNovaWmCtl(&r.header, sizeof(r), NULL, 0);
}

static void scene_recover(const NovaWmSceneGrant *grant, long status)
{
    if (status != ST_ACCESS_DENIED && status != ST_RETRY && status != ST_INVALID_DEVICE_STATE)
        change_render_state(grant, NOVA_WM_SCENE_DEFER);
}

void NovaWmSceneStep(uint64_t epoch, uint32_t session)
{
    if (scene.disabled) return;
    NovaWmRequest query = header(NOVA_WM_SCENE_QUERY, epoch, sizeof(query));
    NovaWmSceneGrant grant;
    long status = NtNovaWmCtl(&query, sizeof(query), &grant, sizeof(grant));
    if (status == ST_NOT_SUPPORTED) scene.disabled = true;
    if (status || !grant.primary_width || !grant.primary_height ||
        grant.flags != NOVA_WM_SCENE_BACKDROP_REPLAY ||
        !valid_reply(&grant.header, NOVA_WM_EVENT_SCENE_GRANT, sizeof(grant), epoch, session))
        return;

    const NovaWmTargetMode *m = &grant.mode;
    if ((m->scale != 1 && m->scale != 2) || !m->stride_bytes ||
        m->height > NOVA_WM_TARGET_MAX_BYTES / m->stride_bytes ||
        (UINT32)grant.primary_width * m->scale > m->width ||
        (UINT32)grant.primary_height * m->scale > m->height)
        return;
    size_t bytes = (size_t)m->stride_bytes * m->height;
    status = capture_background(&grant, bytes);
    if (status) {
        scene_recover(&grant, status);
        return;
    }

    NovaWmSceneReadRequest r = read_request(&grant, NOVA_WM_SCENE_FRAMES);
    status = NtNovaWmCtl(&r.header, sizeof(r), &scene.frames, sizeof(scene.frames));
    if (status) {
        scene_recover(&grant, status);
        return;
    }

    unsigned count = scene.frames.count;
    unsigned list_bytes = offsetof(NovaWmSceneFrames, frames) + count * sizeof(scene.frames.frames[0]);
    if (count > NOVA_WM_SCENE_MAX_FRAMES || scene.frames.reserved ||
        !valid_reply(&scene.frames.header, NOVA_WM_EVENT_SCENE_FRAMES, list_bytes, epoch, session))
        return;

    const NovaWmSceneRect *snap_rect = &scene.frames.snap_preview;
    bool snap_preview = snap_rect->w > 0 && snap_rect->h > 0;
    if (snap_preview && ((int64_t)snap_rect->x * m->scale < m->x ||
        (int64_t)snap_rect->y * m->scale < m->y ||
        ((int64_t)snap_rect->x + snap_rect->w) * m->scale > (int64_t)m->x + m->width ||
        ((int64_t)snap_rect->y + snap_rect->h) * m->scale > (int64_t)m->y + m->height)) {
        scene_recover(&grant, ST_NOT_SUPPORTED);
        return;
    }
    bool partial = (UINT64)grant.damage.width * m->scale != m->width ||
                   (UINT64)grant.damage.height * m->scale != m->height;
    for (unsigned i = 0; partial && i < count; ++i) {
        if (!(scene.frames.frames[i].flags & (NOVA_WM_SCENE_FRAME_SETTINGS | NOVA_WM_SCENE_FRAME_WELCOME |
                                             NOVA_WM_SCENE_FRAME_STORE | NOVA_WM_SCENE_FRAME_PLACEHOLDER |
                                             NOVA_WM_SCENE_FRAME_NETWORK_PROMPT))) continue;
        change_render_state(&grant, NOVA_WM_SCENE_REDRAW);
        return;
    }
    GdiRenderTarget target = {
        .base = (UINT32 *)scene.image, .stride = m->stride_bytes / sizeof(UINT32),
        .x0 = m->x, .y0 = m->y, .x1 = m->x + (int)m->width, .y1 = m->y + (int)m->height,
        .scale = m->scale, .screen_w = m->screen_width, .screen_h = m->screen_height,
        .bgr = m->format == NOVA_WM_TARGET_BGRX32,
    };
    GdiRect damage = RECT(grant.damage.x, grant.damage.y, grant.damage.width, grant.damage.height);
    GdiRasterSetTarget(&target);
    if (!GdiSetBounds(&damage)) return;
    restore_background(m, damage);

    unsigned win32_count = 0;
    NativePaintStats stats = {0};
    const NovaWmCalendarPaint *calendar = NULL;
    for (unsigned i = 0; i < count; ++i) {
        NovaWmSceneFrame *frame = &scene.frames.frames[i];
        if (frame->flags & NOVA_WM_SCENE_FRAME_CALENDAR) calendar = &frame->calendar.paint;
        else if (!(frame->flags & (NOVA_WM_SCENE_FRAME_NOTEPAD | NOVA_WM_SCENE_FRAME_TERMINAL |
                                   NOVA_WM_SCENE_FRAME_EXPLORER | NOVA_WM_SCENE_FRAME_SETTINGS |
                                   NOVA_WM_SCENE_FRAME_PHOTOS | NOVA_WM_SCENE_FRAME_WELCOME |
                                   NOVA_WM_SCENE_FRAME_STORE | NOVA_WM_SCENE_FRAME_PLACEHOLDER |
                                             NOVA_WM_SCENE_FRAME_NETWORK_PROMPT))) ++win32_count;
        status = paint_frame(&grant, frame, &stats);
        if (status) {
            scene_recover(&grant, status);
            return;
        }
    }
    if (snap_preview) WmDrawSnapPreview(RECT(snap_rect->x, snap_rect->y, snap_rect->w, snap_rect->h));
    if (partial && GdiBoundsSpoiled()) {
        change_render_state(&grant, NOVA_WM_SCENE_REDRAW);
        return;
    }

    scene.portrait_present = false;
    UINT32 overlay_flags = 0;
    if (!partial) {
        if (paint_start_search(&grant)) {
            overlay_flags = NOVA_WM_SCENE_PRESENT_START_SEARCH;
            if (paint_dock(&grant, NOVA_WM_SCENE_DOCK_AFTER_START)) overlay_flags |= NOVA_WM_SCENE_PRESENT_DOCK;
        } else if (paint_start_home(&grant)) {
            overlay_flags = NOVA_WM_SCENE_PRESENT_START_HOME;
            if (paint_dock(&grant, NOVA_WM_SCENE_DOCK_AFTER_START)) overlay_flags |= NOVA_WM_SCENE_PRESENT_DOCK;
        } else if (paint_dock_and_switcher(&grant)) {
            overlay_flags = NOVA_WM_SCENE_PRESENT_DOCK | NOVA_WM_SCENE_PRESENT_SWITCHER;
        } else if (paint_dock_and_context_menu(&grant)) {
            overlay_flags = NOVA_WM_SCENE_PRESENT_DOCK | NOVA_WM_SCENE_PRESENT_CONTEXT_MENU;
        } else if (paint_dock(&grant, 0)) {
            overlay_flags = NOVA_WM_SCENE_PRESENT_DOCK;
        }
    }

    NovaWmScenePresentRequest submit = {
        .header = header(NOVA_WM_SCENE_PRESENT, epoch, sizeof(submit)),
        .generation = grant.generation, .background = grant.background, .scene = grant.scene,
        .flags = overlay_flags,
        .address = (uint64_t)(uintptr_t)scene.image, .bytes = bytes, .damage = grant.damage,
    };
    submit.header.sequence = ++scene.sequence;
    NovaWmReply ack;
    status = NtNovaWmCtl(&submit.header, sizeof(submit), &ack, sizeof(ack));
    if (status == ST_REVISION_MISMATCH) scene.cached = 0;
    if (status == ST_NOT_SUPPORTED) scene_recover(&grant, status);
    if (status || !valid_reply(&ack, NOVA_WM_EVENT_SCENE_ACK, sizeof(ack), epoch, session) ||
        ack.sequence != submit.header.sequence)
        return;
    if ((grant.flags & NOVA_WM_SCENE_BACKDROP_REPLAY) && scene.backdrop_generation != grant.background) {
        printf("nova-wm: painted desktop background in Ring 3, scene %u\n", grant.scene);
        fflush(stdout);
        scene.backdrop_generation = grant.background;
    }
    if (snap_preview != scene.snap_preview) {
        printf("nova-wm: snap preview %s in Ring 3, scene %u\n",
               snap_preview ? "painted" : "cleared", grant.scene);
        fflush(stdout);
        scene.snap_preview = snap_preview;
    }
    if (stats.notepad_count) {
        printf("nova-wm: painted Notepad in Ring 3, %u windows, %u viewport bytes, scene %u\n",
               stats.notepad_count, stats.notepad_bytes, grant.scene);
        fflush(stdout);
    }
    if (stats.terminal_count &&
        (scene.terminal_generation != grant.generation || scene.terminal_bytes != stats.terminal_bytes)) {
        printf("nova-wm: painted Terminal in Ring 3, %u windows, %u viewport bytes, scene %u\n",
               stats.terminal_count, stats.terminal_bytes, grant.scene);
        fflush(stdout);
        scene.terminal_generation = grant.generation;
        scene.terminal_bytes = stats.terminal_bytes;
    }
    if ((overlay_flags & NOVA_WM_SCENE_PRESENT_SWITCHER) && scene.switcher_generation != grant.generation) {
        printf("nova-wm: painted Alt+Tab in Ring 3, scene %u\n", grant.scene);
        fflush(stdout);
        scene.switcher_generation = grant.generation;
    }
    UINT32 explorer_preview = stats.explorer_preview;
    if (explorer_preview & NOVA_WM_EXPLORER_PREVIEW_ITEM) explorer_preview |= stats.explorer_item << 16;
    if (explorer_preview && (scene.explorer_preview_mode != explorer_preview || scene.explorer_generation != grant.generation)) {
        const char *kind = "empty";
        if (explorer_preview & NOVA_WM_EXPLORER_PREVIEW_DRIVE) kind = "drive";
        if (explorer_preview & NOVA_WM_EXPLORER_PREVIEW_ITEM) {
            switch (stats.explorer_item) {
            case NOVA_WM_EXPLORER_ITEM_PNG: kind = "photo"; break;
            case NOVA_WM_EXPLORER_ITEM_FILE: kind = "file"; break;
            case NOVA_WM_EXPLORER_ITEM_ICON: kind = "icon"; break;
            default: kind = "folder"; break;
            }
        }
        printf("nova-wm: painted Explorer %s preview in Ring 3, scene %u\n", kind, grant.scene);
        fflush(stdout);
    }
    scene.explorer_preview_mode = explorer_preview;
    if (stats.explorer_count && scene.explorer_generation != grant.generation) {
        printf("nova-wm: painted Explorer in Ring 3, %u rows, scene %u\n",
               stats.explorer_rows, grant.scene);
        fflush(stdout);
        scene.explorer_generation = grant.generation;
    }
    if (!partial && scene.explorer_count != stats.explorer_count) {
        scene.explorer_count = stats.explorer_count;
        if (stats.explorer_count > 1) {
            printf("nova-wm: painted %u Explorer windows in Ring 3, scene %u\n",
                   stats.explorer_count, grant.scene);
            fflush(stdout);
        }
    }
    bool settings_changed = scene.settings_generation != grant.generation ||
                            scene.settings_operation != stats.settings_operation;
    if (stats.settings_operation && settings_changed) {
        const char *page = "System";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_FIREWALL) page = "Firewall";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_NETWORK) page = "Network";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_WIFI) page = "Wi-Fi";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_BLUETOOTH) page = "Bluetooth";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_PRINTERS) page = "Printers";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_ABOUT) page = "About";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_APPS) page = "Apps";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_DISPLAY) page = "Display";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_STORAGE) page = "Storage";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_SOUND) page = "Sound";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_BACKGROUND) page = "Background";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_ICONS) page = "Icons";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_TIME_LANGUAGE) page = "Time & language";
        if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_ACCOUNTS) page = "Accounts";
        printf("nova-wm: painted Settings %s in Ring 3, scene %u\n", page, grant.scene);
        fflush(stdout);
        scene.settings_generation = grant.generation;
    }
    if (stats.settings_operation == NOVA_WM_SCENE_SETTINGS_BACKGROUND) {
        const NovaWmSettingsBackgroundPaint *p = &scene.settings_background;
        unsigned active = 0;
        for (unsigned i = 0; i < p->pictures; ++i)
            if (p->picture[i].active) { active = i + 1; break; }
        if (settings_changed || scene.settings_background_theme != p->theme ||
            scene.settings_background_adoption != p->aurora.adoption || scene.settings_background_picture != active) {
            printf("nova-wm: painted Settings Background theme %u, adopted %llu, picture %u, scene %u\n",
                   p->theme, (unsigned long long)p->aurora.adoption, active, grant.scene);
            fflush(stdout);
            scene.settings_background_theme = p->theme;
            scene.settings_background_adoption = p->aurora.adoption;
            scene.settings_background_picture = active;
        }
    }
    if (stats.display_heads > 1 &&
        (settings_changed || scene.display_heads != stats.display_heads || scene.display_selected != stats.display_selected)) {
        printf("nova-wm: painted Settings Display arrangement in Ring 3, %u heads, selected %u, scene %u\n",
               stats.display_heads, stats.display_selected + 1, grant.scene);
        fflush(stdout);
    }
    scene.display_heads = stats.display_heads;
    scene.display_selected = stats.display_selected;
    scene.settings_operation = stats.settings_operation;
    if (stats.welcome &&
        (scene.welcome_generation != grant.generation || scene.welcome_page != stats.welcome_page ||
         scene.welcome_name_bytes != stats.welcome_name_bytes || scene.welcome_enabled != stats.welcome_enabled)) {
        static const char *const pages[] = { "Intro", "Name", "Time zone", "Keyboard", "Display", "Finish" };
        printf("nova-wm: painted Welcome %s in Ring 3, name bytes %u, next %s, scene %u\n",
               pages[stats.welcome_page], stats.welcome_name_bytes,
               stats.welcome_enabled ? "enabled" : "disabled", grant.scene);
        fflush(stdout);
        scene.welcome_generation = grant.generation;
        scene.welcome_page = stats.welcome_page;
        scene.welcome_name_bytes = stats.welcome_name_bytes;
        scene.welcome_enabled = stats.welcome_enabled;
    }
    if (stats.photos_count && (scene.photos_generation != grant.generation || scene.photos_mode != stats.photos_mode)) {
        printf("nova-wm: painted Photos %s in Ring 3, scene %u\n",
               stats.photos_mode == NOVA_WM_PHOTOS_FILE ? "file" : "gallery", grant.scene);
        fflush(stdout);
        scene.photos_generation = grant.generation;
        scene.photos_mode = stats.photos_mode;
    }
    if (!partial && scene.photos_count != stats.photos_count) {
        scene.photos_count = stats.photos_count;
        if (stats.photos_count > 1) {
            printf("nova-wm: painted %u Photos windows in Ring 3, scene %u\n", stats.photos_count, grant.scene);
            fflush(stdout);
        }
    }
    const NovaWmStorePaint *store = &scene.store.viewport;
    if (stats.store && (scene.store_generation != grant.generation ||
        scene.store_category != store->header.category || scene.store_position != store->header.bar.pos ||
        scene.store_rows != store->row_count)) {
        printf("nova-wm: painted App Store %s in Ring 3, scroll %d, %u rows, scene %u\n",
               StoreCategoryNames[store->header.category], store->header.bar.pos, store->row_count, grant.scene);
        scene.store_generation = grant.generation;
        scene.store_category = store->header.category;
        scene.store_position = store->header.bar.pos;
        scene.store_rows = store->row_count;
    }
    if ((overlay_flags & NOVA_WM_SCENE_PRESENT_START_SEARCH) && scene.start_generation != grant.generation) {
        printf("nova-wm: painted Start search in Ring 3, scene %u\n", grant.scene);
        fflush(stdout);
        scene.start_generation = grant.generation;
    }
    if ((overlay_flags & NOVA_WM_SCENE_PRESENT_START_HOME) && scene.home_generation != grant.generation) {
        printf("nova-wm: painted Start Home in Ring 3, scene %u\n", grant.scene);
        fflush(stdout);
        scene.home_generation = grant.generation;
    }
    if (scene.portrait_present && scene.portrait_generation != grant.generation) {
        printf("nova-wm: painted Start account thumbnail in Ring 3, scene %u\n", grant.scene);
        fflush(stdout);
        scene.portrait_generation = grant.generation;
    }
    if ((overlay_flags & NOVA_WM_SCENE_PRESENT_CONTEXT_MENU) && scene.context_menu_generation != grant.generation) {
        printf("nova-wm: painted shell context menu in Ring 3, scene %u\n", grant.scene);
        fflush(stdout);
        scene.context_menu_generation = grant.generation;
    }
    if ((overlay_flags & NOVA_WM_SCENE_PRESENT_DOCK) && scene.dock_generation != grant.generation) {
        printf("nova-wm: painted dock and tray in Ring 3, scene %u\n", grant.scene);
        fflush(stdout);
        scene.dock_generation = grant.generation;
    }
    if (calendar && (scene.calendar_year != calendar->view_year || scene.calendar_month != calendar->view_month ||
        scene.presented_generation != grant.generation)) {
        printf("nova-wm: painted Calendar in Ring 3, %04d-%02d, scene %u\n",
               calendar->view_year, calendar->view_month, grant.scene);
        fflush(stdout);
    }
    scene.calendar_year = calendar ? calendar->view_year : 0;
    scene.calendar_month = calendar ? calendar->view_month : 0;
    if (partial || scene.presented_count != win32_count || scene.presented_generation != grant.generation) {
        printf("nova-wm: composed %u Win32 windows, %s, scene %u\n",
               win32_count, partial ? "partial" : "full", grant.scene);
        fflush(stdout);
        scene.presented_count = win32_count;
        scene.presented_generation = grant.generation;
    }
}
