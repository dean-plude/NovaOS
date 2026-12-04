## Progress on the dock

Programs show how far a long job has got on their taskbar button
(`ITaskbarList3`: ShareX while it uploads, file copies, downloads,
installers).  shell32's TaskbarList class answered every call and showed
nothing; the dock now draws it.

- **`SetProgressValue` and `SetProgressState`** pass the window's state
  (`TBPF_NOPROGRESS`, `INDETERMINATE`, `NORMAL`, `ERROR`, `PAUSED`) and
  how far it has got, in tenths of a percent, to the desktop through
  user32 (`NovaTaskbarProgress`, `NtNovaGuiCtl`'s `CTL_PROGRESS`).  As on
  Windows, a value makes no bar or an indeterminate one a normal one, and
  a state keeps the value.  Sizes past 4 GB are scaled before dividing,
  so 32-bit programs and files of any size work alike.
- **The dock** draws a bar under the window's icon in place of the
  running indicator: green, yellow when paused, red after an error, and
  a short segment in the middle while indeterminate.  The desktop redraws
  only when the bar would change by a pixel or more.

`comtest` (core self-tests, 64- and 32-bit) sets each state and value on
a window and reads them back, including a 12 GB job and a value past the
end.  Overlay icons and thumbnail buttons still change nothing.

[Dock buttons that ask to be looked at](2026-12-03-dock-attention.md) came next.
