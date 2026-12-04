## Dock buttons that ask to be looked at

Programs ask for the user's attention with `FlashWindow` and
`FlashWindowEx`: a chat program when a message comes in, a download or
an installer that finishes behind other windows, a game that needs an
answer.  On Windows the taskbar button flashes and then stays orange
until the window is activated.  user32 answered both calls and showed
nothing.

- **`FlashWindowEx`** with `FLASHW_TRAY` (or `FLASHW_ALL`) lights the
  window's dock button orange; `FLASHW_STOP` takes it off, and
  activating the window answers it, as on Windows.  The active window is
  never lit, so `FLASHW_TIMERNOFG` on a window already in front does
  nothing.  `FlashWindow(hwnd, TRUE)` does the same as `FLASHW_TRAY`.
  Both return whether the window was the active one.  The caption does
  not flash.
- The state goes to the desktop through `NtNovaGuiCtl`'s `CTL_PROGRESS`
  (op 3, beside the progress bar), and the dock draws it behind the icon.

`comtest` (core self-tests, 64- and 32-bit) lights a window behind
another, stops it, lights it again, activates it and checks that the
button is answered, and that the active window is never lit.

[Tray icons on the dock](2026-12-03-tray-icons.md) came next.
