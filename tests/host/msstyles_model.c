#include "theme_model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void color(const MsTheme *theme, int cls, int part, int state, int id,
                  uint32_t expected, int expected_origin)
{
    MsProperty prop;
    int origin;
    assert(MsThemeResolve(theme, cls, part, state, id, &prop, &origin));
    assert(prop.type == 204 && prop.data && prop.size == 4 && !prop.resource_id);
    assert(MsThemeReadU32(prop.data) == expected && origin == expected_origin);
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    FILE *file = fopen(argv[1], "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    size_t size = (size_t)ftell(file);
    rewind(file);
    void *bytes = malloc(size);
    assert(bytes && fread(bytes, 1, size, file) == size);
    fclose(file);

    MsTheme *primary = MsThemeOpen(bytes, size, NULL, NULL);
    MsTheme *other = MsThemeOpen(bytes, size, "OtherColor", "LargeSize");
    assert(primary && other);

    static const uint16_t panel[] = {'m','i','s','s',';',';','P','a','N','e','l',0};
    static const uint16_t app_panel[] = {'A','p','p',':',':','P','a','n','e','l',0};
    int cls = MsThemeClass(primary, panel);
    int app = MsThemeClass(primary, app_panel);
    assert(cls == 3 && app == 4);
    assert(MsThemePartDefined(primary, app, 1, 0));
    assert(!MsThemePartDefined(primary, app, 20, 0));

    /* Repeat to exercise both cached hits and cached misses. */
    for (unsigned i = 0; i < 2; ++i) {
        color(primary, cls, 1, 1, 3803, (uint32_t)strtoul(argv[2], NULL, 0), 0);
        color(other, cls, 1, 1, 3803, 0x776655, 0);
        color(primary, app, 1, 2, 3803, 0x445566, 0);
        color(primary, app, 1, 3, 3803, 0x222222, 1);
        color(primary, app, 5, 1, 3803, 0x111111, 2);
        color(primary, app, 5, 1, 3805, 0x102030, 3);
        int origin;
        assert(!MsThemeResolve(primary, app, 1, 1, 3800, NULL, &origin) && origin == 4);
    }

    MsProperty image;
    assert(MsThemeResolve(primary, app, 1, 1, 3001, &image, NULL));
    assert(image.type == 206 && image.resource_id == 100 && !image.data);
    MsResource asset;
    assert(MsThemeResource(primary, "IMAGE", image.resource_id, &asset));
    assert(asset.size == strlen("synthetic-image") && !memcmp(asset.data, "synthetic-image", asset.size));

    const uint8_t *string;
    uint16_t length;
    assert(MsThemeStringResource(primary, 1, &string, &length));
    assert(length == 4 && !memcmp(string, "T\0e\0s\0t\0", 8));
    assert(MsThemeStringResource(primary, 2, &string, &length));
    assert(string && length == 0);
    assert(!MsThemeStringResource(primary, 17, &string, &length));

    MsThemeClose(other);
    MsThemeClose(primary);
    free(bytes);
    return 0;
}
