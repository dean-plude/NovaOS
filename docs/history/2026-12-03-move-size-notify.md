## Programs are told when the user moves or resizes their window

A compatibility fix, after [resize limits](2026-12-03-resize-limits.md):
while the user drags a window's title bar or border, Windows runs a move
and size loop and tells the program as it goes: `WM_ENTERSIZEMOVE` when
the drag begins, `WM_SIZING` (with the edge or corner) or `WM_MOVING` with
the rectangle the window is about to take, which the program may change,
and `WM_EXITSIZEMOVE` when the button is let go.  Programs use these to
know a drag is under way (WinForms' `ResizeBegin` and `ResizeEnd`) and to
keep a window's shape (video players, which round or fix its size).
NovaOS's desktop moves and resizes the window itself and sent none of
them.

- **The desktop says when a drag begins and ends** (`WM_NOVA_MOVESIZE`,
  `0x03F5`; wParam 1 moving, 16 plus the edges resizing, 0 ended): the
  window's tick (`kernel/um/um_gui.c`'s `gui_tick`, from `WmMoveSizeOf`)
  posts the start before the sizes the drag makes and the end after the
  last of them, for the desktop's title bar and border and a program's own
  (`SC_MOVE`, `SC_SIZE`).
- **user32 sends the messages** (`top_movesize`): `WM_ENTERSIZEMOVE` and
  `WM_EXITSIZEMOVE`, and with each move or size the desktop makes during
  the drag, `WM_SIZING` (`WMSZ_*`) or `WM_MOVING`.  Windows asks before it
  moves the window and the desktop has already moved it, so a rectangle
  the program changes is set as the window's next place
  (`SetWindowPos`); the last one holds when the button is let go.

`sizetest` checks the messages at each drag of the desktop's border and a
program's own, moves the window by its title bar, and has the program
round its width down to 50s in `WM_SIZING`.  Not done: the program sees
each size after the desktop draws it, so a changed one can show for a
moment before it is put right.
