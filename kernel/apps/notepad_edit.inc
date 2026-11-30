/* Shared edits for the Notepad document. */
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
