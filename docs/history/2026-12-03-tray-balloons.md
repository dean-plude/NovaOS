## Balloon notifications from the tray

A program with a tray icon tells the user something with a balloon over
it (`Shell_NotifyIcon` with `NIF_INFO`): a download finished, a backup
failed, a program still running after its window was closed.  Older
programs and many .NET ones (`NotifyIcon.ShowBalloonTip`) do this rather
than send Windows' newer toasts.  The tray icons came without them.

- **The balloon** shows over the dock's tray, at the right: its title in
  bold over up to four lines of text, with a blue, amber or red mark for
  `NIIF_INFO`, `NIIF_WARNING` and `NIIF_ERROR`, or the program's tray icon
  for `NIIF_USER`.  One shows at a time, the newest; a balloon with no
  text takes the program's away.
- **It goes** after six seconds, not counting while the pointer is on it
  or while something covers the dock (a full-screen window, Start, the
  sign-in screen), or when it is clicked or closed.
- **The program hears** `NIN_BALLOONSHOW` when it shows,
  `NIN_BALLOONUSERCLICK` when it is clicked and `NIN_BALLOONTIMEOUT` when
  it runs out or is closed, as its callback message, as on Windows.
- The balloon's own icon (`hBalloonIcon`), its sound and `NIIF_LARGE_ICON`
  are not used.

`traytest` (core self-tests, 64- and 32-bit) shows a balloon, clicks it
with the PS/2 mouse, and leaves a second one to run out.

[Overlay icons on the dock](2026-12-03-dock-overlay-icons.md) came next.
