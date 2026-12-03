#pragma once

#include "msstyles_resource.h"

typedef struct MsTheme MsTheme;

typedef enum {
    MST_OK, MST_OUT_OF_MEMORY, MST_BAD_PE, MST_UNSUPPORTED_FORMAT,
    MST_BAD_CLASS_MAP, MST_BAD_BASE_MAP, MST_BAD_VARIANT_MAP,
    MST_VARIANT_NOT_FOUND, MST_BAD_ASSET_TABLE, MST_BAD_PROPERTY_TABLE
} MsThemeStatus;

typedef struct {
    uint32_t type, resource_id, size;
    const uint8_t *data;
} MsProperty;

/* The caller keeps the file bytes alive until MsThemeClose. NULL selectors
 * select the first compatible tuple. Public indices are local to the model. */
MsTheme *MsThemeOpen(const void *file, size_t length, const char *color, const char *size);
MsTheme *MsThemeOpenEx(const void *file, size_t length, const char *color, const char *size,
                       MsThemeStatus *status);
void MsThemeClose(MsTheme *theme);
int MsThemeClass(const MsTheme *theme, const uint16_t *class_list);
int MsThemeResolve(const MsTheme *theme, int cls, int part, int state, int prop,
                   MsProperty *property, int *origin);
int MsThemePartDefined(const MsTheme *theme, int cls, int part, int state);
int MsThemeResource(const MsTheme *theme, const char *type, uint32_t id, MsResource *resource);
const uint16_t *MsThemeColorVariant(const MsTheme *theme);
const uint16_t *MsThemeSizeVariant(const MsTheme *theme);

/* The resource returns little-endian UTF-16 bytes and no terminator. */
int MsThemeStringResource(const MsTheme *theme, uint32_t id, const uint8_t **bytes, uint16_t *length);
size_t MsThemeClassCount(const MsTheme *theme);
const uint8_t *MsThemeClassName(const MsTheme *theme, int cls, uint16_t *length, int *base);
typedef int (*MsThemeVisitor)(int root, int cls, int part, int state, int prop,
                              const MsProperty *, void *context);
int MsThemeVisit(const MsTheme *theme, MsThemeVisitor visit, void *context);

static inline uint32_t MsThemeReadU32(const void *data)
{
    const uint8_t *bytes = data;
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static inline int32_t MsThemeReadI32(const void *data)
{
    return (int32_t)MsThemeReadU32(data);
}
