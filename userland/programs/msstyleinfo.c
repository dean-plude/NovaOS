/* Resource-only inspection of a modern visual style, on the host or in the guest. */
#include "theme_model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_FILE_SIZE = 128 * 1024 * 1024 };

typedef struct {
    int verbose;
    size_t records[2], resources;
} Inventory;

static void utf8(unsigned code)
{
    if (code < 0x80) {
        putchar(code);
    } else if (code < 0x800) {
        putchar(0xc0 | (code >> 6));
        putchar(0x80 | (code & 63));
    } else if (code < 0x10000) {
        putchar(0xe0 | (code >> 12));
        putchar(0x80 | ((code >> 6) & 63));
        putchar(0x80 | (code & 63));
    } else {
        putchar(0xf0 | (code >> 18));
        putchar(0x80 | ((code >> 12) & 63));
        putchar(0x80 | ((code >> 6) & 63));
        putchar(0x80 | (code & 63));
    }
}

static unsigned unit(const uint8_t *bytes)
{
    return (unsigned)bytes[0] | (unsigned)bytes[1] << 8;
}

static void utf16(const uint8_t *bytes, uint16_t length)
{
    for (unsigned i = 0; i < length; ++i) {
        unsigned code = unit(bytes + i * 2);
        if (code >= 0xd800 && code <= 0xdbff && i + 1 < length) {
            unsigned next = unit(bytes + (i + 1) * 2);
            if (next >= 0xdc00 && next <= 0xdfff) {
                code = 0x10000 + ((code - 0xd800) << 10) + next - 0xdc00;
                ++i;
            }
        }
        if (code < 0x20 || code == 0x7f || (code >= 0xd800 && code <= 0xdfff))
            printf("\\u%04x", code);
        else
            utf8(code);
    }
}

static void name(uint32_t id, const uint16_t *text, uint16_t length)
{
    if (text) utf16((const uint8_t *)text, length);
    else printf("#%u", (unsigned)id);
}

static int resource_cb(const MsResource *resource, void *context)
{
    Inventory *inventory = context;
    ++inventory->resources;
    if (inventory->verbose) {
        printf("resource ");
        name(resource->type_id, resource->type_name, resource->type_name_len);
        putchar('/');
        name(resource->name_id, resource->name, resource->name_len);
        printf(" lang=%u bytes=%u\n", (unsigned)resource->language_id, (unsigned)resource->size);
    }
    return 1;
}

static int property_cb(int root, int cls, int part, int state, int prop,
                       const MsProperty *property, void *context)
{
    Inventory *inventory = context;
    ++inventory->records[!root];
    if (inventory->verbose) {
        printf("%s class=%d part=%d state=%d prop=%d type=%u size=%u",
               root ? "root" : "variant", cls, part, state, prop,
               (unsigned)property->type, (unsigned)property->size);
        if (property->resource_id) {
            printf(" resource=%u", (unsigned)property->resource_id);
        } else if (property->size && property->size <= 16) {
            printf(" data=");
            for (unsigned i = 0; i < property->size; ++i) printf("%02x", property->data[i]);
        }
        putchar('\n');
    }
    return 1;
}

static int inspect(const uint8_t *bytes, size_t length, int verbose,
                   const char *color, const char *size)
{
    MsThemeStatus status;
    MsTheme *theme = MsThemeOpenEx(bytes, length, color, size, &status);
    if (!theme) {
        static const char *const errors[] = {
            "ok", "out of memory", "invalid PE resource data", "unsupported PACKTHEM_VERSION",
            "invalid CMAP", "invalid BCMAP", "invalid VMAP", "variant not found",
            "invalid asset table", "invalid property records or asset reference"
        };
        fprintf(stderr, "msstyleinfo: %s\n", errors[status]);
        return 2;
    }

    MsResourceFile pe;
    if (MsResourceOpen(&pe, bytes, length) != MSR_OK) {
        MsThemeClose(theme);
        return 2;
    }

    Inventory inventory = {.verbose = verbose};
    MsResourceEnumerate(&pe, resource_cb, &inventory, NULL);
    if (verbose) {
        for (size_t i = 0; i < MsThemeClassCount(theme); ++i) {
            uint16_t units;
            int base;
            const uint8_t *class_name = MsThemeClassName(theme, (int)i, &units, &base);
            printf("class %u base=%d ", (unsigned)i, base);
            utf16(class_name, units);
            putchar('\n');
        }
    }
    MsThemeVisit(theme, property_cb, &inventory);

    printf("PE%s PACKTHEM_VERSION=4 size=", pe.pe64 ? "32+" : "32");
    const uint16_t *variant = MsThemeSizeVariant(theme);
    for (; *variant; ++variant) utf8(*variant);
    printf(" color=");
    variant = MsThemeColorVariant(theme);
    for (; *variant; ++variant) utf8(*variant);
    printf("\nresources=%u classes=%u rmap=%u variant=%u\n", (unsigned)inventory.resources,
           (unsigned)MsThemeClassCount(theme), (unsigned)inventory.records[0],
           (unsigned)inventory.records[1]);

    MsThemeClose(theme);
    return 0;
}

int main(int argc, char **argv)
{
    int arg = 1;
    int verbose = argc > 1 && !strcmp(argv[1], "-v");
    if (verbose) ++arg;
    if (argc < arg + 1 || argc > arg + 3) {
        fprintf(stderr, "usage: msstyleinfo [-v] file.msstyles [color [size]]\n");
        return 1;
    }

    const char *path = argv[arg++];
    const char *color = arg < argc ? argv[arg++] : NULL;
    const char *size = arg < argc ? argv[arg] : NULL;
    FILE *file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "msstyleinfo: cannot open %s\n", path);
        return 1;
    }

    long length = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
    if (length <= 0 || length > MAX_FILE_SIZE || fseek(file, 0, SEEK_SET)) {
        fclose(file);
        fprintf(stderr, "msstyleinfo: invalid file size\n");
        return 1;
    }

    uint8_t *bytes = malloc((size_t)length);
    int read = bytes && fread(bytes, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (!read) {
        free(bytes);
        fprintf(stderr, "msstyleinfo: cannot read %s\n", path);
        return 1;
    }

    int result = inspect(bytes, (size_t)length, verbose, color, size);
    free(bytes);
    return result;
}
