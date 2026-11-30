/* Terminal viewport serialization and painting. */
#include "terminal_view.h"

#define COORD_LIMIT NOVA_WM_TERMINAL_COORD_LIMIT

static bool bounded_client(GdiRect client)
{
    return client.x >= -COORD_LIMIT && client.x <= COORD_LIMIT &&
           client.y >= -COORD_LIMIT && client.y <= COORD_LIMIT &&
           client.w > 0 && client.w <= COORD_LIMIT &&
           client.h > 0 && client.h <= COORD_LIMIT;
}

static bool valid_op(const NovaWmTerminalOp *op)
{
    if (op->x < -COORD_LIMIT || op->x > COORD_LIMIT ||
        op->y < -COORD_LIMIT || op->y > COORD_LIMIT || op->color > 0xffffffu)
        return false;

    switch (op->kind) {
    case NOVA_WM_TERMINAL_MONO:
        return !op->width && !op->height && op->text_bytes && op->text_bytes <= NOVA_WM_TERMINAL_MAX_RUN;
    case NOVA_WM_TERMINAL_BACKGROUND:
    case NOVA_WM_TERMINAL_SELECTION:
    case NOVA_WM_TERMINAL_CURSOR:
        return !op->text_bytes && op->width > 0 && op->width <= COORD_LIMIT &&
               op->height > 0 && op->height <= COORD_LIMIT;
    case NOVA_WM_TERMINAL_SCROLLBACK:
        return !op->width && !op->height && !op->text_bytes;
    default:
        return false;
    }
}

bool TerminalBeginPaint(TerminalPaintWriter *writer, void *buffer, size_t capacity)
{
    if (!buffer || capacity < sizeof(NovaWmTerminalPaint)) return false;
    if (capacity > NOVA_WM_TERMINAL_MAX_BYTES) capacity = NOVA_WM_TERMINAL_MAX_BYTES;
    *writer = (TerminalPaintWriter){ .buffer = buffer, .capacity = capacity,
                                     .used = sizeof(NovaWmTerminalPaint) };
    return true;
}

void TerminalWritePaintOp(TerminalPaintWriter *writer, const NovaWmTerminalOp *op, const char *text)
{
    if (writer->failed) return;
    size_t bytes = sizeof(*op) + op->text_bytes;
    if (!valid_op(op) || bytes > writer->capacity - writer->used || (op->text_bytes && !text)) {
        writer->failed = true;
        return;
    }
    UINT8 *out = writer->buffer + writer->used;
    __builtin_memcpy(out, op, sizeof(*op));
    if (op->text_bytes) __builtin_memcpy(out + sizeof(*op), text, op->text_bytes);
    writer->used += bytes;
    writer->count++;
}

bool TerminalEndPaint(TerminalPaintWriter *writer, uint64_t generation, GdiRect client,
                      uint32_t scale, size_t *written)
{
    if (writer->failed || !generation || !written || !bounded_client(client) || (scale != 1 && scale != 2))
        return false;
    NovaWmTerminalPaint header = {
        .generation = generation, .bytes = (uint32_t)writer->used, .count = writer->count,
        .width = client.w, .height = client.h, .scale = scale,
    };
    __builtin_memcpy(writer->buffer, &header, sizeof(header));
    *written = writer->used;
    return true;
}

void TerminalDrawPaintOp(GdiRect client, const NovaWmTerminalOp *op, const char *text)
{
    GdiRect box = RECT(client.x + op->x, client.y + op->y, op->width, op->height);
    switch (op->kind) {
    case NOVA_WM_TERMINAL_MONO:
        GdiTextMonoN(box.x, box.y, text, op->text_bytes, op->color);
        break;
    case NOVA_WM_TERMINAL_BACKGROUND:
        GdiFillRect(box, op->color);
        break;
    case NOVA_WM_TERMINAL_SELECTION:
        GdiAlphaFill(box, op->color, 90);
        break;
    case NOVA_WM_TERMINAL_CURSOR:
        GdiAlphaFill(box, op->color, 170);
        break;
    case NOVA_WM_TERMINAL_SCROLLBACK:
        GdiTextT(box.x, box.y, "(scrolled back)", op->color);
        break;
    }
}

static bool valid_packet(const UINT8 *buffer, size_t bytes, uint64_t generation, GdiRect client)
{
    if (!buffer || !generation || !bounded_client(client) ||
        bytes < sizeof(NovaWmTerminalPaint) || bytes > NOVA_WM_TERMINAL_MAX_BYTES)
        return false;
    NovaWmTerminalPaint header;
    __builtin_memcpy(&header, buffer, sizeof(header));
    if (header.generation != generation || header.bytes != bytes || header.reserved ||
        header.width != client.w || header.height != client.h ||
        (header.scale != 1 && header.scale != 2) || header.scale != (uint32_t)GdiScale())
        return false;

    size_t used = sizeof(header);
    for (uint32_t i = 0; i < header.count; i++) {
        NovaWmTerminalOp op;
        if (bytes - used < sizeof(op)) return false;
        __builtin_memcpy(&op, buffer + used, sizeof(op));
        used += sizeof(op);
        if (!valid_op(&op) || op.text_bytes > bytes - used) return false;
        used += op.text_bytes;
    }
    return used == bytes;
}

static GdiRect clipped_client(GdiRect clip, GdiRect client)
{
    int x0 = clip.x > client.x ? clip.x : client.x;
    int y0 = clip.y > client.y ? clip.y : client.y;
    int x1 = clip.x + clip.w < client.x + client.w ? clip.x + clip.w : client.x + client.w;
    int y1 = clip.y + clip.h < client.y + client.h ? clip.y + clip.h : client.y + client.h;
    return RECT(x0, y0, x1 - x0, y1 - y0);
}

bool TerminalPaintSnapshot(const void *packet, size_t bytes, uint64_t generation, GdiRect client)
{
    const UINT8 *buffer = packet;
    if (!valid_packet(buffer, bytes, generation, client)) return false;

    GdiRect saved = GdiClipRect();
    GdiRect clip = clipped_client(saved, client);
    if (clip.w <= 0 || clip.h <= 0) return true;
    GdiSetClip(clip);
    for (size_t used = sizeof(NovaWmTerminalPaint); used < bytes;) {
        NovaWmTerminalOp op;
        __builtin_memcpy(&op, buffer + used, sizeof(op));
        used += sizeof(op);
        TerminalDrawPaintOp(client, &op, (const char *)buffer + used);
        used += op.text_bytes;
    }
    GdiSetClip(saved);
    return true;
}
