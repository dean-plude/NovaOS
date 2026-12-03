## Maximizing keeps to the program's largest size

A compatibility fix, after [resize limits](2026-12-03-resize-limits.md): a
program says in `WM_GETMINMAXINFO` how large its window may be maximized
(`ptMaxSize`, at `ptMaxPosition`) and sized (`ptMaxTrackSize`), and
Windows' maximized window keeps to both.  NovaOS's desktop maximized every
window to fill the work area, so a window with a fixed largest size, such
as a tool window or a game's, was stretched past it.

- **The desktop is told the maximized size** (`CTL_SIZE_LIMITS` takes four
  more numbers: the maximized width and height, if less than the work
  area's, and the place in it): user32's `wnd_size_limits` takes the least
  of `ptMaxSize` and `ptMaxTrackSize`, a screen's size or more meaning the
  whole work area of the window's monitor, as Windows fits its default to
  it.  It is asked again at `SW_MAXIMIZE`.
- **Maximized to it** (`kernel/wm/wm.c`'s `max_frame`): the maximize
  button, a double click on the title bar, dragging to the top of the
  screen and `ShowWindow` give the window that size at its place in the
  work area, kept inside it; a change of display mode keeps it.

`sizetest` maximizes a window allowed at most 700 x 450, one whose
`ptMaxSize` is 400 x 300 at 20, 10, and one with Windows' defaults.
