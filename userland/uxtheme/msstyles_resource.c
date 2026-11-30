#include "msstyles_resource.h"
#include <string.h>

enum {
    PE_SECTION_SIZE = 40,
    RESOURCE_HEADER_SIZE = 16,
    RESOURCE_ENTRY_SIZE = 8,
    MAX_RESOURCE_ENTRIES = 65536,
    MAX_RESOURCE_NAME = 1024
};
#define RESOURCE_FLAG UINT32_C(0x80000000)

static uint16_t u16(const uint8_t *p)
{
    return (uint16_t)p[0] | (uint16_t)p[1] << 8;
}

static uint32_t u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int range(size_t size, uint32_t offset, uint32_t length)
{
    return offset <= size && length <= size - offset;
}

static int add(uint32_t a, uint32_t b, uint32_t *out)
{
    if (b > UINT32_MAX - a) return 0;
    *out = a + b;
    return 1;
}

static int rva_file(const MsResourceFile *f, uint32_t rva, uint32_t length, uint32_t *offset)
{
    const uint8_t *section = f->file + f->section_offset;
    for (unsigned i = 0; i < f->section_count; ++i, section += PE_SECTION_SIZE) {
        uint32_t vsize = u32(section + 8);
        uint32_t address = u32(section + 12);
        uint32_t raw_size = u32(section + 16);
        uint32_t raw_offset = u32(section + 20);
        uint32_t span = vsize > raw_size ? vsize : raw_size;
        if (rva < address || rva - address >= span) continue;

        uint32_t delta = rva - address;
        return delta <= raw_size && length <= raw_size - delta &&
               add(raw_offset, delta, offset) && range(f->file_size, *offset, length);
    }
    return 0;
}

MsResourceStatus MsResourceOpen(MsResourceFile *f, const void *data, size_t size)
{
    if (!f || !data || size > UINT32_MAX) return MSR_BAD_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->file = data;
    f->file_size = size;

    const uint8_t *bytes = data;
    if (size < 64 || bytes[0] != 'M' || bytes[1] != 'Z') return MSR_BAD_DOS_HEADER;

    uint32_t pe = u32(bytes + 0x3c);
    if (!range(size, pe, 24) || u32(bytes + pe) != 0x00004550) return MSR_BAD_PE_HEADER;

    f->section_count = u16(bytes + pe + 6);
    f->optional_size = u16(bytes + pe + 20);
    uint32_t optional = pe + 24;
    if (!range(size, optional, f->optional_size) || f->optional_size < 96)
        return MSR_BAD_OPTIONAL_HEADER;

    uint16_t magic = u16(bytes + optional);
    f->pe64 = magic == 0x20b;
    uint32_t entries = f->pe64 ? 112 : 96;
    if ((magic != 0x10b && magic != 0x20b) || f->optional_size < entries + 24 ||
        u32(bytes + optional + entries - 4) < 3)
        return MSR_BAD_OPTIONAL_HEADER;

    f->resource_rva = u32(bytes + optional + entries + 16);
    f->resource_size = u32(bytes + optional + entries + 20);
    if (!f->resource_rva || f->resource_size < RESOURCE_HEADER_SIZE) return MSR_NO_RESOURCES;

    f->section_offset = optional + f->optional_size;
    if (!f->section_count || !range(size, f->section_offset, (uint32_t)f->section_count * PE_SECTION_SIZE))
        return MSR_BAD_SECTION_TABLE;
    if (!rva_file(f, f->resource_rva, f->resource_size, &f->resource_offset))
        return MSR_RANGE_ERROR;
    return MSR_OK;
}

typedef struct {
    const uint8_t *entries;
    uint32_t named, count;
} ResourceNode;

static int node(const MsResourceFile *f, uint32_t offset, ResourceNode *out, uint32_t *budget)
{
    if ((offset & 3) || !range(f->resource_size, offset, RESOURCE_HEADER_SIZE)) return 0;
    const uint8_t *header = f->file + f->resource_offset + offset;
    out->named = u16(header + 12);
    out->count = out->named + u16(header + 14);
    out->entries = header + RESOURCE_HEADER_SIZE;
    if (out->count > *budget || !range(f->resource_size, offset + RESOURCE_HEADER_SIZE,
                                      out->count * RESOURCE_ENTRY_SIZE))
        return 0;

    *budget -= out->count;
    return 1;
}

static int leaf(const MsResourceFile *f, uint32_t offset, MsResource *resource)
{
    if ((offset & 3) || !range(f->resource_size, offset, RESOURCE_HEADER_SIZE)) return 0;
    const uint8_t *p = f->file + f->resource_offset + offset;
    uint32_t data;
    resource->size = u32(p + 4);
    resource->codepage = u32(p + 8);
    if (!rva_file(f, u32(p), resource->size, &data)) return 0;
    resource->data = f->file + data;
    return 1;
}

static int valid_name(const uint8_t *bytes, uint16_t count)
{
    for (unsigned i = 0; i < count; ++i) {
        uint16_t code = u16(bytes + i * 2);
        if (!code) return 0;
        if (code >= 0xd800 && code <= 0xdbff) {
            if (++i == count) return 0;
            code = u16(bytes + i * 2);
            if (code < 0xdc00 || code > 0xdfff) return 0;
        } else if (code >= 0xdc00 && code <= 0xdfff) {
            return 0;
        }
    }
    return 1;
}

static int key(const MsResourceFile *f, uint32_t value, uint32_t *id,
               const uint16_t **name, uint16_t *length)
{
    *id = 0;
    *length = 0;
    *name = NULL;
    if (!(value & RESOURCE_FLAG)) {
        if (value > UINT16_MAX) return 0;
        *id = value;
        return 1;
    }

    uint32_t relative = value & ~RESOURCE_FLAG;
    if ((relative & 1) || !range(f->resource_size, relative, 2)) return 0;
    const uint8_t *string = f->file + f->resource_offset + relative;
    uint16_t units = u16(string);
    if (!units || units > MAX_RESOURCE_NAME ||
        !range(f->resource_size, relative + 2, (uint32_t)units * 2) ||
        !valid_name(string + 2, units))
        return 0;
    *name = (const uint16_t *)(const void *)(string + 2);
    *length = units;
    return 1;
}

static uint16_t fold(uint16_t c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

static int read_entry(const MsResourceFile *f, const ResourceNode *node, uint32_t i,
                      uint32_t *id, const uint16_t **name, uint16_t *length)
{
    uint32_t value = u32(node->entries + i * RESOURCE_ENTRY_SIZE);
    if (!!(value & RESOURCE_FLAG) != (i < node->named) || !key(f, value, id, name, length))
        return 0;

    if (!i || i == node->named) return 1;
    uint32_t previous = u32(node->entries + (i - 1) * RESOURCE_ENTRY_SIZE);

    /* Sorted identifiers are unique within each named or numeric group. */
    if (i > node->named) return value > previous;

    const uint16_t *old_name;
    uint16_t old_length;
    uint32_t old_id;
    if (!key(f, previous, &old_id, &old_name, &old_length) || !old_name) return 0;
    const uint8_t *a = (const uint8_t *)old_name;
    const uint8_t *b = (const uint8_t *)*name;
    for (unsigned j = 0; j < old_length && j < *length; ++j) {
        uint16_t x = fold(u16(a + j * 2)), y = fold(u16(b + j * 2));
        if (x != y) return x < y || x > 0x7f || y > 0x7f;
    }
    return old_length < *length;
}

MsResourceStatus MsResourceEnumerate(const MsResourceFile *f, MsResourceVisitor visit,
                                     void *context, size_t *count)
{
    if (count) *count = 0;
    if (!f || !f->file || !visit) return MSR_BAD_ARGUMENT;

    uint32_t budget = MAX_RESOURCE_ENTRIES;
    ResourceNode root;
    if (!node(f, 0, &root, &budget)) return MSR_BAD_RESOURCE_TREE;

    size_t found = 0;
    for (uint32_t i = 0; i < root.count; ++i) {
        MsResource type = {0};
        ResourceNode names;
        uint32_t names_offset = u32(root.entries + 4 + i * RESOURCE_ENTRY_SIZE);
        if (!read_entry(f, &root, i, &type.type_id, &type.type_name, &type.type_name_len) ||
            names_offset <= RESOURCE_FLAG || !node(f, names_offset & ~RESOURCE_FLAG, &names, &budget))
            return MSR_BAD_RESOURCE_TREE;

        for (uint32_t j = 0; j < names.count; ++j) {
            MsResource resource = type;
            ResourceNode languages;
            uint32_t lang_offset = u32(names.entries + 4 + j * RESOURCE_ENTRY_SIZE);
            if (!read_entry(f, &names, j, &resource.name_id, &resource.name, &resource.name_len) ||
                lang_offset <= RESOURCE_FLAG || lang_offset == names_offset ||
                !node(f, lang_offset & ~RESOURCE_FLAG, &languages, &budget) || languages.named)
                return MSR_BAD_RESOURCE_TREE;

            for (uint32_t k = 0; k < languages.count; ++k) {
                uint32_t data_offset = u32(languages.entries + 4 + k * RESOURCE_ENTRY_SIZE);
                const uint16_t *unused_name;
                uint16_t unused_length;
                if (!read_entry(f, &languages, k, &resource.language_id, &unused_name, &unused_length) ||
                    (data_offset & RESOURCE_FLAG) || !leaf(f, data_offset, &resource))
                    return MSR_BAD_RESOURCE_TREE;

                ++found;
                if (!visit(&resource, context)) {
                    if (count) *count = found;
                    return MSR_OK;
                }
            }
        }
    }
    if (count) *count = found;
    return MSR_OK;
}

int MsResourceNameEquals(const uint16_t *name, uint16_t length, const char *ascii)
{
    if (!name || !ascii || strlen(ascii) != length) return 0;
    const uint8_t *bytes = (const uint8_t *)name;
    for (uint16_t i = 0; i < length; ++i) {
        if (fold(u16(bytes + (size_t)i * 2)) != fold((uint8_t)ascii[i])) return 0;
    }
    return 1;
}

typedef struct {
    const char *type;
    MsResourceVisitor visit;
    void *context;
    size_t count;
} Find;

static int match(const MsResource *resource, void *context)
{
    Find *find = context;
    if (!MsResourceNameEquals(resource->type_name, resource->type_name_len, find->type))
        return 1;
    ++find->count;
    return find->visit(resource, find->context);
}

MsResourceStatus MsResourceFind(const MsResourceFile *f, const char *type, MsResourceVisitor visit,
                                void *context, size_t *count)
{
    if (!type || !visit) return MSR_BAD_ARGUMENT;

    Find find = {type, visit, context, 0};
    MsResourceStatus status = MsResourceEnumerate(f, match, &find, NULL);
    if (count) *count = find.count;
    return status ? status : find.count ? MSR_OK : MSR_NOT_FOUND;
}

static int version_cb(const MsResource *resource, void *context)
{
    uint32_t *version = context;
    if (resource->size == 2) *version = u16(resource->data);
    if (resource->size == 4) *version = u32(resource->data);
    return 0;
}

MsResourceStatus MsResourceVersion(const MsResourceFile *f, uint32_t *version)
{
    if (!version) return MSR_BAD_ARGUMENT;
    *version = 0;
    return MsResourceFind(f, "PACKTHEM_VERSION", version_cb, version, NULL);
}

typedef struct {
    const char *type, *name;
    uint32_t type_id, name_id;
    MsResource *out;
    int found;
} ResourceQuery;

static int named_match(const MsResource *resource, void *context)
{
    ResourceQuery *query = context;
    int type = query->type ?
        MsResourceNameEquals(resource->type_name, resource->type_name_len, query->type) :
        !resource->type_name && resource->type_id == query->type_id;
    int name = query->name ?
        MsResourceNameEquals(resource->name, resource->name_len, query->name) :
        !resource->name && resource->name_id == query->name_id;
    if (!type || !name) return 1;

    *query->out = *resource;
    query->found = 1;
    return 0;
}

static MsResourceStatus find_resource(const MsResourceFile *f, ResourceQuery *query)
{
    MsResourceStatus status = MsResourceEnumerate(f, named_match, query, NULL);
    return status ? status : query->found ? MSR_OK : MSR_NOT_FOUND;
}

MsResourceStatus MsResourceFindNamed(const MsResourceFile *f, const char *type, const char *name,
                                     MsResource *out)
{
    if (!type || !name || !out) return MSR_BAD_ARGUMENT;
    ResourceQuery query = {.type = type, .name = name, .out = out};
    return find_resource(f, &query);
}

MsResourceStatus MsResourceFindId(const MsResourceFile *f, const char *type, uint32_t type_id,
                                  uint32_t name_id, MsResource *out)
{
    if (!out) return MSR_BAD_ARGUMENT;
    ResourceQuery query = {.type = type, .type_id = type_id, .name_id = name_id, .out = out};
    return find_resource(f, &query);
}
