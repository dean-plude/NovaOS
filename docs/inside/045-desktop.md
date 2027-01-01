- **Desktop** (`kernel/wm/`, `userland/programs/dwm.c`,
  `userland/programs/novashell.c`): a window manager in the kernel, which
  knows where each window is and who has the keyboard and the mouse;
  `dwm.exe`, which draws them all; and the shell around the windows,
  `novashell.exe`, one for each sign-in. Each is started again if it ends
  ([design/native-desktop.md](design/native-desktop.md)).
  - Windows 11-style frames, a dock with pinned and running apps, a Start
    menu that searches apps, programs, settings pages and files, Alt+Tab,
    snapping, desktop icons and context menus, the Aurora workspace or the
    classic wallpaper themes, and several monitors arranged in Settings.
  - Wallpapers and icon sets are files on drive C:, never part of the
    kernel image: PNG pictures in `C:\Windows\Web\Wallpaper`
    (`novashell/desk.c`: the Aurora theme draws the chosen one,
    filling the screen, decoded on a thread of its own;
    `HKCU\Control Panel\Desktop\Wallpaper` keeps it) and folders of
    `.ico`/`.png` files in `C:\Windows\Web\Icons` named after the icons
    they replace (`userland/novaui/shell.c`; the built-in drawings stand in
    for any it lacks).  Settings > Personalization picks them and adds
    more from the user's folders; `HKCU\Software\NovaOS\Personalization`
    keeps the theme and the icon set.
  - Built-in apps: File Explorer, Notepad, Terminal (a command shell over
    drive C:, which also runs Windows console programs), Settings,
    Calendar, Photos, the App Store (downloads open-source Windows
    programs, and updates them; NovaOS itself updates in Settings > NovaOS
    Update) and, on the live media, Install NovaOS.
    File Explorer (`explorer.exe`), Calendar (`calendar.exe`), Notepad
    (`notepad.exe`), Photos (`photos.exe`), the first-boot setup
    (`welcome.exe`), Settings (`novasettings.exe`), the App Store
    (`novastore.exe`), Install NovaOS (`novasetup.exe`) and the Terminal
    (`novaterminal.exe`) are programs of their own on `novaui.dll`
    ([design/small-kernel.md](design/small-kernel.md)).
  - Settings (`novasettings.exe`, `userland/programs/novasettings.c`): one
    table of pages (each with its name, icon, Windows' `ms-settings:`
    names, search words and its drawing, mouse, keyboard and refresh
    hooks) behind one frame: the
    sidebar with **Find a setting** (only the pages' icons in a narrow
    window), and a content area that scrolls whenever a page is taller
    than the window.  Every page change goes one way, which closes the
    page's forms and wipes what was typed.  Start's search lists the same
    pages; `start ms-settings:NAME` opens one; `novasettings /check` draws
    every page at three window sizes and checks each (the core self-tests
    run it).  What it shows and changes goes through the functions any
    Windows program calls (user32's display modes, the registry, netapi32,
    bthprops.cpl), and `novasys.h` for what Windows has none for.  An
    administrator's Settings has the administrator's rights; a standard
    user's says when a change needs an administrator.
  - Task Manager (`taskmgr.exe`, a Windows program in System32;
    Ctrl+Shift+Esc, Start's right-click menu or search): Processes with
    End task, Performance (each logical processor, memory, disk and
    Ethernet over 60 seconds), Details and Services, read through the same
    APIs Windows' Task Manager uses.
  - Calculator (`calc.exe`, a Windows program in System32; Start menu
    search or `calc` in the Terminal): Windows Calculator's own engine,
    CalcManager from github.com/microsoft/calculator (MIT, vendored
    unchanged in `third_party/calcmanager`: arbitrary-precision rational
    arithmetic, operator precedence, the expression line, memory), drawn
    with the GDI in the layouts of Windows 11's Standard, Scientific and
    Programmer calculators, with their keyboard shortcuts.  The shipped
    app is a UWP (XAML) package, which NovaOS cannot run yet.
  - Disk Management (`diskmgmt.exe`, a Windows program in System32; Start
    menu search): the volumes with their letters, file systems, capacity
    and free space above, each disk and its partitions drawn below;
    Initialize Disk (GPT or MBR), New Simple Volume, Format (NTFS or
    FAT32, through `fmifs.dll`'s `FormatEx`) and Change Drive Letter,
    done through the same APIs Windows' Disk Management uses
    (`IOCTL_DISK_*_DRIVE_LAYOUT_EX`, `IOCTL_STORAGE_QUERY_PROPERTY`,
    `FindFirstVolume`, `GetVolumeInformation`, `SetVolumeMountPoint`).
