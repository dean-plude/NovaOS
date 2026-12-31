## The kernel draws no text on the desktop

- A window's title in its title bar was drawn by the kernel, which had the
  desktop's fonts for it. The shell draws it now, as it does the icon next
  to it, and the window manager puts it in the bar in its own colours. It
  stays as it is while the shell starts again.
- "Restarting" and "Shutting down" are `logonui.exe`'s, like the sign-in
  screen. The machine goes once that is on the screen, or after three
  seconds without it.
- The fonts (`userland/novaui/font_inter.c`) and the drawing that only
  programs do are in `novaui.dll` alone. The kernel keeps its own text
  console, for the boot, a crash and repairing the startup.
