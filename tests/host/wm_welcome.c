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

static const char *test_timezone_row(const void *context, unsigned index)
{
    const NovaWmWelcomeTimezone *tz = context;
    return tz->rows[index];
}

static const char *test_keyboard_row(const void *context, unsigned index)
{
    const NovaWmWelcomeKeyboard *kbd = context;
    return kbd->rows[index];
}

static void assert_stock_pixels(unsigned page, int scale, bool partial, const UINT32 *pixels, size_t count)
{
    if (page < NOVA_WM_WELCOME_KEYBOARD) return;
    /* Stock raster from ff9536cd. Dimensions are icon kind, scale and clip. */
    static const uint64_t expected[3][2][2][2] = {
        [NOVA_WM_WELCOME_KEYBOARD - NOVA_WM_WELCOME_KEYBOARD] = {
            {
                { UINT64_C(0x875c44406cf1ba9e), UINT64_C(0xe2c8b476755bc0e2) },
                { UINT64_C(0x364d91fb3e57b4f4), UINT64_C(0xd008d48de202e7d3) },
            },
            {
                { UINT64_C(0xe0c6e5a868ef15bf), UINT64_C(0x40c2eccc1a510aa7) },
                { UINT64_C(0x386a496e7da7028b), UINT64_C(0xe85e9e69c568b908) },
            },
        },
        [NOVA_WM_WELCOME_DISPLAY - NOVA_WM_WELCOME_KEYBOARD] = {
            {
                { UINT64_C(0xd759f56b1c0239fd), UINT64_C(0x9b4646041ec20f4d) },
                { UINT64_C(0x73629811b5b003f9), UINT64_C(0x4649b5b0db40678e) },
            },
            {
                { UINT64_C(0x2a6fceadd881ff34), UINT64_C(0x118240fabe207bbc) },
                { UINT64_C(0x7662b1799ac03b92), UINT64_C(0x51b8767629812c21) },
            },
        },
        [NOVA_WM_WELCOME_FINISH - NOVA_WM_WELCOME_KEYBOARD] = {
            {
                { UINT64_C(0x53a6ec6c0f10db50), UINT64_C(0xaa267a8080472b36) },
                { UINT64_C(0x9e42643a77c64978), UINT64_C(0x8e87ece12ee0e07a) },
            },
            {
                { UINT64_C(0x10390e2dd09be9b5), UINT64_C(0x72b42c104e755693) },
                { UINT64_C(0xf13d0fc4a1da1dab), UINT64_C(0xb2145de702a128a1) },
            },
        },
    };
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < count; ++i)
        hash = (hash ^ pixels[i]) * UINT64_C(1099511628211);
    assert(hash == expected[page - NOVA_WM_WELCOME_KEYBOARD][argb][scale - 1][partial]);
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
    NovaWmWelcomeKeyboard kbd = {
        .count = 3, .selected = partial ? 0 : 2, .test_count = partial ? 0 : NOVA_WM_WELCOME_KBD_TEST,
        .rows = { "English (United States)", "French (Switzerland)", "German" },
    };
    for (unsigned i = 0; i < NOVA_WM_WELCOME_KBD_TEST; i++)
        kbd.test[i] = (NovaWmWelcomeGlyph){ .base = 'W' };
    const NovaWmWelcomeGlyph accented[] = {
        { 'A', 0xB4 }, { 'a', 0x60 }, { 'o', 0x5E }, { 'c', 0x2C7 }, { 'u', 0xA8 },
        { 'n', 0x7E }, { 'c', 0xB8 }, { 'a', 0x2DB }, { 'A', 0x2DA }, { 'z', 0x2D9 },
        { 0 }, { 'i', 0 }, { ' ', 0 }, { 0 }
    };
    if (kbd.test_count)
        memcpy(kbd.test + kbd.test_count - sizeof(accented) / sizeof(accented[0]), accented, sizeof(accented));
    NovaWmWelcomeDisplay display = {
        .count = partial ? 0 : 5, .selected = partial ? 0 : 3,
        .headline = "The display shows 1024 x 768 now. Pick another to try it; it is kept from then on.",
        .modes = { "800 x 600", "", "1024 x 768", "1280 x 720", "1920 x 1080" },
    };
    NovaWmWelcomeFinish finish = { .headline = "You're all set, ABCDEFGHIJKLMNOPQRST" };
    size_t extra = 0;
    switch (page) {
    case NOVA_WM_WELCOME_TIMEZONE:
        extra = sizeof(tz);
        assert(WelcomeMakeTimezoneSnapshot(client, partial, &tz, generation, (unsigned)scale, export_icon,
                                           packet, sizeof(packet), &bytes));
        break;
    case NOVA_WM_WELCOME_KEYBOARD:
        extra = sizeof(kbd);
        assert(WelcomeMakePageSnapshot(client, page, partial, &kbd, generation, (unsigned)scale, export_icon,
                                       packet, sizeof(packet), &bytes));
        break;
    case NOVA_WM_WELCOME_DISPLAY:
        extra = sizeof(display);
        assert(WelcomeMakePageSnapshot(client, page, false, &display, generation, (unsigned)scale, export_icon,
                                       packet, sizeof(packet), &bytes));
        break;
    case NOVA_WM_WELCOME_FINISH:
        extra = sizeof(finish);
        assert(WelcomeMakePageSnapshot(client, page, false, &finish, generation, (unsigned)scale, export_icon,
                                       packet, sizeof(packet), &bytes));
        break;
    default:
        assert(WelcomeMakePaintSnapshot(client, page, name, length, generation, (unsigned)scale, export_icon,
                                        packet, sizeof(packet), &bytes));
    }
    NovaWmWelcomePaint wire;
    memcpy(&wire, packet, sizeof(wire));
    unsigned side = NOVA_WM_WELCOME_ICON_SIDE * (unsigned)scale;
    assert(bytes == sizeof(wire) + (argb ? side * side * sizeof(uint32_t) : 0) + extra);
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
    } else if (page == NOVA_WM_WELCOME_KEYBOARD) {
        WelcomePaintSidebar(client, page, partial, native_icon, NULL);
        WelcomePaintKeyboard(client, partial, kbd.count, kbd.selected, test_keyboard_row, &kbd,
                             kbd.test, kbd.test_count);
    } else if (page == NOVA_WM_WELCOME_DISPLAY) {
        WelcomePaintSidebar(client, page, false, native_icon, NULL);
        WelcomePaintDisplay(client, &display);
    } else if (page == NOVA_WM_WELCOME_FINISH) {
        WelcomePaintSidebar(client, page, false, native_icon, NULL);
        WelcomePaintFinish(client, &finish);
    } else {
        WelcomePaintEarly(client, page, false, name, length, native_icon, NULL);
    }

    target.base = peer;
    GdiRasterSetTarget(&target);
    GdiSetClip(partial ? damage : client);
    GdiFillRect(client, UI_BG);
    assert(WelcomePaintSnapshot(packet, bytes, generation, client));
    assert(memcmp(native, peer, size) == 0);
    assert_stock_pixels(page, scale, partial, peer, count);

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
    unsigned char *data = packet + bytes - extra;
    if (page == NOVA_WM_WELCOME_KEYBOARD) {
        kbd.test_count = NOVA_WM_WELCOME_KBD_TEST + 1;
        memcpy(data, &kbd, sizeof(kbd));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
        kbd.test_count = 1;
        kbd.test[0] = (NovaWmWelcomeGlyph){ .base = 0xE9 };
        memcpy(data, &kbd, sizeof(kbd));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
        kbd.test[0] = (NovaWmWelcomeGlyph){ .accent = 0xB4 };
        memcpy(data, &kbd, sizeof(kbd));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
        kbd.test_count = 0;
        kbd.count = NOVA_WM_WELCOME_KBD_ROWS;
        memcpy(data, &kbd, sizeof(kbd));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
    }
    if (page == NOVA_WM_WELCOME_DISPLAY) {
        display.count = NOVA_WM_WELCOME_MODE_COUNT + 1;
        memcpy(data, &display, sizeof(display));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
        display.count = 1;
        display.selected = 1;
        memset(display.modes[0], 'X', sizeof(display.modes[0]));
        memcpy(data, &display, sizeof(display));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
    }
    if (page == NOVA_WM_WELCOME_FINISH) {
        finish.headline[sizeof(finish.headline) - 1] = 'X';
        memcpy(data, &finish, sizeof(finish));
        assert(!WelcomePaintSnapshot(packet, bytes, generation, client));
    }
    const NovaWmWelcomePaint valid = wire;
    wire.page = NOVA_WM_WELCOME_FINISH + 1;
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
        assert(WelcomeSnapshotEligible(page, false, false, false));
        assert(!WelcomeSnapshotEligible(page, true, false, false));
        assert(WelcomeSnapshotEligible(page, false, true, false) == (page == NOVA_WM_WELCOME_TIMEZONE));
        assert(WelcomeSnapshotEligible(page, false, false, true) == (page == NOVA_WM_WELCOME_KEYBOARD));
    }
    assert(!WelcomeSnapshotEligible(NOVA_WM_WELCOME_FINISH + 1, false, false, false));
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
    assert(!WelcomeMakePaintSnapshot(c, NOVA_WM_WELCOME_KEYBOARD, "", 0, generation, 2, export_icon, packet,
                                     sizeof(packet), &written));
    assert(!WelcomeMakePaintSnapshot(c, NOVA_WM_WELCOME_INTRO, "", 0, generation, 2,
                                     export_icon, packet, sizeof(NovaWmWelcomePaint) +
                                     NOVA_WM_WELCOME_ICON_MAX_PIXELS * sizeof(uint32_t) - 1, &written));
    NovaWmWelcomeDisplay display = {0};
    assert(!WelcomeMakePageSnapshot(c, NOVA_WM_WELCOME_DISPLAY, true, &display, generation, 2,
                                    export_icon, packet, sizeof(packet), &written));
    assert(!WelcomeMakePageSnapshot(c, NOVA_WM_WELCOME_DISPLAY, false, &display, generation, 2,
                                    export_icon, packet, sizeof(NovaWmWelcomePaint) + sizeof(display) +
                                    NOVA_WM_WELCOME_ICON_MAX_PIXELS * sizeof(uint32_t) - 1, &written));
    assert(written == 91 && packet[0] == 0x77 && packet[sizeof(packet) - 1] == 0x77);

    const char *const names[] = { "", "   ", "Nova User  ", "No. ", "ABCDEFGHIJKLMNOPQRST" };
    for (int mode = 0; mode <= 1; mode++) {
        argb = mode;
        for (int scale = 1; scale <= 2; scale++) {
            compare_page(NOVA_WM_WELCOME_INTRO, "Private Name", scale, false);
            compare_page(NOVA_WM_WELCOME_TIMEZONE, "", scale, false);
            compare_page(NOVA_WM_WELCOME_TIMEZONE, "", scale, true);
            compare_page(NOVA_WM_WELCOME_KEYBOARD, "", scale, false);
            compare_page(NOVA_WM_WELCOME_KEYBOARD, "", scale, true);
            compare_page(NOVA_WM_WELCOME_DISPLAY, "", scale, false);
            compare_page(NOVA_WM_WELCOME_DISPLAY, "", scale, true);
            compare_page(NOVA_WM_WELCOME_FINISH, "", scale, false);
            compare_page(NOVA_WM_WELCOME_FINISH, "", scale, true);
            for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
                compare_page(NOVA_WM_WELCOME_NAME, names[i], scale, i % 2 != 0);
        }
    }
    return 0;
}
