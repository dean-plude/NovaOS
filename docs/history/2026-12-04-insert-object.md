## The Insert Object dialog

Programs that embed OLE objects (a spreadsheet in a letter, a drawing in
a slide) ask the user what to insert with oledlg's Insert Object dialog,
`OleUIInsertObject`.  On NovaOS every oledlg dialog answered as if the
user had pressed Cancel, so the menu item did nothing.

- **Create New** lists the object types programs have registered as
  insertable: an `HKEY_CLASSES_ROOT\CLSID` key with an `Insertable`
  subkey, or a ProgID with `Insertable` and `CLSID` subkeys, by the
  name in the key's default value, sorted, less the classes the caller
  excludes (and, with `IOF_VERIFYSERVERSEXIST`, only those with a
  server).  The caller's class is picked to start with, and OK hands back
  the chosen class's CLSID.
- **Create from File** hands back a file's path, typed or picked with
  Browse (the Open dialog).  A name that is not a file keeps the dialog
  open and says so.  The Link check box is handed back as
  `IOF_CHECKLINK`, or is disabled with `IOF_DISABLELINK`.
- **The caller's choices:** the caption, which of the two to start on,
  the Help button (which sends the owner the registered `OLEUI_MSG_HELP`
  message) and a hook that sees the dialog's messages first, with the
  caller's structure in `WM_INITDIALOG`.  `OleUIInsertObjectA` converts
  to and from the ANSI structure and gives the hook the caller's own.
  The argument checks answer with oledlg's error codes.
- **Not here yet:** a custom template, Display As Icon and Change Icon
  (shown disabled), and making the object for the caller
  (`IOF_CREATENEWOBJECT`, `IOF_CREATEFILEOBJECT`,
  `IOF_CREATELINKOBJECT`: `sc` says `E_NOTIMPL`), which programs that
  make the object themselves from the CLSID or the file do not ask for.
  The other oledlg dialogs (Paste Special, Edit Links, Change Icon,
  Convert, Busy, Object Properties, Change Source) still answer Cancel.

`oledlgtest` (core self-tests, 64- and 32-bit) registers test classes
and drives the dialog through its hook: the list, Create New, Create from
File, a missing file, switching between the two, the ANSI version and
the argument checks.
