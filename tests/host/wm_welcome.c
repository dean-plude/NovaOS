#include <assert.h>
#include <stdlib.h>
#include <string.h>

#undef __unused
#undef __used
#include "../../kernel/apps/welcome_view.h"
#include "../../kernel/apps/icon_view.h"
#include "../../kernel/apps/palette.h"
#include "../../kernel/gdi/raster.h"

static const uint64_t generation = UINT64_C(0x9234567654321001);
static _Alignas(uint32_t) unsigned char packet[NOVA_WM_WELCOME_MAX_BYTES];
static bool argb;

void *GdiAlloc(size_t size) { return malloc(size); }
void *GdiAllocZero(size_t size) { return calloc(1, size); }
void GdiFree(void *memory) { free(memory); }

static void export_icon(uint32_t scale, NovaWmIconPaint *icon, uint32_t *pixels)
{
    if (!argb) {
        *icon = (NovaWmIconPaint){ NOVA_WM_ICON_APP, APP_WELCOME, UI_ACCENT, "Set" };
        return;
    }
    *icon = (NovaWmIconPaint){ .kind = NOVA_WM_ICON_ARGB };
    unsigned side = NOVA_WM_WELCOME_ICON_SIDE * scale;
    for (unsigned y = 0; y < side; y++)
        for (unsigned x = 0; x < side; x++)
            pixels[y * side + x] = 0x80000000u | ((x * 3) << 16) | ((y * 2) << 8) | (x ^ y);
}

static void native_icon(void *context, int x, int y, int size)
{
    uint32_t pixels[NOVA_WM_WELCOME_ICON_MAX_PIXELS];
    NovaWmIconPaint icon;
    (void)context;
    export_icon((uint32_t)GdiScale(), &icon, pixels);
    AppPaintIcon(&icon, pixels, x, y, size);
}

static const char *test_timezone_row(void *context, unsigned index)
{
    const NovaWmWelcomeTimezone *tz = context;
    return tz->rows[index];
}

static void compare_page(unsigned page, const char *name, int scale, bool partial)
{
    GdiRect client = RECT(-12, 24, WELCOME_WIDTH, WELCOME_HEIGHT);
    GdiRect damage = RECT(12, 52, 686, 438);
    size_t bytes = 0;
    unsigned length = (unsigned)strlen(name);
    bool timezone = page == NOVA_WM_WELCOME_TIMEZONE;
    NovaWmWelcomeTimezone tz = {
        .count = 2, .selected = 1, .headline = "It is 10:00 there now. Type a city to find its zone.",
        .find = "Rome", .rows = { "(UTC+01:00) Berlin, Rome, Amsterdam", "(UTC+02:00) Athens" },
    };
    if (timezone)
        assert(WelcomeMakeTimezoneSnapshot(client, partial, &tz, generation, (unsigned)scale, export_icon,
                                           packet, sizeof(packet), &bytes));
    else
        assert(WelcomeMakePaintSnapshot(client, page, name, length, generation, (unsigned)scale, export_icon,
                                        packet, sizeof(packet), &bytes));
    NovaWmWelcomePaint wire;
    memcpy(&wire, packet, sizeof(wire));
    unsigned side = NOVA_WM_WELCOME_ICON_SIDE * (unsigned)scale;
    assert(bytes == sizeof(wire) + (argb ? side * side * sizeof(uint32_t) : 0) + (timezone ? sizeof(tz) : 0));
    assert(bytes == WelcomePaintPacketBytes(&wire));
    assert(wire.name_bytes == (page == NOVA_WM_WELCOME_NAME ? length : 0));

    int width = 750 * scale, height = 520 * scale;
    size_t count = (size_t)width * height, size = count * sizeof(UINT32);
    UINT32 *native = malloc(size), *peer = malloc(size);
    assert(native && peer);
    for (size_t i = 0; i < count; i++) native[i] = peer[i] = ((UINT32)i * 0x5739u) & 0xffffffu;
    GdiRenderTarget target = {
        .base = native, .stride = width, .scale = scale, .bgr = scale == 2,
        .x0 = -24 * scale, .x1 = width - 24 * scale, .y0 = 0, .y1 = height,
        .screen_w = width, .screen_h = height,
    };
    GdiRasterSetTarget(&target);
    GdiSetClip(partial ? damage : client);
    GdiFillRect(client, UI_BG);
    if (timezone) {
        WelcomePaintSidebar(client, page, partial, native_icon, NULL);
        WelcomePaintTimezone(client, partial, tz.headline, tz.find, tz.count, tz.selected, test_timezone_row, &tz);
    } else {
        WelcomePaintEarly(client, page, false, name, length, native_icon, NULL);
    }

    target.base = peer;
    GdiRasterSetTarget(&target);
    GdiSetClip(partial ? damage : client);
    GdiFillRect(client, UI_BG);
    assert(WelcomePaintSnapshot(packet, bytes, generation, client));
    assert(memcmp(native, peer, size) == 0);

    assert(!WelcomePaintSnapshot(packet, bytes - 1, generation, client));
    assert(!WelcomePaintSnapshot(packet, bytes, generation + 1, client));
    assert(!WelcomePaintSnapshot(packet + 1, bytes - 1, generation, client));
    assert(!WelcomePaintSnapshot(packet, bytes, generation, RECT(client.x, client.y, client.w - 1, client.h)));
    assert(!WelcomePaintSnapshot(packet, bytes, generation, RECT(INT32_MAX, client.y, client.w, client.h)));
    if (timezone) {
        unsigned char *data = packet + bytes - sizeof(tz);
        tz.selected = tz.count + 1;
        memcpy(data, &tz, sizeof(tz));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
        tz.selected = 1;
        memcpy(data, &tz, sizeof(tz));
    }
    const NovaWmWelcomePaint valid = wire;
    wire.page = 6;
    memcpy(packet, &wire, sizeof(wire));
    assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
    wire = valid;
    wire.scale = (uint32_t)(3 - scale);
    memcpy(packet, &wire, sizeof(wire));
    assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
    wire = valid;
    wire.name_bytes = NOVA_WM_WELCOME_NAME_MAX + 1;
    memcpy(packet, &wire, sizeof(wire));
    assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
    wire = valid;
    wire.icon.kind = NOVA_WM_ICON_FOLDER;
    memcpy(packet, &wire, sizeof(wire));
    assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
    assert(memcmp(native, peer, size) == 0);

    GdiRasterSetTarget(NULL);
    free(native);
    free(peer);
}

int main(void)
{
    for (unsigned page = 0; page < 6; page++) {
        assert(WelcomeSnapshotEligible(page, false, false, false) == (page <= NOVA_WM_WELCOME_TIMEZONE));
        assert(!WelcomeSnapshotEligible(page, true, false, false));
        assert(WelcomeSnapshotEligible(page, false, true, false) == (page == NOVA_WM_WELCOME_TIMEZONE));
        assert(!WelcomeSnapshotEligible(page, false, false, true));
    }
    char trimmed[NOVA_WM_WELCOME_NAME_MAX + 1];
    assert(!WelcomeNameValid("", 0, NULL));
    assert(!WelcomeNameValid("   ", 3, NULL));
    assert(!WelcomeNameValid("No. ", 4, NULL));
    assert(WelcomeNameValid("  Nova User  ", 13, trimmed) && !strcmp(trimmed, "Nova User"));

    GdiRect c = RECT(0, 0, WELCOME_WIDTH, WELCOME_HEIGHT);
    size_t written = 91;
    memset(packet, 0x77, sizeof(packet));
    assert(!WelcomeMakePaintSnapshot(c, NOVA_WM_WELCOME_NAME, "one", 2, generation, 2,
                                     export_icon, packet, sizeof(packet), &written));
    assert(!WelcomeMakePaintSnapshot(c, 3, "", 0, generation, 2, export_icon, packet,
                                     sizeof(packet), &written));
    assert(!WelcomeMakePaintSnapshot(c, NOVA_WM_WELCOME_INTRO, "", 0, generation, 2,
                                     export_icon, packet, sizeof(NovaWmWelcomePaint) +
                                     NOVA_WM_WELCOME_ICON_MAX_PIXELS * sizeof(uint32_t) - 1, &written));
    assert(written == 91 && packet[0] == 0x77 && packet[sizeof(packet) - 1] == 0x77);

    const char *const names[] = { "", "   ", "Nova User  ", "No. ", "ABCDEFGHIJKLMNOPQRST" };
    for (int mode = 0; mode <= 1; mode++) {
        argb = mode;
        for (int scale = 1; scale <= 2; scale++) {
            compare_page(NOVA_WM_WELCOME_INTRO, "Private Name", scale, false);
            compare_page(NOVA_WM_WELCOME_TIMEZONE, "", scale, false);
            compare_page(NOVA_WM_WELCOME_TIMEZONE, "", scale, true);
            for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
                compare_page(NOVA_WM_WELCOME_NAME, names[i], scale, i % 2 != 0);
        }
    }
    return 0;
}
