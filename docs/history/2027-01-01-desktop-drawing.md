## The desktop is drawn by a program

- `dwm.exe` draws everything on the screen: windows with their frames,
  shadows and frosted glass, what is under them, and the dock and Start
  over them. The kernel has the windows and the screens: it says what
  there is and what changed, and puts what was drawn on the screens under
  the pointer.
- Should it end, the screen stays as it was for a second, and the next one
  draws it again.
- The mouse and the keyboard are looked after while a frame is drawn; the
  kernel's desktop thread drew it before.
- 48 programs can run at once (32 before).
- `tests/tools/test_dwm.py` moves, changes and closes made-up windows
  without a machine and checks that the parts it draws are what drawing
  everything gives.
