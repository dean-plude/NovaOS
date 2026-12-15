## Get installs what a program needs

App Store notes told people to install Mesa 3D, DXVK, VKD3D-Proton
or a .NET runtime first, by hand, from a Runtimes page.  The catalog now
says it instead, and the App Store and winget act on it:

- A catalog entry may list `requires`: up to four other entries by name
  (`["Mesa 3D", "DXVK"]`).  The parser (`kernel/apps/store_catalog.h`,
  shared with `winget.exe`) checks that each one exists, has an installed
  file to look for, and that nothing needs itself however far down; older
  releases skip the key.  OpenTyrian, Blobby Volley 2 and OBS Studio
  require Mesa 3D and DXVK, Godot and the seven Direct3D 12 "Craft" apps
  add VKD3D-Proton, HandBrake and PowerShell 7 the .NET 8 runtimes; DXVK
  requires Mesa 3D, VKD3D-Proton both, the .NET 8 desktop runtime .NET 8.
- **Get** or **Install** on such a program first queues what is missing,
  each after what it needs (and 7-Zip ahead when an archive is among them
  and 7-Zip is not there).  The queue downloads and installs them one by
  one, then does the program's own step.  The program's line says
  "Getting DXVK first (2 of 3)..."; the download bar shows the program,
  which of its needs is on its way and how many more are queued; Cancel
  stops the queue.  If one step fails, the program's line says which
  ("Could not get Mesa 3D, which it needs") and the queue stops.  An app
  page lists them as "Get also installs".
- `winget install` does the same from the **novaos** source, printing the
  dependencies as Windows' winget does; `--skip-dependencies` leaves them
  out.
- **Runtimes** left the sidebar: search still finds every runtime, and
  OpenJDK 21 and Node.js moved to Developer tools.

The catalog's host tests (`tests/tools/test_store_catalog.py`) cover the
new field, the install order and a queue started, refused a refresh and
cancelled.
