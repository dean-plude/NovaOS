#pragma once
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MSR_OK = 0, MSR_BAD_ARGUMENT, MSR_BAD_DOS_HEADER, MSR_BAD_PE_HEADER,
    MSR_BAD_OPTIONAL_HEADER, MSR_BAD_SECTION_TABLE, MSR_NO_RESOURCES,
    MSR_BAD_RESOURCE_TREE, MSR_RANGE_ERROR, MSR_UNSUPPORTED_FORMAT,
    MSR_NOT_FOUND, MSR_BUFFER_TOO_SMALL
} MsResourceStatus;

typedef struct {
    const uint8_t *file;
    size_t file_size;
    uint32_t resource_rva, resource_size, resource_offset;
    uint32_t section_offset;
    uint16_t section_count, optional_size;
    uint8_t pe64;
} MsResourceFile;

typedef struct {
    uint32_t type_id, name_id, language_id;
    const uint16_t *type_name, *name;
    uint16_t type_name_len, name_len;
    const uint8_t *data;
    uint32_t size, codepage;
} MsResource;

typedef int (*MsResourceVisitor)(const MsResource *, void *context);
MsResourceStatus MsResourceOpen(MsResourceFile *, const void *, size_t);
MsResourceStatus MsResourceEnumerate(const MsResourceFile *, MsResourceVisitor, void *, size_t *count);
MsResourceStatus MsResourceFind(const MsResourceFile *, const char *type, MsResourceVisitor, void *, size_t *count);
MsResourceStatus MsResourceFindNamed(const MsResourceFile *, const char *type, const char *name, MsResource *);
int MsResourceNameEquals(const uint16_t *name, uint16_t length, const char *ascii);
MsResourceStatus MsResourceVersion(const MsResourceFile *, uint32_t *version);
/* A NULL type selects a numeric PE resource type. */
MsResourceStatus MsResourceFindId(const MsResourceFile *, const char *type, uint32_t type_id,
                                  uint32_t name_id, MsResource *);
