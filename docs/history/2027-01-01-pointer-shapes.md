## The pointers' shapes come from a program

- The arrow, the I-beam, the busy ring and the other system pointers are
  drawn by `user32.dll` (`userland/user32/pointers.c`), for programs that
  ask for their images and for `dwm.exe`, which gives the kernel each of
  them once. The kernel moves them over the screen as before.
