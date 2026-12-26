## ShareX captures a region, and .NET 9 programs copy to the clipboard

ShareX's test now also presses Ctrl+Print, its region capture, drags a
rectangle and checks that the region is saved. Two NovaOS bugs stood in
the way, both found in ShareX's own log:

- **GetCursorInfo gave no cursor.** It returned the cursor the calling
  process last set, so a process that never called SetCursor got NULL
  while the cursor was showing. ShareX hands that handle to
  `Icon.FromHandle`, which throws on 0, so its region capture stopped
  before opening. GetCursorInfo now gives the arrow when the process set
  none.
- **ole32 had no Global Interface Table.** .NET 9's Windows Forms makes
  its clipboard and drag-and-drop data objects agile through
  `CLSID_StdGlobalInterfaceTable`, which ole32 didn't provide
  (`REGDB_E_CLASSNOTREG`), so every Windows Forms program on .NET 9
  failed to copy to the clipboard. ole32 now provides the table
  (`userland/ole32/git.c`): a cookie for an interface pointer, traded
  back on any thread of the process. `comtest` checks it.

The kernel also logs each RegisterHotKey (taken or refused) and each
WM_HOTKEY it sends, which showed that Ctrl+Print reached ShareX.

ShareX's region capture window still shows black where the frozen screen
should be; the saved region is right.
