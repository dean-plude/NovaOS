## Notepad leaves the kernel

Notepad is a program now, `C:\Windows\System32\notepad.exe`. It opens and
saves files as the signed-in user, not as the kernel, and if it crashes
only its window goes. It looks and works as before.

- Windows programs can start it by name, as they do on Windows
  (`notepad readme.txt`), and a shortcut to it keeps the file it names.
- A file that is not there yet is made by the first save.
- `novaui.dll` gained what an app needs for files (the one it was started
  to open, reading, writing, the Documents folder) and the clipboard's
  text.
- The buttons and scroll bars the built-in apps share are one file,
  `kernel/apps/ui.c`, compiled for the kernel's apps and for
  `novaui.dll`, as the drawing is.
- The built-in apps that are programs open at the first free step of the
  same cascade as the desktop's own windows, instead of each on top of the
  last.
