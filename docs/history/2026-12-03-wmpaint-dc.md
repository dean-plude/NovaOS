## Controls paint into the DC that comes with WM_PAINT

Compatibility work for Delphi and C++Builder programs.  WinSCP's Login
dialog listed its sites, and its panels their files, but drew none of
them, and its port number box stayed blank
([WinSCP](2026-10-14-winscp.md)).  A VCL window that is double buffered
calls `BeginPaint` itself, sends its control `WM_PAINT` with a memory DC
in `wParam`, and copies that DC to the screen.  Windows' own controls
paint into such a DC; NovaOS's called `BeginPaint` again, found nothing
left to paint, and the memory DC VCL copied out stayed empty.

- **user32's controls** (edit, button, static, list box, combo box,
  scroll bar) paint into the DC in `wParam` when there is one, as they
  already did for `WM_PRINTCLIENT`, and call `BeginPaint` only when there
  is none.
- **comctl32's controls** do the same: tree view, list view, header,
  rebar, toolbar, progress bar, status bar, tab control, up-down,
  trackbar, link, the extended combo box and the task dialog's icon.

`painttest` (core self-tests, 64- and 32-bit) hands each of these controls
a memory DC in `WM_PAINT` and finds what it drew there, its text too, and
checks that `WM_PAINT` with no DC still paints and validates the window.
The nightly corpus's WinSCP run will show whether this was all its Login
dialog lacked; its reference screenshot is from before.
