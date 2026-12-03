/* Terminal viewport painting shared by the native app and compositor. */
#pragma once

#include "../gdi/gdi.h"
#include "../../include/nova_wm_terminal.h"

typedef struct {
    UINT8 *buffer;
    size_t capacity, used;
    uint32_t count;
    bool failed;
} TerminalPaintWriter;

bool TerminalBeginPaint(TerminalPaintWriter *writer, void *buffer, size_t capacity);
void TerminalWritePaintOp(TerminalPaintWriter *writer, const NovaWmTerminalOp *op, const char *text);
bool TerminalEndPaint(TerminalPaintWriter *writer, uint64_t generation, GdiRect client,
                      uint32_t scale, size_t *written);

/* Draw a trusted native operation in the renderer's current clip. */
void TerminalDrawPaintOp(GdiRect client, const NovaWmTerminalOp *op, const char *text);

/* Validate the entire private packet, then paint inside client and the
 * current damage clip. The packet is immutable for the duration of the call. */
bool TerminalPaintSnapshot(const void *buffer, size_t bytes, uint64_t generation, GdiRect client);
