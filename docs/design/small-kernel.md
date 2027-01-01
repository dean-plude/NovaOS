# A small kernel and separate parts

NovaOS started with its window manager, its apps and many of its services
inside the kernel. That was the quickest way to a desktop, and it means one
bad pointer in Calendar stops the whole machine. This page is the plan for
changing it: a small kernel, and everything else in parts that connect in a
few fixed ways, so a part can crash, restart or be replaced on its own.

It maps what runs in the kernel, says what leaves and what stays, defines
the connection points, and gives the order. The [last section](#progress)
keeps the score.

## What runs in the kernel today

Counted on 30 December 2026: 185,841 lines under `kernel/`, of which 21,989
are two data tables (the Inter font's glyphs and the root certificates).
Compiled in from `third_party/` as well: Mbed TLS (430 KiB of code), uACPI
(165 KiB), lwIP (130 KiB), Monocypher (83 KiB) and libvterm (56 KiB).

"Code" is the size of the compiled code and constant data, "who calls it"
is from the objects' symbol tables.

| Part | Where | Lines | Code | Who calls it | Verdict |
|---|---|---|---|---|---|
| Built-in apps | `kernel/apps/` | 14,769 | 336 KiB | the desktop; the console services use Terminal | leaves |
| Desktop shell, sign-in, UAC prompt, clipboard | `kernel/wm/` | 5,078 | 96 KiB | the event loop, power, display and account calls | leaves |
| Window manager and compositor | `kernel/wm/wm.c`, `wm.h` | 1,884 | 31 KiB | the shell, `um_gui.c`, the apps | leaves last of the desktop |
| Drawing: shapes, glyphs, icons, PNG | `kernel/gdi/` | 14,816 | 238 KiB | the shell, the window manager, the apps | leaves with them |
| The kernel half of `user32` | `kernel/um/um_gui.c` | 3,558 | 57 KiB | every GUI program | window list, input queues and rights stay; the rest leaves |
| HTTP client (gone since), TLS, `.pfx` import | `kernel/net/http.c`, `tls*.c`, `pfx.c` | 12,547 | 183 KiB, and most of Mbed TLS | the App Store, the updater, the Terminal, Wi-Fi sign-in | leaves |
| Wi-Fi sign-in (WPA, SAE, EAP) | `kernel/nt/wpa.c`, `sae.c`, `eap.c` | 1,223 | with `nt/` | `nt/wdi.c` | leaves |
| Firewall rules and network list | `kernel/net/firewall.c` | 738 | 22 KiB | Settings, `netsh`, the filter engine | leaves |
| Filter engine | `kernel/net/wfp.c` | 653 | 12 KiB | every new connection | stays |
| Sockets and lwIP | `kernel/net/net.c`, `sock.c` | 2,501 | 36 KiB, and lwIP | every network program | measured first |
| Updater, installer, reset | `kernel/fs/update.c`, `setup.c`, `reset.c` | 1,916 | 33 KiB | the App Store, Setup, Settings, the Terminal | leaves; the boot's own checks stay |
| Accounts | `kernel/um/um_accounts.c` | 865 | 14 KiB, and Argon2 | the sign-in screen, Settings, UAC | password checks leave |
| The mixer | `kernel/drivers/audio.c` | 911 | 28 KiB | `winmm`, WASAPI, the sound drivers | leaves |
| Bluetooth audio, game controllers, Hyper-V's extras | `kernel/nt/bthaudio.c`, `sbc.c`, `kernel/drivers/gamepad.c`, `hv_util.c` | 2,032 | with their directories | the mixer, `xinput`, the host | leaves |
| USB audio, storage and HID class drivers | `kernel/drivers/usb*.c` | 3,056 | with `drivers/` | the USB core | later, as user-mode drivers |
| FAT, and volumes other than C: | `kernel/fs/fat.c`, `drives.c` | 2,253 | 34 KiB | file access to other drives | later, in a file-system host |
| NTFS, the C: tree, saving | `kernel/fs/ntfs.c`, `ramfs.c`, `persist.c` | 7,242 | 139 KiB | every file access, the loader | stays |
| Windows driver host | `kernel/nt/` | 31,410 | 400 KiB | Windows' own `.sys` files | stays |
| Controllers: PCI, USB hosts, disks, network, display | `kernel/drivers/`, `kernel/hal/` | 24,000 | 310 KiB, and uACPI | everything | stays |
| Processes, handles, registry, files, pipes, security | `kernel/um/` | 23,903 | 412 KiB | every program | stays |
| Scheduler, memory, interrupts, loader, objects | `kernel/ke/`, `mm/`, `arch/`, `ldr/`, `ob/`, `ps/`, `io/`, `cm/`, `se/` | 21,654 | 157 KiB | everything | stays, but for what nothing uses (gone) |

## What stays, and why

- **Memory, scheduling, interrupts, the loader, objects and rights.** They
  are what keeps parts apart. Nothing outside the kernel could enforce it.
- **The Windows driver host** (`kernel/nt/`). A Windows `.sys` file expects
  kernel addresses, interrupt levels and the kernel's exports. A driver
  that has a user-mode form (UMDF) already runs outside, in
  `WUDFHost.exe`.
- **ACPI, PCI, the USB host controllers and the boot disks.** Everything
  else is loaded through them.
- **C:, and NTFS under it.** Every program's pages are read through it, and
  the parts that leave are themselves files on C:. A file system that had
  to be loaded from itself could not start, or come back after a crash.
- **The filter engine.** The decision about a connection has to be made
  where the connection is made. The rules it works from do not.
- **The list of windows, input routing and who may touch which window.** It
  is the desktop's security boundary. The compositor draws; the kernel
  says what it may see.
- **A console for when nothing else runs.** Panics, startup repair and a
  desktop that will not start need the framebuffer text the kernel has.

Two parts are not decided by principle but by measurement: sockets with
lwIP, and the display's last copy. Every packet or frame would cross into
another process and back. They move only if the crossing costs less than
the [speed rule](#rules-every-part-follows) allows.

## The connection points

There are four kinds of part. A part is one of these, and connects only in
the way its kind does.

### 1. App

A Windows program with a window, in `C:\Windows\System32`, started as the
signed-in user.

- **Connects by** the public Win32 interfaces: `user32`, `gdi32`, files,
  the registry. No private system call. Where it needs something Win32
  lacks, that thing is a service's (below).
- **Draws with** `novaui.dll`, the look the built-in apps share: NovaOS's
  palette, buttons and scroll bars, sharp at the display's scale. An app's
  drawing code moves out of the kernel unchanged, because `novaui.dll`
  has the names the kernel's drawing had. It also hides the few things
  that Win32 has no call for and an app does need from the desktop: the
  next free place for a window, frosted glass behind one, and "open this
  as a double click does".
- **Rights**: the user's. What needs an administrator goes through a
  service that checks the caller, or through UAC.
- **When it crashes**: its window closes, a report goes to
  `C:\NovaOS\Crashes`, and the user opens it again.

### 2. Service

A program with no window, under `HKLM\SYSTEM\CurrentControlSet\Services`,
started by `services.exe`.

- **Connects by** one named pipe, `\\.\pipe\Nova<Name>`, with a security
  descriptor that says who may open it. The service impersonates the caller
  before it touches anything of the user's. Messages begin with their size
  and a version, so an old client meets a newer service with an error and
  not with a wrong answer.
- **What the kernel tells it** waits in a queue in the kernel until the
  service says it has dealt with it. The event log works this way already
  (`kernel/um/um_eventlog.c`): the service can stop at any moment and
  nothing is lost.
- **Rights**: LocalSystem only where it must; otherwise the narrower
  service accounts.
- **When it crashes**: it is restarted, after 1 second, then 5, then 30.
  A fourth crash within ten minutes leaves it stopped, with an entry in
  the System log. It keeps what it must remember in the registry or a
  file, never only in memory.

`services.exe` does this, through the failure actions Windows keeps for each
service: it stays after starting them and watches every one, and the
desktop starts it again should it end.

### 3. Desktop host

The compositor, the shell, and the sign-in and UAC screens: three programs
the kernel starts itself and watches.

- **Connects by** a small set of private system calls that only the
  process the kernel started for that job may make: copy what a window's
  program drew, take the input queue, show a frame. The kernel checks the
  process, not its name.
- **Rights**: the shell's are the user's, as Explorer's are: it starts the
  user's programs. The other two have none of the user's. A compositor with the
  user's rights could be debugged by any of the user's programs, and
  through it they could read an administrator's window. The sign-in and UAC
  screens are apart from the shell so nothing in the user's session can
  draw over them or press their buttons.
- **When it crashes**: windows, their contents and input queues are the
  kernel's and the programs', so the host starts again and draws them.
  Three crashes in a minute bring up the kernel's own text screen with the
  choice to restart or repair.

### 4. Driver host

A process that holds one device's driver, as `WUDFHost.exe` holds a UMDF
driver.

- **Connects by** the device's own requests: the driver gets them from a
  queue and maps only that device's memory.
- **When it crashes**: the device is reset and its driver started again;
  programs see an unplug and a plug.

## Rules every part follows

1. **Move, do not copy.** The pull request that adds the program removes
   the kernel's version. Code both still need for a while is one file that
   both compile, never two.
2. **The kernel's line count goes down** in every pull request that moves
   a part, and the pull request says from what to what.
3. **Nothing looks or works differently** unless the pull request is about
   that change.
4. **The kernel trusts no part.** Whatever comes from one is checked as if
   a program had sent it.
5. **Speed is measured.** Boot, Firefox's start and SMP scaling stay in
   `tools/ci/perf-budget.json`'s budget. A part on a busy path (drawing,
   sound, the network) brings its own measurement, before and after.
6. **Each part has a test that kills it.** The machine has to carry on.

## The order

Lowest risk first, and each stage gives the next what it needs.

**Stage 1: the apps.** They hang on the rest by the thinnest thread: a
window, some files, one entry in `apps.c`. Moving them proves the first
connection point and takes 14,769 lines out.

1. Calendar, with `novaui.dll`
2. Notepad
3. Photos
4. `netsh advfirewall`, as `netsh.exe`
5. Install NovaOS and Welcome: windows over the installer's and the
   accounts' calls
6. File Explorer
7. The Terminal's network commands, each a program: `ping`, `nslookup` and
   `ipconfig`, `curl` and `wget`, and the rest of `netsh`
8. Settings, with `novasys.h` for what a service of stage 2 will answer
9. App Store, on `winhttp`, which has TLS of its own outside the kernel.
   `store` in the Terminal is `store.exe`, which asks the open window
10. The Terminal's other commands: `nova.exe` (`update`, `install`,
    `devices`, `mem` and the like), `certutil.exe` and `tasklist.exe`.
    What the kernel alone knows it gives as text (`um_report.c`), and
    the certificates stay in it until the Wi-Fi sign-in moves (stage 2)
11. Terminal, as the console host: `novaterminal.exe` on a pseudo console
    (`novacon.h`), which `CreateProcess` opens too for a program that
    asks for a console of its own. The screen buffers of a console are its
    host's too, in `novacon.dll` (`novaconhost.h`), which the Terminal and
    `CreatePseudoConsole` share, and `libvterm` with them: the kernel keeps
    the input queue, passes on what programs write, and has them wait while
    the host answers a call on the screen (done)

**Stage 2: the services.**

1. `services.exe` stays, watches and restarts (done)
2. The updater, as a service, `novaupdate.exe`: it reads the channel,
   checks its signature and downloads the files. The kernel checks and
   stages them, and keeps the first start's watching and rollback. With it
   goes the kernel's HTTP client, which nothing else called (done)
3. Wi-Fi sign-in, as a service, `wlansvc.exe`: SAE and 802.1X. The kernel
   passes it the access point's frames and sends its answers
   (`novasignin.h`); the 4-way handshake stays, as in Windows'
   `nwifi.sys`, since the access point renews the keys whenever it wants.
   With it go the kernel's TLS, its trusted roots and the certificate
   stores, which `certutil.exe` and the service share. Of Mbed TLS, what
   checks driver signatures and does the handshake stays (done)
4. Firewall rules and the network list, as a service, `mpssvc.exe`, which
   hands the filter engine the filters in force (`novafw.h`); the engine
   keeps the last ones while the service is away (done)
5. Password checks, changes to accounts, and profiles, as `lsass.exe`,
   which the desktop starts before the sign-in screen and watches, since
   the services wait for the first sign-in. The kernel asks it
   (`novalsa.h`) and only reads accounts itself, for the tokens it makes.
   With it goes Argon2 (done)

6. What nothing uses: the first executive (its object manager, process
   manager, registry, security monitor, I/O manager, sections, loader,
   VFS and initial ramdisk), which programs never reached since
   `kernel/um/` took over their system calls (done)
7. The installer's disk work, as `setuphost.exe`, which Setup's window and
   `install` ask (`novasetup.h`). The kernel lets an administrator take a
   whole disk and write it, hands out the media it started from and moves
   drive C: to the new disk; making and shrinking what is on it is the
   program's (done)
8. Formatting, in `fmifs.dll`, where Windows has it: the program that calls
   `FormatEx` takes the volume from the kernel, writes the new file system
   and gives it back. The kernel makes only the FAT32 volume that a blank
   disk gets for drive C: (done)

**Stage 3: the desktop.**

1. The sign-in and UAC screens: `logonui.exe`, which the desktop starts as
   the system and watches. The kernel keeps when one is wanted, who has
   the keyboard meanwhile and what an answer does (`novalogon.h`), and its
   window is in a layer over the others (`novalayer.h`) (done)
2. The shell: wallpaper, icons, dock, Start, tray, menus and Alt+Tab's
   picture, as `novashell.exe`, one for each sign-in, as that user, which
   the desktop starts and watches. The kernel keeps the windows, the keys
   the desktop takes for itself and who has the keyboard, and tells the
   shell what was pressed and which windows there are (`novashell.h`)
   (done)
3. Text: a window's title is drawn by the shell and "Restarting" by
   `logonui.exe`, so the fonts and the drawing that only programs do go to
   `novaui.dll`. The window manager blends what it is given, in its own
   colours (done)
4. The compositor and window frames: `dwm.exe`, which the desktop starts
   before anything else, as the system, and watches. The kernel keeps the
   windows and the screens: it says what there is to draw and what changed,
   copies it the pixels a window's program drew, and puts the part it has
   drawn on the screens under the pointer (`novadwm.h`), whose shapes it
   draws for it too. The screen stays as it was while there is none (done)

**Stage 4: devices.**

1. The mixer, as a service, `audiodg.exe`. The kernel keeps the sound
   cards' rings, says on every tick where each device is and copies the mix
   in (`novasound.h`); programs' streams are memory they share with the
   service, which the kernel has no part in (done)
2. Game controllers: DirectInput and winmm read HID ones through `hid.dll`,
   in the program that plays (`userland/hidpad/`), as on Windows (done).
   Xbox controllers stay with their driver. Bluetooth headsets: the mixer
   speaks their profiles and encodes what they play
   (`userland/programs/audiodg/headset.c`), over the links the kernel opens
   for it (done). Hyper-V's extras are next
3. USB class drivers in driver hosts
4. FAT and removable drives in a file-system host

**Then** measure sockets and the last copy to the screen, and decide.

## Progress

Lines under `kernel/`, from
`find kernel -name '*.[ch]' -o -name '*.asm' | xargs cat | wc -l`:

| Part | Before | After |
|---|---|---|
| The start | | 185,841 |
| Calendar, with `novaui.dll` | 185,861 | 185,780 |
| Notepad | 185,780 | 185,446 |
| Photos | 185,446 | 185,162 |
| `netsh advfirewall`, as `netsh.exe` | 185,162 | 184,760 |
| File Explorer | 184,760 | 184,056 |
| Welcome | 184,056 | 183,391 |
| Install NovaOS (the window) | 183,391 | 182,999 |
| (`services.exe` started again if it dies) | 182,999 | 183,014 |
| `ping`, `nslookup` and `ipconfig`, as programs | 183,014 | 182,816 |
| `curl` and `wget`, as programs | 182,816 | 182,578 |
| `netsh interface` and `netsh wlan`, into `netsh.exe` | 182,578 | 182,253 |
| Settings, with the update page it got meanwhile | 182,311 | 178,715 |
| The App Store | 178,715 | 175,434 |
| The Terminal's own commands, as programs | 175,434 | 175,170 |
| The Terminal | 175,170 | 173,283 |
| (Services run as the system) | 173,283 | 173,311 |
| The updater, as a service, and the kernel's HTTP client | 173,311 | 171,917 |
| Wi-Fi sign-in, as a service | 171,917 | 159,276 |
| The firewall's rules, as a service | 159,276 | 158,499 |
| Passwords and account changes, into `lsass.exe` | 158,499 | 158,309 |
| What nothing used | 158,309 | 142,603 |
| The sign-in screen and UAC's prompt, as `logonui.exe` | 142,603 | 142,459 |
| The shell, as `novashell.exe` | 142,459 | 137,940 |
| Fonts and text | 137,940 | 125,966 |
| The mixer, as `audiodg.exe` | 125,966 | 125,139 |
| The installer's disk work, as `setuphost.exe` | 125,139 | 124,131 |
| Formatting, in `fmifs.dll` | 124,131 | 123,552 |
| HID game controllers, in `dinput8.dll` and `winmm.dll` | 123,552 | 123,167 |
| Console screen buffers, in `novacon.dll` | 123,167 | 122,423 |
| Bluetooth headsets' sound, into `audiodg.exe` | 122,423 | 121,534 |
| Drawing the desktop, as `dwm.exe` | 121,534 | 120,605 |
| The pointers' shapes, in `user32.dll` | 120,605 | 120,160 |
| (Waiting threads sleep until there is something) | 120,160 | 120,205 |
