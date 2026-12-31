## Start, the dock and the wallpaper are a program

- The desktop around the windows (Start and its search, the dock, the
  tray, programs' balloons, menus, Alt+Tab's picture, the wallpaper, the
  icons and the Aurora workspace) was drawn by the kernel, which also
  found and started the programs. `novashell.exe` does all of it now, as
  the signed-in user. The kernel keeps the windows, the keyboard and the
  mouse, and says what was pressed and which windows there are
  (`novashell.h`, `kernel/wm/shell.c`).
- If `novashell.exe` ends, the desktop starts it again; the programs'
  windows stay as they were. What is typed right after the Windows key
  waits for Start.
- Icons, the wallpaper, the installed programs and the names of the files
  are read on threads of the shell's, so the pointer and the other windows
  no longer wait for them.
- Menus also work with the arrow keys and Enter.
- Start's list of recent files has what was opened from the desktop, from
  Start or by a program that asks the desktop to open it.
- `Shell_NotifyIconGetRect` right after an icon was added waits until the
  dock has placed it, so a program gets its place at once, as on Windows.
- A program started from the desktop or with the Terminal's `start` has the
  environment variables the registry has at that moment, so one installed
  while they were open is on the Path (`UiFreshEnvironment` in novaui.dll).
