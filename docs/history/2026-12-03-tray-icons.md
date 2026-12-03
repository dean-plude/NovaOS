## Tray icons on the dock

Many Windows programs keep running in the notification area beside the
clock: chat and sync clients, download managers, screenshot tools such
as ShareX, launchers that stay behind when their window is closed.  They
put their icon there with `Shell_NotifyIcon`, and a click on it brings
the program back or opens its menu.  shell32 answered the call and showed
nothing, so a program closed to the tray could not be reached again.

- **`Shell_NotifyIcon`** (`W` and `A`, every size of `NOTIFYICONDATA`
  from the first one on) adds, changes and removes an icon: its picture,
  its tip, hidden or shown, and its callback message.  NovaOS draws the
  icons at the right of the dock, before the network and the clock, in
  the order they were added, with the tip on hover.  An icon goes away
  with its window.
- **A click** on an icon reaches the program as its callback message, as
  on Windows: the mouse message in `lParam` and the id in `wParam`, or,
  after `NIM_SETVERSION` 4, the message and id in `lParam` and the
  pointer in `wParam`, with `NIN_SELECT` after a left click and
  `WM_CONTEXTMENU` after a right one.  A double click and the pointer
  passing over the icon are sent too.
- **`Shell_NotifyIconGetRect`** gives the icon's place on the screen, by
  window and id or by the GUID it was added with (`NIF_GUID`), so a
  program can open its menu or window beside it.
- The icons go to the desktop through a new `NtNovaGuiCtl` control
  (`CTL_TRAY`), each as a 32 x 32 picture that user32 takes from the
  program's icon; clicks come back to user32 as a kernel message
  (`WM_NOVA_TRAY`) on the window's hidden kernel twin.
- Balloon notifications (`NIF_INFO`) were accepted and not shown.

`traytest` (core self-tests, 64- and 32-bit) adds, changes and removes
icons, finds one by id and by GUID, and clicks and right-clicks one with
the PS/2 mouse.

[Balloon notifications from the tray](2026-12-03-tray-balloons.md) came next.
