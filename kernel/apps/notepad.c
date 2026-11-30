/*
 * notepad.c — Notepad: a plain-text editor backed by the RAM disk
 *
 * The text is one buffer with '\n' line breaks and a caret offset.  Lines
 * are drawn in Cascadia Mono, so columns map directly to cell positions.
 */

#include "apps.h"
#include "notepad_view.h"
#include "notepad_snapshot.h"
#include "../lib/string.h"
#include "../mm/vmm.h"
#include "../ke/printf.h"
#include "../wm/clipboard.h"

#define NP_BG      GDI_C(0x1F, 0x1F, 0x1F)

typedef struct {
    NotepadModel model;
    bool     dirty;
    RamNode *file;             /* NULL until first save */
    bool     readonly;         /* file larger than NOTEPAD_TEXT_MAX: view only */
    char     status[64];       /* transient message ("Saved") */
} Notepad;

/* -----------------------------------------------------------------------
 * File handling
 * ----------------------------------------------------------------------- */
static void update_title(WND *w, Notepad *n)
{
    char t[WM_TITLE_MAX];
    ksnprintf(t, sizeof(t), "%s%s - Notepad", n->dirty ? "*" : "",
              n->file ? n->file->name : "Untitled");
    WmSetTitle(w, t);
}

static void save(WND *w, Notepad *n)
{
    if (n->readonly) {
        ksnprintf(n->status, sizeof(n->status), "Read-only: file is too large to edit");
        return;
    }
    if (!n->file) {
        RamNode *docs = RamfsResolve(NULL, "\\Documents");
        if (!docs) docs = RamfsRoot();
        char name[RAMFS_NAME_MAX];
        for (int i = 1; i < 100; i++) {
            if (i == 1) ksnprintf(name, sizeof(name), "Untitled.txt");
            else        ksnprintf(name, sizeof(name), "Untitled (%d).txt", i);
            if (!RamfsFind(docs, name)) break;
        }
        n->file = RamfsCreate(docs, name, false);
        RamfsRef(n->file);
    }
    if (n->file && RamfsWrite(n->file, n->model.text, n->model.len)) {
        char path[RAMFS_PATH_MAX];
        RamfsPath(n->file, path, sizeof(path));
        n->dirty = false;
        ksnprintf(n->status, sizeof(n->status), "Saved to %s", path);
    } else {
        ksnprintf(n->status, sizeof(n->status), "Could not save the file");
    }
    update_title(w, n);
}

/* -----------------------------------------------------------------------
 * Editing
 * ----------------------------------------------------------------------- */
static void insert(Notepad *n, const char *s, UINT32 k)
{
    NotepadModel *model = &n->model;
    if (n->readonly || model->len + k > NOTEPAD_TEXT_MAX) return;
    memmove(model->text + model->caret + k, model->text + model->caret, model->len - model->caret);
    memcpy(model->text + model->caret, s, k);
    model->len += k;
    model->caret += k;
    n->dirty = true;
}

static void erase(Notepad *n, UINT32 at, UINT32 k)
{
    NotepadModel *model = &n->model;
    if (n->readonly || at + k > model->len) return;
    memmove(model->text + at, model->text + at + k, model->len - at - k);
    model->len -= k;
    n->dirty = true;
}

static void delete_selection(Notepad *n)
{
    UINT32 a, b;
    if (!NotepadSelection(&n->model, &a, &b) || n->readonly) return;
    erase(n, a, b - a);
    n->model.caret = n->model.anchor = a;
}

static void copy_selection(Notepad *n, bool cut)
{
    UINT32 a, b;
    if (!NotepadSelection(&n->model, &a, &b)) return;
    ClipSetText(n->model.text + a, b - a);
    if (cut && !n->readonly) delete_selection(n);
    ksnprintf(n->status, sizeof(n->status), cut ? "Cut %u characters" : "Copied %u characters", b - a);
}

static void paste(Notepad *n)
{
    UINT32 len;
    char *t = ClipGetText(&len);
    if (!t) { ksnprintf(n->status, sizeof(n->status), "The clipboard has no text"); return; }
    if (n->readonly) { kfree(t); return; }
    delete_selection(n);
    UINT32 o = 0;
    for (UINT32 i = 0; i < len; i++) if (t[i] != '\r') t[o++] = t[i];    /* Windows line ends -> '\n' */
    if (n->model.len + o > NOTEPAD_TEXT_MAX) o = NOTEPAD_TEXT_MAX - n->model.len;
    insert(n, t, o);
    n->model.anchor = n->model.caret;
    kfree(t);
}

static void np_key(WND *w, const KeyEvent *k)
{
    Notepad *n = w->user;
    NotepadModel *model = &n->model;
    bool was_dirty = n->dirty;
    n->status[0] = '\0';

    bool vertical = false;
    if (k->ctrl && (k->ch == 's' || k->ch == 'S')) { save(w, n); return; }
    if (k->ctrl && (k->ch == 'a' || k->ch == 'A')) {
        model->anchor = 0;
        model->caret = model->len;
        NotepadKeepCaretVisible(model, WmClientRect(w));
        return;
    }
    if (k->ctrl && (k->ch == 'c' || k->ch == 'C')) { copy_selection(n, false); return; }
    if (k->ctrl && (k->ch == 'x' || k->ch == 'X')) { copy_selection(n, true); goto done; }
    if (k->ctrl && (k->ch == 'v' || k->ch == 'V')) { paste(n); goto done; }

    UINT32 a, b;
    bool had_sel = NotepadSelection(model, &a, &b);
    if (k->extended && k->scancode != KEY_DELETE) {
        if (!k->shift && had_sel && (k->scancode == KEY_LEFT || k->scancode == KEY_RIGHT)) {
            model->caret = model->anchor = k->scancode == KEY_LEFT ? a : b;   /* to that end of it */
            goto done;
        }
        if (!k->shift || model->anchor > model->len) model->anchor = model->caret;
    }
    if (k->extended) {
        switch (k->scancode) {
        case KEY_LEFT:   if (model->caret > 0) model->caret--; break;
        case KEY_RIGHT:  if (model->caret < model->len) model->caret++; break;
        case KEY_UP:     NotepadMoveVertical(model, -1); vertical = true; break;
        case KEY_DOWN:   NotepadMoveVertical(model, +1); vertical = true; break;
        case KEY_HOME:   model->caret = NotepadLineStart(model, model->caret); break;
        case KEY_END:    model->caret = NotepadLineEnd(model, model->caret); break;
        case KEY_PGUP:
            for (int i = 0; i < NotepadVisibleLines(WmClientRect(w)); i++) NotepadMoveVertical(model, -1);
            vertical = true;
            break;
        case KEY_PGDN:
            for (int i = 0; i < NotepadVisibleLines(WmClientRect(w)); i++) NotepadMoveVertical(model, +1);
            vertical = true;
            break;
        case KEY_DELETE:
            if (had_sel) delete_selection(n);
            else if (model->caret < model->len) erase(n, model->caret, 1);
            model->anchor = model->caret;
            break;
        }
        if (!k->shift) model->anchor = model->caret;
    } else if (k->ch == '\b') {
        if (had_sel) delete_selection(n);
        else if (model->caret > 0) { model->caret--; erase(n, model->caret, 1); }
        model->anchor = model->caret;
    } else if (k->ch == '\t') {
        delete_selection(n);
        insert(n, "    ", 4);
        model->anchor = model->caret;
    } else if (k->ch == '\n' || (k->ch >= ' ' && k->ch <= '~')) {
        if (!k->ctrl && !k->alt) { delete_selection(n); insert(n, &k->ch, 1); model->anchor = model->caret; }
    }
done:
    if (!vertical) model->want_col = (int)(model->caret - NotepadLineStart(model, model->caret));
    NotepadKeepCaretVisible(model, WmClientRect(w));
    if (n->dirty != was_dirty) update_title(w, n);
}

static void np_mouse(WND *w, WmMouseMsg msg, int x, int y)
{
    Notepad *n = w->user;
    GdiRect c = WmClientRect(w);
    NotepadToolbar buttons = NotepadToolbarLayout(c);
    if (msg == WM_MOUSE_UP && UiHit(buttons.save, x + c.x, y + c.y)) { save(w, n); return; }
    if (msg == WM_MOUSE_UP && UiHit(buttons.copy, x + c.x, y + c.y)) { n->status[0] = 0; copy_selection(n, false); return; }
    if (msg == WM_MOUSE_UP && UiHit(buttons.paste, x + c.x, y + c.y)) {
        bool was = n->dirty;
        n->status[0] = 0;
        paste(n);
        NotepadKeepCaretVisible(&n->model, WmClientRect(w));
        if (n->dirty != was) update_title(w, n);
        return;
    }
    if (msg == WM_MOUSE_DBLCLK && y >= NP_BAR_H) {        /* a word */
        UINT32 p = n->model.caret, e = n->model.caret;
        #define WORDC(ch) (((ch) >= '0' && (ch) <= '9') || (((ch) | 0x20) >= 'a' && ((ch) | 0x20) <= 'z') || (ch) == '_')
        while (p > 0 && WORDC(n->model.text[p - 1])) p--;
        while (e < n->model.len && WORDC(n->model.text[e])) e++;
        n->model.anchor = p;
        n->model.caret = e;
        return;
    }
    if (msg != WM_MOUSE_DOWN && msg != WM_MOUSE_MOVE) return;
    if (y < NP_BAR_H) return;

    NotepadPlaceCaret(&n->model, c, x, y);
    if (msg == WM_MOUSE_DOWN && !(InputModifiers() & 1u)) n->model.anchor = n->model.caret;   /* drags extend it */
}

static void np_paint(WND *w)
{
    Notepad *n = w->user;
    NotepadPaint(&n->model, WmClientRect(w), w->active, n->status, UiButton, ksnprintf);
}

bool NotepadIsWindow(const WND *w)
{
    return w && w->app == APP_NOTEPAD && w->on_paint == np_paint && w->user;
}

bool NotepadDescribePaint(const WND *w, uint64_t generation, void *dst, size_t capacity, size_t *written)
{
    if (!NotepadIsWindow(w)) return false;
    const Notepad *n = w->user;
    return NotepadMakePaintSnapshot(&n->model, WmClientRect(w), w->active, n->status,
                                    generation, dst, capacity, written);
}

static void np_close(WND *w)
{
    Notepad *n = w->user;
    RamfsUnref(n->file);
    kfree(n->model.text);
    kfree(n);
    w->user = NULL;
}

void NotepadOpen(RamNode *file)
{
    Notepad *n = kzalloc(sizeof(Notepad));
    if (!n) return;
    n->model.anchor = 0;
    n->model.text = kmalloc(NOTEPAD_TEXT_MAX);
    if (!n->model.text) { kfree(n); return; }
    if (file && !file->dir) {
        n->file = file;
        RamfsRef(file);
        if (!RamfsLoad(file)) {            /* a file on another drive that could not be read */
            RamfsUnref(file); kfree(n->model.text); kfree(n); return;
        }
        n->model.len = file->size;
        if (n->model.len > NOTEPAD_TEXT_MAX) {             /* show the start, never truncate */
            n->model.len = NOTEPAD_TEXT_MAX;
            n->readonly = true;
            ksnprintf(n->status, sizeof(n->status),
                      "Too large to edit: showing the first 64 KB (read-only)");
        }
        if (n->model.len) memcpy(n->model.text, file->data, n->model.len);
    }
    WND *w = AppCreateWindow(APP_NOTEPAD, "Notepad", 700, 460, NP_BG);
    if (!w) { RamfsUnref(n->file); kfree(n->model.text); kfree(n); return; }
    w->user     = n;
    w->on_paint = np_paint;
    w->on_key   = np_key;
    w->on_mouse = np_mouse;
    w->on_close = np_close;
    update_title(w, n);
}
