## Photos leaves the kernel

Photos is a program now, `C:\Windows\System32\photos.exe`. The pictures it
opens are decoded with the signed-in user's rights: a damaged or hostile
PNG or icon opened in Photos can take down its window and nothing else.
It looks and works as before.

- The gallery looks at its folder every two seconds, so new pictures
  appear by themselves.
- `novaui.dll` gained folder listings and the picture code
  (`kernel/gdi/icon.c` and `png.c`, compiled for both). The kernel still
  decodes the small previews on the desktop and in File Explorer, until
  those have left too.
- A picture opened from inside Photos no longer appears in Start's recent
  files; one opened from File Explorer, the desktop or the Terminal does.
