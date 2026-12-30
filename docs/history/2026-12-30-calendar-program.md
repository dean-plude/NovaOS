## Calendar leaves the kernel

Calendar is a program now, `C:\Windows\System32\calendar.exe`, and no
longer code on the kernel's desktop thread. It looks and works as before.
If it crashes, its window closes and NovaOS carries on. It is the first
part of [a small kernel](design/small-kernel.md).

- `novaui.dll` is what the built-in apps open windows and draw with once
  they are programs: the kernel GDI's names, on a user32 window, at the
  display's own scale. Its drawing is `kernel/gdi/raster.c`, split from
  `gdi.c` and compiled for both until the desktop has left too, so the
  pixels are the same.
- The shell starts such an app through one list (`g_system_apps` in
  `kernel/apps/apps.c`) and knows it by its path in System32: another
  program that happens to be called `calendar.exe` starts as itself.
- A system DLL built only for 64 bits no longer takes one of the 32-bit
  DLLs' addresses, which had run out.
