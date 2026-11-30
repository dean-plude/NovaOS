/* The editable text and its presentation, independent of files and windows. */
#pragma once

#include "../gdi/gdi.h"

#define NP_BAR_H 36

typedef struct {
    char    *text;        /* caller-owned LF-separated text */
    UINT32   len;
    UINT32   caret;
    UINT32   anchor;      /* the other end of the selection */
    int      top;         /* first visible line */
    int      want_col;    /* column kept while moving up/down */
} NotepadModel;

typedef struct { GdiRect save, copy, paste; } NotepadToolbar;
NotepadToolbar NotepadToolbarLayout(GdiRect client);
int NotepadVisibleLines(GdiRect client);
UINT32 NotepadLineStart(const NotepadModel *model, UINT32 pos);
UINT32 NotepadLineEnd(const NotepadModel *model, UINT32 pos);
bool NotepadSelection(const NotepadModel *model, UINT32 *first, UINT32 *end);
void NotepadKeepCaretVisible(NotepadModel *model, GdiRect client);
void NotepadMoveVertical(NotepadModel *model, int direction);
/* Place the caret at a point in the text area, relative to the window client. */
void NotepadPlaceCaret(NotepadModel *model, GdiRect client, int x, int y);

typedef void (*NotepadDrawButton)(GdiRect bounds, const char *label, bool primary);
typedef int (*NotepadFormat)(char *buffer, size_t size, const char *format, ...);
void NotepadPaint(const NotepadModel *model, GdiRect client, bool active, const char *status,
                  NotepadDrawButton draw_button, NotepadFormat format);
