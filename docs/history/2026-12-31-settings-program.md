## Settings leaves the kernel

Settings is a program now, `C:\Windows\System32\novasettings.exe`, with the
pages, the search box and the `ms-settings:` names it had.
`novasettings PAGE` opens one, and an open window takes over the page a
second start asks for.

- It uses the calls any Windows program has: `ChangeDisplaySettingsEx`, the
  registry, `bthprops.cpl`'s functions for Bluetooth, and what `netsh` and
  `netapi32` ask for Wi-Fi, the firewall, the IP settings and accounts. For
  this PC's facts, drive C:'s use, the updater, Reset this PC and the
  desktop's theme, picture and icon set there is one new call,
  `userland/include/novasys.h`; the updater's part goes with the updater
  when that becomes a service.
- Wi-Fi and Bluetooth searches, connections and pairing run on threads of
  the program, and so do the pictures' thumbnails.
- The shell starts it with an administrator's own rights when one is signed
  in, so nothing asks again. A standard user's Settings no longer changes
  the IP settings, the printers or the firewall, or resets the PC: it says
  that an administrator can.
- `NtNovaAccount` got two operations: an account's type (an administrator's)
  and its picture.
- The question a new network raises stays with the tray, in
  `kernel/apps/netprompt.c`. The desktop's themes are a file of their own,
  `kernel/wm/themes.c`, which Settings compiles too for its previews.
- `novasettings /check` draws every page at three window sizes, as
  `settings check` did.
