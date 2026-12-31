## The installer's window leaves the kernel

Install NovaOS is a program now, `C:\Windows\System32\novasetup.exe`. The
kernel still writes the disk (`kernel/fs/setup.c`), because it is what
reads and writes disks; the window asks it through one small interface
(`kernel/fs/setupapi.h`) that answers administrators only. It looks and
works as before.

- An installation goes on when its window is closed. Opened again, the
  window shows how far it is, and at the end which disk NovaOS is on
  (that name was read from the wrong place before).
- It installs on the disk that was shown: if another disk has taken that
  name since, Setup stops instead of writing to it.
