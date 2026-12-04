## Overlay icons on the dock

Beside a progress bar, Windows lets a program put a small status icon
over its taskbar button (`ITaskbarList3::SetOverlayIcon`): a chat
program's unread count or away state, a mail program's new mail, a build
tool's red cross.  shell32 answered the call and
showed nothing.

- **The overlay icon** shows over the bottom right of the window's dock
  icon, 18 points across, drawn from the program's icon at 16 x 16 (its
  image nearest that size).  `SetOverlayIcon` with no icon takes it
  away, and it goes with the window.
- It goes to the desktop through `NtNovaGuiCtl`'s `CTL_PROGRESS` (op 4,
  beside the progress bar and the attention state), which reads back
  whether the button has one.

`comtest` (core self-tests, 64- and 32-bit) puts an overlay icon on a
window's button and takes it away.

[Jump lists](2026-12-03-jump-lists.md) came next.
