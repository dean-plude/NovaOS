## Jump lists

A Windows program can give its taskbar button a jump list: tasks such as
"New window" or "New private window", and lists of recent or pinned
files (`ICustomDestinationList`, filled with shortcuts in an
`EnumerableObjectCollection`).  WPF builds one at start for any program
that declares a `JumpList`, as do the Windows API Code Pack, Qt's
`QWinJumpList`, Electron's `app.setUserTasks` and Chromium.  NovaOS had
none of these classes, so a program building one got an error back
("Class not registered") instead of a list.

- **shell32 has the classes** `DestinationList`,
  `EnumerableObjectCollection`, `ApplicationDestinations` and
  `ApplicationDocumentLists`, registered in the registry as on Windows.
- **The tasks show on the dock.**  At `CommitList` the tasks (each a
  shortcut: a program, its arguments, and its `System.Title`) go to the
  desktop through `NtNovaGuiCtl`'s new `CTL_JUMP`.  Right-clicking one of
  the program's windows on the dock lists them above the window's own
  items, and picking one runs that program with those arguments.
  Separators are left out, and at most eight tasks are kept.
- Categories of recent or frequent files are accepted and not shown, and
  the lists of recent documents read back empty.

`comtest` (core self-tests, 64- and 32-bit) builds a list of tasks with a
separator, checks that the dock has its two tasks, and takes them away
with `DeleteList`.

[Thumbnail toolbar buttons](2026-12-03-thumbnail-buttons.md) came next.
