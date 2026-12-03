#include "theme_model.h"

#if defined(_WIN32)
#include <windows.h>
static void *allocate(size_t bytes)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
}
static void release(void *memory)
{
    if (memory) HeapFree(GetProcessHeap(), 0, memory);
}
#else
#include <stdlib.h>
static void *allocate(size_t bytes) { return calloc(1, bytes); }
static void release(void *memory) { free(memory); }
#endif
#include <string.h>

enum {
    MAX_THEME_BYTES = 128 * 1024 * 1024,
    MAX_CLASSES = 4096,
    MAX_RECORDS = 1000000,
    MAX_ASSETS = 32768,
    MAX_VARIANT_NAME = 256,
    PROPERTY_HEADER_SIZE = 32,
    RT_STRING_ID = 6,
    TMT_ENUM = 200,
    TMT_STRING = 201,
    TMT_INT = 202,
    TMT_BOOL = 203,
    TMT_COLOR = 204,
    TMT_MARGINS = 205,
    TMT_FILENAME = 206,
    TMT_SIZE = 207,
    TMT_POSITION = 208,
    TMT_RECT = 209,
    TMT_FONT = 210,
    TMT_INTLIST = 211,
    TMT_DISKSTREAM = 213,
    TMT_STREAM = 214,
    PO_STATE = 0,
    PO_PART = 1,
    PO_CLASS = 2,
    PO_GLOBAL = 3,
    PO_NOTFOUND = 4,
    PROPERTY_CACHE_SIZE = 256
};

typedef struct {
    const uint8_t *base;
    uint32_t *offsets;
    uint32_t count;
} PropertyTable;

typedef struct {
    const uint8_t *name;
    uint16_t length;
    int base_class;
} ThemeClass;

typedef struct {
    MsResource *entries;
    uint32_t count, capacity;
} AssetTable;

typedef struct {
    int cls, part, state, prop, origin, found;
    MsProperty value;
} PropertyCacheEntry;

struct MsTheme {
    MsResourceFile pe;
    ThemeClass *classes;
    int class_count, globals;
    uint16_t size[MAX_VARIANT_NAME], color[MAX_VARIANT_NAME];
    PropertyTable variant, root;
    AssetTable image, stream;
    /* Shared readers never wait for the cache. Contention falls back to the
     * immutable index and the lock covers only copying an individual entry. */
    unsigned char cache_lock;
    PropertyCacheEntry cache[PROPERTY_CACHE_SIZE];
};

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0] | (uint16_t)p[1] << 8;
}

static uint16_t fold(uint16_t c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

static int zero_bytes(const uint8_t *p, const uint8_t *end)
{
    while (p < end) if (*p++) return 0;
    return 1;
}

static int utf16_valid(const uint8_t *bytes, uint32_t units)
{
    for (uint32_t i = 0; i < units; ++i) {
        uint16_t c = le16(bytes + i * 2);
        if (c >= 0xd800 && c <= 0xdbff) {
            if (++i == units) return 0;
            c = le16(bytes + i * 2);
            if (c < 0xdc00 || c > 0xdfff) return 0;
        } else if (c >= 0xdc00 && c <= 0xdfff) return 0;
    }
    return 1;
}

static int class_equals(const ThemeClass *entry, const uint16_t *name, size_t length)
{
    if (entry->length != length) return 0;
    for (size_t i = 0; i < length; ++i) {
        if (fold(le16(entry->name + i * 2)) != fold(name[i])) return 0;
    }
    return 1;
}

static int read_classes(MsTheme *theme, const MsResource *map)
{
    if (!map->size || map->size % 8) return 0;
    uint32_t capacity = map->size / 8;
    if (capacity > MAX_CLASSES) capacity = MAX_CLASSES;
    theme->classes = allocate(capacity * sizeof(*theme->classes));
    if (!theme->classes) return 0;

    for (uint32_t pos = 0; pos < map->size;) {
        uint32_t start = pos;
        while (pos < map->size && le16(map->data + pos)) pos += 2;
        uint32_t length = (pos - start) / 2;
        if (pos == map->size || length > UINT16_MAX || (uint32_t)theme->class_count >= capacity ||
            !utf16_valid(map->data + start, length))
            return 0;

        uint32_t next = (pos + 2 + 7) & ~UINT32_C(7);
        if (!zero_bytes(map->data + pos + 2, map->data + next)) return 0;
        theme->classes[theme->class_count++] =
            (ThemeClass){map->data + start, (uint16_t)length, -1};
        pos = next;
    }

    static const uint16_t globals[] = {'g','l','o','b','a','l','s',0};
    theme->globals = MsThemeClass(theme, globals);
    return 1;
}

static int read_bases(MsTheme *theme, const MsResource *map)
{
    if (map->size < 4 || map->size % 4) return 0;
    uint32_t count = MsThemeReadU32(map->data);
    if (count != map->size / 4 - 1 || count > (uint32_t)theme->class_count)
        return 0;

    /* The leading CMAP metadata entries are outside the base map. The map
     * covers the remaining classes and its indices are relative to that suffix. */
    int start = theme->class_count - (int)count;
    for (uint32_t i = 0; i < count; ++i) {
        int base = MsThemeReadI32(map->data + (i + 1) * 4);
        if (base < -1 || base >= (int)count) return 0;
        if (base >= 0) theme->classes[start + i].base_class = start + base;
    }

    for (int i = start; i < theme->class_count; ++i) {
        int slow = i, fast = i;
        while (fast >= 0 && theme->classes[fast].base_class >= 0) {
            slow = theme->classes[slow].base_class;
            fast = theme->classes[theme->classes[fast].base_class].base_class;
            if (slow == fast) return 0;
        }
    }
    return 1;
}

static int read_variant_name(const MsResource *map, uint32_t *offset,
                             uint16_t name[MAX_VARIANT_NAME])
{
    if (map->size - *offset < 4) return 0;
    uint32_t count = MsThemeReadU32(map->data + *offset);
    uint32_t start = *offset + 4;
    if (count < 2 || count > MAX_VARIANT_NAME || count > (map->size - start) / 2)
        return 0;

    uint32_t end = start + count * 2;
    uint32_t next = (end + 3) & ~UINT32_C(3);
    if (next > map->size || !zero_bytes(map->data + end, map->data + next) ||
        !utf16_valid(map->data + start, count - 1))
        return 0;

    for (uint32_t i = 0; i < count; ++i) {
        name[i] = le16(map->data + start + i * 2);
        if ((!name[i]) != (i == count - 1)) return 0;
    }
    *offset = next;
    return 1;
}

static int selector_matches(const uint16_t *name, const char *selector)
{
    if (!selector || !*selector) return 1;
    while (*name && *selector) {
        if (fold(*name++) != fold((uint8_t)*selector++)) return 0;
    }
    return !*name && !*selector;
}

typedef struct {
    uint16_t name[MAX_VARIANT_NAME];
    MsResource resource;
    int found;
} VariantLookup;

static int find_variant(const MsResource *resource, void *context)
{
    VariantLookup *lookup = context;
    if (!resource->name) return 1;
    const uint8_t *name = (const uint8_t *)resource->name;
    unsigned i = 0;
    for (; i < resource->name_len && lookup->name[i]; ++i) {
        if (fold(le16(name + i * 2)) != fold(lookup->name[i])) return 1;
    }
    if (i != resource->name_len || lookup->name[i]) return 1;
    lookup->resource = *resource;
    lookup->found = 1;
    return 0;
}

static MsThemeStatus select_variant(MsTheme *theme, const MsResource *map, const char *color,
                                    const char *size, MsResource *resource)
{
    uint32_t offset = 0;
    VariantLookup lookup = {0};
    while (offset < map->size) {
        uint16_t name[MAX_VARIANT_NAME], size_name[MAX_VARIANT_NAME], color_name[MAX_VARIANT_NAME];
        if (!read_variant_name(map, &offset, name) || !read_variant_name(map, &offset, size_name) ||
            !read_variant_name(map, &offset, color_name))
            return MST_BAD_VARIANT_MAP;
        if (lookup.found || !selector_matches(color_name, color) || !selector_matches(size_name, size))
            continue;

        memset(lookup.name, 0, sizeof(lookup.name));
        for (size_t i = 0; name[i]; ++i) lookup.name[i] = name[i];
        if (MsResourceFind(&theme->pe, "VARIANT", find_variant, &lookup, NULL) != MSR_OK || !lookup.found)
            return MST_BAD_VARIANT_MAP;

        for (size_t i = 0; size_name[i]; ++i) theme->size[i] = size_name[i];
        for (size_t i = 0; color_name[i]; ++i) theme->color[i] = color_name[i];
    }
    if (!lookup.found) return MST_VARIANT_NOT_FOUND;
    *resource = lookup.resource;
    return MST_OK;
}

static int read_assets(const MsResource *resource, void *context)
{
    AssetTable *table = context;
    if (resource->name || !resource->name_id) return 1;
    if (table->count && table->entries[table->count - 1].name_id == resource->name_id)
        return 1;    /* Ordered language entries put the neutral language first. */
    if (table->count == table->capacity) {
        table->count = MAX_ASSETS + 1;
        return 0;
    }
    table->entries[table->count++] = *resource;
    return 1;
}

static int count_assets(const MsResource *resource, void *context)
{
    (void)resource;
    (void)context;
    return 1;
}

static int index_assets(const MsResourceFile *pe, const char *type, AssetTable *out)
{
    size_t entries;
    MsResourceStatus status = MsResourceFind(pe, type, count_assets, NULL, &entries);
    if (status == MSR_NOT_FOUND) return 1;
    if (status != MSR_OK || entries > MAX_ASSETS) return 0;

    out->entries = allocate(entries * sizeof(*out->entries));
    if (!out->entries) return 0;
    out->capacity = (uint32_t)entries;
    return MsResourceFind(pe, type, read_assets, out, NULL) == MSR_OK &&
           out->count <= out->capacity;
}

static const MsResource *asset(const AssetTable *table, uint32_t id)
{
    uint32_t first = 0, end = table->count;
    while (first < end) {
        uint32_t mid = first + (end - first) / 2;
        if (table->entries[mid].name_id < id) first = mid + 1;
        else end = mid;
    }
    if (first < table->count && table->entries[first].name_id == id)
        return table->entries + first;
    return NULL;
}

static int payload_valid(const uint8_t *data, uint32_t size, uint32_t type)
{
    switch (type) {
    case TMT_ENUM: case TMT_INT: case TMT_BOOL: case TMT_COLOR:
        return size == 4;
    case TMT_MARGINS: case TMT_RECT:
        return size == 16;
    /* Earlier LuceOS theme packs serialized scalar TMT_SIZE values as a
     * 32-bit metric. Keep accepting that wire format while also supporting
     * the 8-byte SIZE structure used by current packs. The public metric API
     * continues to distinguish the two by the property's recorded length. */
    case TMT_SIZE:
        return size == 4 || size == 8;
    case TMT_POSITION:
        return size == 8;
    case TMT_FONT:
        return size == 92;
    case TMT_STRING: case TMT_FILENAME:
        return size >= 2 && !(size & 1) && !le16(data + size - 2) &&
               utf16_valid(data, size / 2 - 1);
    case TMT_INTLIST:
        return !size || (!(size & 3) && MsThemeReadU32(data) <= size / 4 - 1);
    default:
        return 1;    /* Unknown records have already passed framing validation. */
    }
}

static int compare_keys(const uint8_t *record, int cls, int part, int state, int prop)
{
    int fields[] = {cls, part, state, prop};
    unsigned offsets[] = {8, 12, 16, 0};
    for (unsigned i = 0; i < 4; ++i) {
        int value = MsThemeReadI32(record + offsets[i]);
        if (value != fields[i]) return value < fields[i] ? -1 : 1;
    }
    return 0;
}

static int compare_property_records(const uint8_t *a, const uint8_t *b)
{
    int a_cls = MsThemeReadI32(a + 8), b_cls = MsThemeReadI32(b + 8);
    int a_part = MsThemeReadI32(a + 12), b_part = MsThemeReadI32(b + 12);
    int a_state = MsThemeReadI32(a + 16), b_state = MsThemeReadI32(b + 16);
    int a_prop = MsThemeReadI32(a), b_prop = MsThemeReadI32(b);
    int a_fields[] = {a_cls, a_part, a_state, a_prop};
    int b_fields[] = {b_cls, b_part, b_state, b_prop};
    for (unsigned i = 0; i < 4; ++i) {
        if (a_fields[i] != b_fields[i]) return a_fields[i] < b_fields[i] ? -1 : 1;
    }
    return 0;
}

static int sort_property_offsets(PropertyTable *table)
{
    if (table->count < 2) return 1;
    uint32_t *scratch = allocate(table->count * sizeof(*scratch));
    if (!scratch) return 0;

    uint32_t *source = table->offsets, *destination = scratch;
    for (uint32_t width = 1; width < table->count; width *= 2) {
        for (uint32_t start = 0; start < table->count; start += width * 2) {
            uint32_t middle = start + width;
            uint32_t end = middle + width;
            if (middle > table->count) middle = table->count;
            if (end > table->count) end = table->count;
            uint32_t left = start, right = middle, out = start;
            while (left < middle && right < end) {
                const uint8_t *a = table->base + source[left];
                const uint8_t *b = table->base + source[right];
                destination[out++] = compare_property_records(a, b) <= 0
                                   ? source[left++] : source[right++];
            }
            while (left < middle) destination[out++] = source[left++];
            while (right < end) destination[out++] = source[right++];
        }
        uint32_t *swap = source;
        source = destination;
        destination = swap;
        if (width > table->count / 2) break;
    }
    if (source != table->offsets)
        memcpy(table->offsets, source, table->count * sizeof(*source));
    release(scratch);
    return 1;
}

static int read_properties(const MsTheme *theme, const MsResource *map, PropertyTable *out)
{
    uint32_t capacity = map->size / PROPERTY_HEADER_SIZE;
    if (!capacity || map->size % 8 || capacity > MAX_RECORDS) return 0;
    out->base = map->data;
    out->offsets = allocate(capacity * sizeof(*out->offsets));
    if (!out->offsets) return 0;

    uint32_t offset = 0;
    while (offset < map->size) {
        if (map->size - offset < PROPERTY_HEADER_SIZE) return 0;
        const uint8_t *record = map->data + offset;
        int prop = MsThemeReadI32(record);
        uint32_t type = MsThemeReadU32(record + 4);
        int cls = MsThemeReadI32(record + 8);
        int part = MsThemeReadI32(record + 12);
        int state = MsThemeReadI32(record + 16);
        uint32_t id = MsThemeReadU32(record + 20);
        uint32_t size = MsThemeReadU32(record + 28);
        uint32_t next = offset + PROPERTY_HEADER_SIZE;
        if (!prop || prop < -1 || !type || cls < 0 || cls >= theme->class_count || part < 0 || state < 0 ||
            size > MAX_THEME_BYTES)
            return 0;

        /* Some distributable styles retain property records for assets they
         * removed from the PE. Keep those records: MsThemeResource resolves
         * the reference lazily, so drawing can fall back when it is absent. */
        if (!id) {
            uint32_t padded = (size + 7) & ~UINT32_C(7);
            if (padded > map->size - next || !payload_valid(map->data + next, size, type))
                return 0;
            next += padded;
        }
        if (prop > 0) out->offsets[out->count++] = offset;
        offset = next;
    }
    return sort_property_offsets(out);
}

static int validate_resource(const MsResource *resource, void *context)
{
    (void)resource;
    (void)context;
    return 1;
}

static MsThemeStatus read_model(MsTheme *theme, const void *file, size_t length,
                                const char *color, const char *size)
{
    if (MsResourceOpen(&theme->pe, file, length) != MSR_OK ||
        MsResourceEnumerate(&theme->pe, validate_resource, NULL, NULL) != MSR_OK)
        return MST_BAD_PE;

    uint32_t version;
    if (MsResourceVersion(&theme->pe, &version) != MSR_OK || version != 4)
        return MST_UNSUPPORTED_FORMAT;

    MsResource map, variant;
    if (MsResourceFindNamed(&theme->pe, "CMAP", "CMAP", &map) != MSR_OK || !read_classes(theme, &map))
        return MST_BAD_CLASS_MAP;

    MsResourceStatus status = MsResourceFindNamed(&theme->pe, "BCMAP", "BCMAP", &map);
    if (status != MSR_NOT_FOUND && (status != MSR_OK || !read_bases(theme, &map)))
        return MST_BAD_BASE_MAP;

    if (MsResourceFindNamed(&theme->pe, "VMAP", "VMAP", &map) != MSR_OK)
        return MST_BAD_VARIANT_MAP;
    MsThemeStatus result = select_variant(theme, &map, color, size, &variant);
    if (result != MST_OK) return result;

    if (!index_assets(&theme->pe, "IMAGE", &theme->image) ||
        !index_assets(&theme->pe, "STREAM", &theme->stream))
        return MST_BAD_ASSET_TABLE;

    status = MsResourceFindNamed(&theme->pe, "RMAP", "RMAP", &map);
    if (status != MSR_NOT_FOUND && (status != MSR_OK || !read_properties(theme, &map, &theme->root)))
        return MST_BAD_PROPERTY_TABLE;

    return read_properties(theme, &variant, &theme->variant) ? MST_OK : MST_BAD_PROPERTY_TABLE;
}

MsTheme *MsThemeOpenEx(const void *file, size_t length, const char *color, const char *size,
                       MsThemeStatus *status)
{
    MsThemeStatus result = MST_BAD_PE;
    MsTheme *theme = NULL;
    if (file && length && length <= MAX_THEME_BYTES) {
        theme = allocate(sizeof(*theme));
        result = theme ? read_model(theme, file, length, color, size) : MST_OUT_OF_MEMORY;
    }
    if (status) *status = result;
    if (result == MST_OK) return theme;
    MsThemeClose(theme);
    return NULL;
}

MsTheme *MsThemeOpen(const void *file, size_t length, const char *color, const char *size)
{
    return MsThemeOpenEx(file, length, color, size, NULL);
}

void MsThemeClose(MsTheme *theme)
{
    if (!theme) return;
    release(theme->classes);
    release(theme->image.entries);
    release(theme->stream.entries);
    release(theme->variant.offsets);
    release(theme->root.offsets);
    release(theme);
}

int MsThemeClass(const MsTheme *theme, const uint16_t *class_list)
{
    if (!theme || !class_list) return -1;

    while (*class_list) {
        size_t length = 0;
        while (class_list[length] && class_list[length] != ';') ++length;
        if (length) {
            for (int i = 0; i < theme->class_count; ++i) {
                if (class_equals(&theme->classes[i], class_list, length)) return i;
            }
        }
        class_list += length;
        if (*class_list == ';') ++class_list;
    }
    return -1;
}

static const uint8_t *lower_bound(const PropertyTable *table, int cls, int part, int state, int prop)
{
    uint32_t first = 0, end = table->count;
    while (first < end) {
        uint32_t mid = first + (end - first) / 2;
        const uint8_t *record = table->base + table->offsets[mid];
        if (compare_keys(record, cls, part, state, prop) < 0) first = mid + 1;
        else end = mid;
    }
    return first < table->count ? table->base + table->offsets[first] : NULL;
}

static const uint8_t *find_property(const PropertyTable *table, int cls, int part, int state, int prop)
{
    const uint8_t *record = lower_bound(table, cls, part, state, prop);
    return record && !compare_keys(record, cls, part, state, prop) ? record : NULL;
}

static const uint8_t *find_inheritance(const MsTheme *theme, int cls, int part, int state, int prop)
{
    for (int i = cls; i >= 0; i = theme->classes[i].base_class) {
        const uint8_t *record = find_property(&theme->variant, i, part, state, prop);
        if (!record) record = find_property(&theme->root, i, part, state, prop);
        if (record) return record;
    }
    return NULL;
}

static PropertyCacheEntry resolve_property(const MsTheme *theme, int cls, int part, int state, int prop)
{
    PropertyCacheEntry result = {.cls = cls, .part = part, .state = state, .prop = prop,
                                 .origin = PO_NOTFOUND};
    const uint8_t *record = NULL;
    if (state) {
        record = find_inheritance(theme, cls, part, state, prop);
        if (record) result.origin = PO_STATE;
    }
    if (!record && part) {
        record = find_inheritance(theme, cls, part, 0, prop);
        if (record) result.origin = PO_PART;
    }
    if (!record) {
        record = find_inheritance(theme, cls, 0, 0, prop);
        if (record) result.origin = cls == theme->globals ? PO_GLOBAL : PO_CLASS;
    }
    if (!record && theme->globals >= 0 && cls != theme->globals) {
        record = find_inheritance(theme, theme->globals, 0, 0, prop);
        if (record) result.origin = PO_GLOBAL;
    }
    if (record) {
        result.found = 1;
        result.value.type = MsThemeReadU32(record + 4);
        result.value.resource_id = MsThemeReadU32(record + 20);
        result.value.size = MsThemeReadU32(record + 28);
        result.value.data = result.value.resource_id ? NULL : record + PROPERTY_HEADER_SIZE;
    }
    return result;
}

int MsThemeResolve(const MsTheme *theme, int cls, int part, int state, int prop,
                   MsProperty *property, int *origin)
{
    if (origin) *origin = PO_NOTFOUND;
    if (!theme || cls < 0 || cls >= theme->class_count || part < 0 || state < 0 || prop <= 0)
        return 0;

    MsTheme *mutable = (MsTheme *)theme;
    uint32_t index = ((uint32_t)cls * 2654435761u ^ (uint32_t)part * 805459861u ^
                      (uint32_t)state * 1610612741u ^ (uint32_t)prop) % PROPERTY_CACHE_SIZE;
    PropertyCacheEntry entry = {0};
    if (!__atomic_test_and_set(&mutable->cache_lock, __ATOMIC_ACQUIRE)) {
        entry = mutable->cache[index];
        __atomic_clear(&mutable->cache_lock, __ATOMIC_RELEASE);
    }
    if (entry.cls != cls || entry.part != part || entry.state != state || entry.prop != prop) {
        entry = resolve_property(theme, cls, part, state, prop);
        if (!__atomic_test_and_set(&mutable->cache_lock, __ATOMIC_ACQUIRE)) {
            mutable->cache[index] = entry;
            __atomic_clear(&mutable->cache_lock, __ATOMIC_RELEASE);
        }
    }
    if (origin) *origin = entry.origin;
    if (entry.found && property) *property = entry.value;
    return entry.found;
}

int MsThemePartDefined(const MsTheme *theme, int cls, int part, int state)
{
    (void)state; /* The public Win32 query reserves the state parameter. */
    if (!theme || cls < 0 || cls >= theme->class_count || part < 0) return 0;

    for (int i = cls; i >= 0; i = theme->classes[i].base_class) {
        const uint8_t *record = lower_bound(&theme->variant, i, part, 0, 0);
        if (record && MsThemeReadI32(record + 8) == i && MsThemeReadI32(record + 12) == part)
            return 1;
        record = lower_bound(&theme->root, i, part, 0, 0);
        if (record && MsThemeReadI32(record + 8) == i && MsThemeReadI32(record + 12) == part)
            return 1;
    }
    return 0;
}

int MsThemeResource(const MsTheme *theme, const char *type, uint32_t id, MsResource *resource)
{
    if (!theme || !type || !resource || !id) return 0;

    const AssetTable *table = NULL;
    if (!strcmp(type, "IMAGE")) table = &theme->image;
    if (!strcmp(type, "STREAM")) table = &theme->stream;
    if (!table) return MsResourceFindId(&theme->pe, type, 0, id, resource) == MSR_OK;

    const MsResource *entry = asset(table, id);
    if (!entry) return 0;
    *resource = *entry;
    return 1;
}

int MsThemeStringResource(const MsTheme *theme, uint32_t id, const uint8_t **bytes, uint16_t *length)
{
    if (!theme || !bytes || !length || id > UINT16_MAX) return 0;
    MsResource strings;
    if (MsResourceFindId(&theme->pe, NULL, RT_STRING_ID, id / 16 + 1, &strings) != MSR_OK)
        return 0;
    uint32_t offset = 0;
    for (unsigned i = 0; i < 16; ++i) {
        if (strings.size - offset < 2) return 0;
        uint16_t units = le16(strings.data + offset);
        offset += 2;
        if ((uint32_t)units * 2 > strings.size - offset) return 0;
        if (i == id % 16) {
            /* A zero-length STRINGTABLE entry is a present empty string. */
            if (units && !utf16_valid(strings.data + offset, units)) return 0;
            *bytes = strings.data + offset;
            *length = units;
            return 1;
        }
        offset += (uint32_t)units * 2;
    }
    return 0;
}

const uint16_t *MsThemeColorVariant(const MsTheme *theme) { return theme ? theme->color : NULL; }
const uint16_t *MsThemeSizeVariant(const MsTheme *theme) { return theme ? theme->size : NULL; }

size_t MsThemeClassCount(const MsTheme *theme) { return theme ? (size_t)theme->class_count : 0; }

const uint8_t *MsThemeClassName(const MsTheme *theme, int cls, uint16_t *length, int *base)
{
    if (!theme || cls < 0 || cls >= theme->class_count) return NULL;
    const ThemeClass *entry = &theme->classes[cls];
    if (length) *length = entry->length;
    if (base) *base = entry->base_class;
    return entry->name;
}

int MsThemeVisit(const MsTheme *theme, MsThemeVisitor visit, void *context)
{
    if (!theme || !visit) return 0;
    const PropertyTable *tables[] = {&theme->root, &theme->variant};
    for (unsigned i = 0; i < 2; ++i) {
        const PropertyTable *table = tables[i];
        for (uint32_t j = 0; j < table->count; ++j) {
            const uint8_t *record = table->base + table->offsets[j];
            uint32_t id = MsThemeReadU32(record + 20);
            MsProperty property = {MsThemeReadU32(record + 4), id, MsThemeReadU32(record + 28),
                                   id ? NULL : record + PROPERTY_HEADER_SIZE};
            if (!visit(i == 0, MsThemeReadI32(record + 8), MsThemeReadI32(record + 12),
                       MsThemeReadI32(record + 16), MsThemeReadI32(record), &property, context))
                return 0;
        }
    }
    return 1;
}
