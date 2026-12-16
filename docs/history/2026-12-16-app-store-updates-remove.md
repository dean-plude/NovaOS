## App Store: updates and Remove in My apps

The App Store now keeps track of which version of each program it
installed, shows when the catalog has a newer one, installs it, and
removes a program.  This is the "My apps" step of the App Store redesign
([App Store redesign](2026-12-07-app-store-redesign.md)).

- **One record of what is installed.**  When the Store installs a
  program, it writes the same registry record `winget install` writes,
  `HKLM\SOFTWARE\NovaOS\WinGet\Packages\<id>`, with the catalog entry's
  `version` (`Unknown` when the entry has none).  The id is the entry's
  winget `id`, else `Store.<name>`.  `winget list` and `winget upgrade`
  therefore see what the Store installed, and the Store sees what winget
  installed.  `store_app_id()` and `store_version_cmp()` (winget's
  version order: `1.10` after `1.9`, `1.0-beta` before `1.0`) moved into
  `kernel/apps/store_catalog.h`, which both use.
- **Updates.**  An installed program whose recorded version is older
  than the catalog's has an **Update** button instead of **Open**, and
  its row says "Update available: 24.09 (you have 24.08)".  My apps lists
  those first, its header and the sidebar count them, and the app page
  shows "You have" beside the catalog's version.  Programs with no record
  (installed before this change) or no catalog `version` are not offered
  an update, as `winget upgrade` leaves out Unknown versions.  **Update**
  fetches the new download (and anything newly in `requires`) through the
  usual queue and installs it over the old version at once: an archive is
  unpacked over its folder, a setup program runs, a portable download
  replaces the old one.
- **Remove.**  An installed program's page has **Remove** next to its
  button.  It runs `winget uninstall --id <id> -e -h`, so removal is the
  same as winget's: an unpacked folder is deleted and taken off the
  system Path, a portable download is deleted, and a setup program's
  uninstaller runs from its Uninstall key.  winget now also finds that
  key for App Store setups it has a record of (it looked only for
  programs without one, so `winget uninstall` refused them).  Programs
  unpacked into the system folders (runtime DLLs) have no Remove.
- **Terminal.**  `store update` lists the updates, `store update <name>`
  and `store remove <name>` do what the buttons do; outcomes go to the
  serial log as `[STORE] <name>: Installed ...`, `Removed` or `Could not
  remove: ...`.

Tests: `tests/tools/test_store_catalog.py` checks the version order and
that an install records the version and an older record makes Update the
button.  The network4 suite's `090-store-download.py` records version
1.0 for its test program, which `tools/h2server.js` now serves as 2.0,
and runs `store update`, `store update Store Download Test` (the version
recorded becomes 2.0) and `store remove Store Download Test` (the file
is gone).

A Windows Installer package (`.msi`: LibreOffice, Wine Mono) is handed to
msiexec, whose end the Store does not follow, so it gets no record and no
update offer from the Store yet; `winget install` of the same entry does
record it.

Not in this step: the NovaOS update moving from the Store's **Updates**
page to Settings, and the Store reading `catalog-2.json`.
