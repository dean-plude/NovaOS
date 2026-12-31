## The App Store leaves the kernel

The App Store is a program now, `C:\Windows\System32\novastore.exe`, with
the pages, search box, pictures and catalog it had.

- It downloads with `winhttp.dll`, each file on a thread of its own and
  straight to disk, so a download is no longer held in the kernel's memory
  and has no size limit but drive C:'s free space. A file appears in
  `C:\Downloads` once it is whole.
- The Terminal's `store ...` commands are `store.exe`, which works in
  `cmd.exe` and scripts too. It hands the command to the open window, or
  opens one behind the other windows, and prints what the App Store says.
  An App Store that runs as administrator takes commands from an
  administrator's `store.exe` only.
- The desktop starts it with an administrator's own rights when one is
  signed in, so installing asks nothing, as before. A standard user's App
  Store looks and downloads; to install, update or remove, it asks for an
  administrator's password. Before, it installed without asking.
- Programs it opens are started by the desktop, with the user's ordinary
  rights. Downloads no longer show in Start's recent files.
- The App Store and `winget` share their code for finding, unpacking,
  recording and removing programs (`userland/programs/appstore/`) instead
  of two copies. With it, `winget` puts the 32-bit files of archives with a
  `Win32` folder in `SysWOW64`, and a `.tar.zst` named `.tzst` unpacks.
- `SetWindowPos` with `HWND_BOTTOM` puts a top-level window below the
  others.
- What only the App Store used is gone from the kernel: the start of a
  program as administrator without asking from kernel code, and the shared
  folder rights it gave unpacked programs.
