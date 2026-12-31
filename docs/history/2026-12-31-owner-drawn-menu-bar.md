## Owner-drawn menu bar items

An owner-drawn item on a window's menu bar is as wide as its owner measures
it with WM_MEASUREITEM, and its owner draws it with WM_DRAWITEM, as in a
drop-down menu. Before, such an item was 40 pixels wide whatever it held,
and NovaOS drew its text itself. Lazarus's LCL draws its bar items itself,
so PeaZip's longer menu names ran into each other. guitest gives a window an
owner-drawn bar item and checks its width and that its owner draws it.
