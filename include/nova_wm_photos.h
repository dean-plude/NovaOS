/* Bounded Photos client metadata. Assets contain straight-alpha device ARGB. */
#pragma once

#include "nova_wm_icon.h"

#define NOVA_WM_PHOTOS_TEXT_CAP 256u
#define NOVA_WM_PHOTOS_MAX_IMAGES 24u
#define NOVA_WM_PHOTOS_MAX_TILES 96u
#define NOVA_WM_PHOTOS_MAX_SOURCE_SIDE 4096u
#define NOVA_WM_PHOTOS_SLICE_MAX (64u * 1024u)
#define NOVA_WM_PHOTOS_MAX_SOURCE_BYTES (16u * 1024u * 1024u)
#define NOVA_WM_PHOTOS_THUMB_SIDE 72u

#define NOVA_WM_PHOTOS_BYTE_OFFSET_BITS 24u

_Static_assert(NOVA_WM_PHOTOS_MAX_SOURCE_BYTES == (1u << NOVA_WM_PHOTOS_BYTE_OFFSET_BITS),
               "WM Photos asset offset capacity");
_Static_assert(NOVA_WM_PHOTOS_MAX_TILES <= 256u, "WM Photos asset slot capacity");
_Static_assert(NOVA_WM_PHOTOS_SLICE_MAX <= NOVA_WM_PHOTOS_MAX_SOURCE_BYTES, "WM Photos slice capacity");

/* Positive native window ID, 8-bit asset slot, 24-bit byte offset. */
static inline uint64_t NovaWmPhotosAssetOffset(uint32_t window, uint32_t slot, uint32_t offset)
{
    return ((uint64_t)window << 32) | (slot << NOVA_WM_PHOTOS_BYTE_OFFSET_BITS) | offset;
}

static inline uint32_t NovaWmPhotosAssetSlot(uint64_t offset)
{
    return (uint32_t)offset >> NOVA_WM_PHOTOS_BYTE_OFFSET_BITS;
}

static inline uint32_t NovaWmPhotosAssetByteOffset(uint64_t offset)
{
    return (uint32_t)offset & (NOVA_WM_PHOTOS_MAX_SOURCE_BYTES - 1);
}

enum {
    NOVA_WM_PHOTOS_GALLERY = 1,
    NOVA_WM_PHOTOS_FILE = 2,
};

typedef struct {
    uint32_t width, height;   /* both zero when the image could not be decoded */
    char dimensions[24], depth[24];
} NovaWmPhotosImage;

typedef struct {
    NovaWmIconPaint icon;
    char name[NOVA_WM_PHOTOS_TEXT_CAP];
} NovaWmPhotosTile;

typedef struct {
    uint64_t generation;
    uint32_t width, height, scale, mode;
    char title[NOVA_WM_PHOTOS_TEXT_CAP];   /* gallery path or open filename */
    union {
        struct {
            uint32_t tiles, empty;       /* empty describes the entire folder */
            NovaWmPhotosTile tile[NOVA_WM_PHOTOS_MAX_TILES];
        } gallery;
        struct {
            uint32_t images, selected;
            char info[48];
            NovaWmPhotosImage image[NOVA_WM_PHOTOS_MAX_IMAGES];
        } file;
    };
} NovaWmPhotosPaint;

_Static_assert(sizeof(NovaWmPhotosImage) == 56, "WM Photos image ABI");
_Static_assert(sizeof(NovaWmPhotosTile) == 272, "WM Photos tile ABI");
_Static_assert(offsetof(NovaWmPhotosPaint, gallery) == 280, "WM Photos mode ABI");
_Static_assert(sizeof(NovaWmPhotosPaint) == 26400, "WM Photos paint ABI");
