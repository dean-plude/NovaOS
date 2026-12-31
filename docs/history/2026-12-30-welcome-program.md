## Welcome leaves the kernel

The screens an installed NovaOS shows the first time it starts are a
program now, `C:\Windows\System32\welcome.exe`, and so are the time zone and
keyboard pages Settings opens from it. They look and work as before.

- It asks Windows' own calls: `EnumDynamicTimeZoneInformation`,
  `SPI_SETDEFAULTINPUTLANG`, `ChangeDisplaySettings`, `NetUserSetInfo`. The
  desktop starts it as administrator, because it names the account and sets
  the PC's time zone: without asking when an administrator is signed in, as
  before; UAC asks a standard user, and for a start any other way.
- `NetUserSetInfo` level 0 renames an account, for administrators.
- The dock clock and the user's name on the desktop follow a change by any
  program (`tzutil /s`) at once, instead of within a minute or at the next
  start.
- Which apps there are, and their icons, are one file,
  `kernel/apps/appinfo.c`, compiled for the kernel and for `novaui.dll`.
