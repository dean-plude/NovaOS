## Thumbnail toolbar buttons

On Windows a program can put up to seven buttons under its taskbar
button's thumbnail (`ITaskbarList3::ThumbBarAddButtons`): a media
player's Previous, Play and Next, a chat program's mute.  shell32
answered the calls and kept nothing.

- **The dock's menu lists them.**  Right-clicking the window on the dock
  shows its buttons, by their tips, above its jump list tasks and its own
  items; picking one sends the window `WM_COMMAND` with `THBN_CLICKED`,
  as a click under the thumbnail does on Windows.  Buttons that are
  hidden, disabled or only for show are left out, and
  `ThumbBarUpdateButtons` changes a button's tip or state.  Their
  pictures are not shown.
- They go to the desktop through `NtNovaGuiCtl`'s new `CTL_THUMB` and
  reach the window as `WM_NOVA_THUMB`, which user32 turns into the
  command.

`comtest` (core self-tests, 64- and 32-bit) adds three buttons (one
hidden), disables one, and clicks one as the menu does.
