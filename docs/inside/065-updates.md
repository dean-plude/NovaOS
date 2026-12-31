- **Updates**: an installed NovaOS updates itself from an update channel
  ([updates.md](updates.md)). Settings' NovaOS Update page
  (`userland/programs/novasettings/update.c`, `ms-settings:windowsupdate`; or the
  Terminal's `update`) asks the update service (`novaupdate.exe`), which
  downloads the new kernel and bootloader and has the running kernel check
  and stage them. The next restart starts them, and NovaOS goes back to the old ones if the new
  kernel does not reach the desktop. A NovaOS built with the release key
  installs only channels signed with it (Ed25519). The default channel is
  the newest tagged release; each green CI run on `main` also publishes a
  channel of its own with the rolling `latest` build.
