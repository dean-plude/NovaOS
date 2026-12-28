## Greenshot in the App Store

Greenshot, the screenshot tool, is a .NET Framework program, so it runs on
Wine Mono; the App Store has it, and its Get installs Wine Mono first.
Three fixes made its region capture work as on Windows:

- An overlapped window whose program takes its caption away after making
  it (Windows Forms does for every borderless form) has no title bar.
  Greenshot's region capture, a full-screen form, showed one, with its
  frozen picture of the screen 32 pixels too low.
- Activating an owned window no longer shows owners that the program never
  showed: Windows Forms owns a menu with a window of its own that it never
  shows, and Greenshot's menu of destinations put that window up as a
  black box in the corner.
- A window that comes up under the pointer gets WM_MOUSEMOVE though the
  pointer did not move, as on Windows: Greenshot's region capture learns
  where the pointer is that way, and drew its magnifier in the screen's
  corner.

The window list that Ctrl+Alt+F12 writes to the serial log now gives each
window's place and size. The nightly corpus captures two regions with
Greenshot, saves the first as a PNG on the desktop and checks the menu of
the second.
