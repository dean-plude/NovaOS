#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The descriptor must be retired with precisely one successful header. */
static inline bool vgpu_control_ack(bool exact_header, bool success,
                                    uint32_t expected_flags, uint64_t expected_fence,
                                    uint32_t flags, uint64_t fence, uint32_t ctx, uint8_t ring)
{
    return exact_header && success && flags == expected_flags && fence == expected_fence &&
           !ctx && !ring;
}

/* Each command returns only after its matching positive completion. */
static inline bool vgpu_scene_upload(void *context, bool (*command)(void *context, bool flush))
{
    return command(context, false) && command(context, true);
}
