## File Explorer leaves the kernel

File Explorer is a program now, `C:\Windows\System32\explorer.exe`
(`explorer FOLDER` opens one). Every folder it lists, file it copies and
icon it decodes is handled with the signed-in user's rights: a damaged
icon or picture can take down its window and nothing else. It looks and
works as before, frosted glass included.

- The desktop still decides what opens a file: File Explorer hands it the
  path, as a double click on the desktop does.
- Copying, moving or deleting a file the user has no right to now says so
  in the status bar. Delete still takes files and empty folders only.
- A program's window can stand on the desktop's frosted glass
  (`NovaDrawGlass` in `user32.dll`, used by `novaui.dll`): its pixels carry
  their opacity.
- `novaui.dll` gained drives, file copies and moves, files on the
  clipboard, folder watches and files' own icons.
- The icons the desktop and the apps share are a file of their own,
  `kernel/apps/glyphs.c`, compiled for the kernel and for `novaui.dll`.
- The Terminal's `md` makes a folder anywhere (`md C:\Tools\New`), not
  only in the current one.
