## Resizing by the border keeps to the program's limits

A compatibility fix, after [size limits](2026-12-03-window-size-limits.md):
a program says in `WM_GETMINMAXINFO` how small and how large its window
may be (`ptMinTrackSize`, `ptMaxTrackSize`), and Windows holds the window
to that while the user drags its border.  NovaOS's desktop resizes a window
by its border itself, by the desktop's border or by the program's own
(`SC_SIZE`), and knew only its own least size, so a window could be
dragged smaller or larger than its program allows.

- **The desktop is told the limits** (`CTL_SIZE_LIMITS`, 39; the frame's
  least and most width and height, in the desktop's pixels): user32's
  `wnd_size_limits` asks `WM_GETMINMAXINFO` when the window's desktop
  window is made, whenever its size changes (a program's answer can change
  with its state, as Qt's minimum size does) and at `SC_SIZE`, and tells
  the desktop when the answer changes.  A maximum at Windows' default
  (`SM_CXMAXTRACK`) is no limit.
- **Held while dragging** (`kernel/wm/wm.c`'s `size_limits`): no smaller
  than the desktop's least (360 x 220) or the program's, if more, and no
  larger than the program allows; the opposite edge stays where it is.

`sizetest`, a new core self-test, drags the desktop's right and bottom
borders past both limits and back, changes a limit, and drags a program's
own left border.  Not done: a program's least size below the desktop's
360 x 220 is not honoured (the desktop's stays), and maximizing does not
yet keep to `ptMaxSize`.
